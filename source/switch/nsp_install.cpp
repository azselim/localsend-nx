#include "nsp_install.hpp"

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstring>
#include <functional>
#include <mutex>
#include <switch.h>
#include <vector>

#include "platform.hpp"
#include "util.hpp"
#include "write_behind.hpp"

namespace {

// Where one content meta of an application is installed, as ns keeps it.
struct StorageRecord {
    NcmContentMetaKey key;
    u8 storageId;
    u8 padding[7];
};
static_assert(sizeof(StorageRecord) == 0x18);

constexpr u8 kRecordInstalled = 3;
constexpr size_t kChunk = 4 * 1024 * 1024;
constexpr uint64_t kQueue = 32 * 1024 * 1024;

// IApplicationManagerInterface commands libnx doesn't wrap.
Result pushApplicationRecord(Service* am, u64 applicationId, const StorageRecord& record) {
    const struct {
        u8 event;
        u8 padding[7];
        u64 applicationId;
    } in = {kRecordInstalled, {}, applicationId};
    return serviceDispatchIn(am, 16, in, .buffer_attrs = {SfBufferAttr_HipcMapAlias | SfBufferAttr_In},
                             .buffers = {{&record, sizeof(record)}});
}

Result invalidateControlCache(Service* am, u64 applicationId) {
    return serviceDispatchIn(am, 404, applicationId);
}

// ImportTicket on the es service.
Result importTicket(Service* es, const std::string& ticket, const std::string& cert) {
    return serviceDispatch(es, 1,
                           .buffer_attrs = {SfBufferAttr_HipcMapAlias | SfBufferAttr_In, SfBufferAttr_HipcMapAlias | SfBufferAttr_In},
                           .buffers = {{ticket.data(), ticket.size()}, {cert.data(), cert.size()}});
}

NcmContentId contentId(const uint8_t id[16]) {
    NcmContentId out;
    memcpy(out.c, id, sizeof(out.c));
    return out;
}

// Content file names start with the content id in hex.
bool parseContentId(const std::string& name, uint8_t id[16]) {
    if (name.size() < 32) return false;
    for (int i = 0; i < 16; i++) {
        unsigned v = 0;
        if (sscanf(name.c_str() + i * 2, "%2x", &v) != 1) return false;
        id[i] = uint8_t(v);
    }
    return true;
}

class SwitchInstaller;

// One run of the installer over a single .nsp.
class Job {
public:
    Job(SwitchInstaller& owner, ls::Core& core, const std::string& path, nsp::Storage storage, bool allowDowngrade)
        : owner_(owner), core_(core), path_(path), sd_(storage == nsp::Storage::SdCard), allowDowngrade_(allowDowngrade) {}
    ~Job();

    bool run();
    bool inspect(nsp::PackageInfo& out);

    std::string error;
    bool canceled = false;
    bool newerInstalled = false;
    uint32_t installedVersion = 0, packageVersion = 0;
    int installed = 0, skipped = 0;
    std::string title;

private:
    struct Store {
        NcmStorageId id;
        NcmContentStorage cs{};
        NcmContentMetaDatabase db{};
        bool open = false;
    };
    // A content of the meta being installed.
    struct Item {
        nsp::Content info;
        const nsp::Entry* entry = nullptr;
        NcmPlaceHolderId placeholder{};
        bool write = false;
    };
    struct InstalledKey {
        NcmContentMetaKey key;
        Store* store;
    };

    bool fail(const std::string& message, Result rc = 0);
    bool openServices();
    bool installMeta(const nsp::Entry& entry);
    bool writeContent(const nsp::Entry& entry, const uint8_t id[16], const uint8_t* fullHash, NcmPlaceHolderId& out);
    Result openContent(const NcmPlaceHolderId& placeholder, FsFileSystemType type, FsFileSystem& fs, u64 knownId = 0);
    void collectIdHints();
    bool readMeta(const NcmPlaceHolderId& placeholder, nsp::Meta& meta);
    std::vector<InstalledKey> installedKeys(u64 applicationId);
    bool importTickets();
    void removeOld(const nsp::Meta& meta, const std::vector<InstalledKey>& keys, const std::vector<NcmContentId>& keep);
    void readTitle(u64 applicationId);

    SwitchInstaller& owner_;
    ls::Core& core_;
    std::string path_;
    bool sd_;
    bool allowDowngrade_;
    bool report_ = true;  // progress goes to the install status; inspections don't report any
    FILE* file_ = nullptr;
    std::vector<nsp::Entry> entries_;
    Store stores_[2];  // the target first, then the other storage when it's available
    bool ncm_ = false, ns_ = false, nsAmOwned_ = false, es_ = false, ticketsDone_ = false;
    Service nsAm_{}, esSrv_{};
    std::vector<NcmPlaceHolderId> placeholders_;
    std::vector<u64> idHints_;  // possible program ids, for opening content
};

class SwitchInstaller : public nsp::Installer {
public:
    explicit SwitchInstaller(ls::Core& core) : core_(core) {}
    ~SwitchInstaller() override {
        cancel_ = true;
        thread_.join();
    }

    bool start(const std::string& path, nsp::Storage storage, bool allowDowngrade) override {
        if (busy_.exchange(true)) return false;
        cancel_ = true;
        thread_.join();
        cancel_ = false;
        {
            std::lock_guard<std::mutex> lock(mutex_);
            status_ = nsp::InstallStatus();
            status_.state = nsp::InstallStatus::State::Running;
        }
        bool ok = thread_.start([this, path, storage, allowDowngrade] {
            Job job(*this, core_, path, storage, allowDowngrade);
            bool ok = job.run();
            std::lock_guard<std::mutex> lock(mutex_);
            status_.state = ok ? nsp::InstallStatus::State::Done : nsp::InstallStatus::State::Failed;
            status_.error = job.error;
            status_.canceled = job.canceled;
            status_.newerInstalled = job.newerInstalled;
            status_.installedVersion = job.installedVersion;
            status_.packageVersion = job.packageVersion;
            status_.installed = job.installed;
            status_.skipped = job.skipped;
            status_.title = job.title;
            busy_ = false;
        }, 128 * 1024);
        if (!ok) {
            std::lock_guard<std::mutex> lock(mutex_);
            status_.state = nsp::InstallStatus::State::Failed;
            status_.error = "Couldn't start the installer";
            busy_ = false;
        }
        return ok;
    }

    nsp::InstallStatus status() const override {
        std::lock_guard<std::mutex> lock(mutex_);
        return status_;
    }

    void cancel() override { cancel_ = true; }

    void inspect(const std::string& path) override {
        if (busy_) return;
        cancel_ = true;
        thread_.join();
        cancel_ = false;
        {
            std::lock_guard<std::mutex> lock(mutex_);
            info_ = nsp::PackageInfo();
            info_.path = path;
        }
        bool ok = thread_.start([this, path] {
            Job job(*this, core_, path, nsp::Storage::SdCard, false);
            nsp::PackageInfo info;
            if (!job.inspect(info)) core_.log("Couldn't inspect %s: %s", path.c_str(), job.error.c_str());
            info.path = path;
            info.done = true;
            std::lock_guard<std::mutex> lock(mutex_);
            if (info_.path == path) info_ = std::move(info);
        }, 128 * 1024);
        if (!ok) {
            std::lock_guard<std::mutex> lock(mutex_);
            info_.done = true;
        }
    }

    nsp::PackageInfo inspection() const override {
        std::lock_guard<std::mutex> lock(mutex_);
        return info_;
    }

    bool canceled() const { return cancel_; }
    void setStep(nsp::InstallStatus::Step step) {
        std::lock_guard<std::mutex> lock(mutex_);
        status_.step = step;
    }
    void addTotal(int64_t bytes) {
        std::lock_guard<std::mutex> lock(mutex_);
        status_.total = uint64_t(std::max<int64_t>(0, int64_t(status_.total) + bytes));
    }
    void addDone(uint64_t bytes) {
        std::lock_guard<std::mutex> lock(mutex_);
        status_.done += bytes;
    }

private:
    ls::Core& core_;
    mutable std::mutex mutex_;
    nsp::InstallStatus status_;
    nsp::PackageInfo info_;
    std::atomic<bool> busy_{false};
    std::atomic<bool> cancel_{false};
    plat::Thread thread_;
};

Job::~Job() {
    for (auto& ph : placeholders_) ncmContentStorageDeletePlaceHolder(&stores_[0].cs, &ph);
    for (auto& s : stores_) {
        if (!s.open) continue;
        ncmContentMetaDatabaseClose(&s.db);
        ncmContentStorageClose(&s.cs);
    }
    if (es_) serviceClose(&esSrv_);
    if (nsAmOwned_) serviceClose(&nsAm_);
    if (ns_) nsExit();
    if (ncm_) ncmExit();
    if (file_) fclose(file_);
}

bool Job::fail(const std::string& message, Result rc) {
    error = rc ? util::format("%s (0x%x)", message.c_str(), rc) : message;
    return false;
}

bool Job::run() {
    owner_.setStep(nsp::InstallStatus::Step::Preparing);
    if (!nsp::readEntries(path_, entries_, error)) return false;
    collectIdHints();
    std::vector<const nsp::Entry*> metas;
    bool compressed = false;
    for (const auto& e : entries_) {
        std::string name = util::toLower(e.name);
        if (util::endsWith(name, ".cnmt.nca")) metas.push_back(&e);
        if (util::endsWith(name, ".nca")) owner_.addTotal(int64_t(e.size));
        if (util::endsWith(name, ".ncz")) compressed = true;
    }
    if (metas.empty()) return fail(compressed ? "Compressed packages (NSZ) can't be installed yet" : "This package has nothing to install");

    file_ = fopen(path_.c_str(), "rb");
    if (!file_) return fail("Couldn't open the package");
    if (!openServices()) return false;

    for (const nsp::Entry* meta : metas) {
        if (!installMeta(*meta)) return false;
    }
    return true;
}

bool Job::openServices() {
    Result rc = ncmInitialize();
    if (R_FAILED(rc)) return fail("Couldn't open the content manager", rc);
    ncm_ = true;
    stores_[0].id = sd_ ? NcmStorageId_SdCard : NcmStorageId_BuiltInUser;
    stores_[1].id = sd_ ? NcmStorageId_BuiltInUser : NcmStorageId_SdCard;
    for (int i = 0; i < 2; i++) {
        Store& s = stores_[i];
        rc = ncmOpenContentStorage(&s.cs, s.id);
        if (R_SUCCEEDED(rc)) {
            rc = ncmOpenContentMetaDatabase(&s.db, s.id);
            if (R_FAILED(rc)) ncmContentStorageClose(&s.cs);
        }
        s.open = R_SUCCEEDED(rc);
        if (i == 0 && !s.open) return fail(sd_ ? "Couldn't open the SD card for installing" : "Couldn't open the system memory for installing", rc);
    }

    rc = nsInitialize();
    if (R_FAILED(rc)) return fail("Couldn't open the application manager", rc);
    ns_ = true;
    if (hosversionAtLeast(3, 0, 0)) {
        rc = nsGetApplicationManagerInterface(&nsAm_);
        if (R_FAILED(rc)) return fail("Couldn't open the application manager", rc);
        nsAmOwned_ = true;
    } else {
        nsAm_ = *nsGetServiceSession_ApplicationManagerInterface();
    }
    return true;
}

bool Job::writeContent(const nsp::Entry& entry, const uint8_t id[16], const uint8_t* fullHash, NcmPlaceHolderId& out) {
    NcmContentStorage* cs = &stores_[0].cs;
    NcmContentId cid = contentId(id);
    Result rc = ncmContentStorageGeneratePlaceHolderId(cs, &out);
    if (R_SUCCEEDED(rc)) rc = ncmContentStorageCreatePlaceHolder(cs, &cid, &out, s64(entry.size));
    if (R_FAILED(rc)) return fail("Couldn't make room for " + entry.name, rc);
    placeholders_.push_back(out);

    if (fseeko(file_, off_t(entry.offset), SEEK_SET) != 0) return fail("Couldn't read the package");
    Sha256Context sha;
    sha256ContextCreate(&sha);
    // Reading the package and writing the content both hit the SD card, so they run on separate threads.
    uint64_t written = 0;
    Result writeRc = 0;
    ls::WriteBehind writer([&](const char* data, size_t size) {
        sha256ContextUpdate(&sha, data, size);
        writeRc = ncmContentStorageWritePlaceHolder(cs, &out, written, data, size);
        if (R_FAILED(writeRc)) return false;
        written += size;
        if (report_) owner_.addDone(size);
        return true;
    }, kChunk, std::min<uint64_t>(kQueue, ls::BufferBudget::shared().limit()));
    for (uint64_t at = 0; at < entry.size;) {
        if (owner_.canceled()) {
            writer.abort();
            canceled = true;
            return fail("Canceled");
        }
        char* chunk = writer.buffer();
        if (!chunk) break;
        size_t n = size_t(std::min<uint64_t>(kChunk, entry.size - at));
        if (fread(chunk, 1, n, file_) != n) {
            writer.abort();
            return fail("Couldn't read the package");
        }
        writer.commit(n);
        at += n;
    }
    if (!writer.finish()) return fail("Couldn't write " + entry.name, writeRc);
    uint8_t hash[32];
    sha256ContextGetHash(&sha, hash);
    // Content ids are the first half of the SHA-256 of the content, and the meta lists the full hash.
    if (memcmp(hash, id, 16) != 0 || (fullHash && memcmp(hash, fullHash, 32) != 0)) {
        return fail(entry.name + " is damaged. Try sending the package again.");
    }
    return true;
}

Result Job::openContent(const NcmPlaceHolderId& placeholder, FsFileSystemType type, FsFileSystem& fs, u64 knownId) {
    NcmContentStorage* cs = &stores_[0].cs;
    if (hosversionAtLeast(3, 0, 0)) ncmContentStorageFlushPlaceHolder(cs);
    char path[FS_MAX_PATH] = {};
    Result rc = ncmContentStorageGetPlaceHolderPath(cs, path, sizeof(path), &placeholder);
    if (R_FAILED(rc)) return rc;

    // Newer firmware wants the program id of the content when opening it. The system can read it without keys
    // on 17.0.0+; otherwise it is guessed from the meta, the ticket names and the package name.
    std::vector<u64> ids;
    u64 programId = 0;
    if (hosversionAtLeast(17, 0, 0) && R_SUCCEEDED(fsGetProgramId(&programId, path, FsContentAttributes_All)) && programId) {
        ids.push_back(programId);
    }
    if (knownId) ids.push_back(knownId);
    ids.insert(ids.end(), idHints_.begin(), idHints_.end());
    ids.push_back(0);
    Result first = 0;
    for (size_t i = 0; i < ids.size(); i++) {
        if (std::find(ids.begin(), ids.begin() + long(i), ids[i]) != ids.begin() + long(i)) continue;
        rc = fsOpenFileSystemWithId(&fs, ids[i], type, path, FsContentAttributes_All);
        if (R_SUCCEEDED(rc)) {
            if (i > 0) core_.log("Opened package content with id %016lx", ids[i]);
            return rc;
        }
        if (!first) first = rc;
    }
    return first;
}

void Job::collectIdHints() {
    auto add = [&](u64 id) {
        if (!id) return;
        // A game and its update differ only in bit 11.
        for (u64 v : {id, id ^ 0x800}) {
            if (std::find(idHints_.begin(), idHints_.end(), v) == idHints_.end()) idHints_.push_back(v);
        }
    };
    auto parse16 = [](const std::string& s, size_t at) -> u64 {
        if (s.size() < at + 16) return 0;
        u64 v = 0;
        for (size_t i = at; i < at + 16; i++) {
            char ch = s[i];
            int d = ch >= '0' && ch <= '9' ? ch - '0' : ch >= 'a' && ch <= 'f' ? ch - 'a' + 10 : ch >= 'A' && ch <= 'F' ? ch - 'A' + 10 : -1;
            if (d < 0) return 0;
            v = v << 4 | u64(d);
        }
        return v;
    };
    // Ticket names are the rights id, which starts with the title id.
    for (const auto& e : entries_) {
        if (util::endsWith(util::toLower(e.name), ".tik")) add(parse16(e.name, 0));
    }
    // Package names often carry the title id in brackets, like "Game [0100ABCD12340000][v0].nsp".
    std::string name = util::baseName(path_);
    for (size_t at = name.find('['); at != std::string::npos; at = name.find('[', at + 1)) {
        if (at + 17 < name.size() && name[at + 17] == ']') add(parse16(name, at + 1));
    }
}

// The first file in the root of fs whose name passes `match`, or "" when there is none.
static std::string findFile(FsFileSystem& fs, const std::function<bool(const std::string&)>& match) {
    std::string found;
    FsDir dir;
    if (R_FAILED(fsFsOpenDirectory(&fs, "/", FsDirOpenMode_ReadFiles, &dir))) return found;
    FsDirectoryEntry e;
    s64 count = 0;
    while (found.empty() && R_SUCCEEDED(fsDirRead(&dir, &count, 1, &e)) && count == 1) {
        if (match(e.name)) found = std::string("/") + e.name;
    }
    fsDirClose(&dir);
    return found;
}

static bool readFile(FsFileSystem& fs, const std::string& name, std::string& out, s64 maxSize) {
    out.clear();
    FsFile file;
    if (name.empty() || R_FAILED(fsFsOpenFile(&fs, name.c_str(), FsOpenMode_Read, &file))) return false;
    s64 size = 0;
    u64 got = 0;
    if (R_SUCCEEDED(fsFileGetSize(&file, &size)) && size > 0 && size <= maxSize) {
        out.resize(size_t(size));
        if (R_FAILED(fsFileRead(&file, 0, out.data(), out.size(), FsReadOption_None, &got)) || got != out.size()) out.clear();
    }
    fsFileClose(&file);
    return !out.empty();
}

bool Job::readMeta(const NcmPlaceHolderId& placeholder, nsp::Meta& meta) {
    FsFileSystem fs;
    Result rc = openContent(placeholder, FsFileSystemType_ContentMeta, fs);
    if (R_FAILED(rc)) return fail("Couldn't open the package metadata. The game may need a newer system version", rc);
    std::string data;
    readFile(fs, findFile(fs, [](const std::string& n) { return util::endsWith(util::toLower(n), ".cnmt"); }), data, 16 * 1024 * 1024);
    fsFsClose(&fs);
    if (data.empty()) return fail("Couldn't read the package metadata");
    return nsp::parseMeta(data, meta, error);
}

// Title and icon from control data: a control.nacp and icon_<Language>.dat files.
static void readControl(FsFileSystem& fs, nsp::PackageInfo& out) {
    std::string nacp;
    if (readFile(fs, "/control.nacp", nacp, sizeof(NacpStruct)) && nacp.size() == sizeof(NacpStruct)) {
        auto* n = reinterpret_cast<NacpStruct*>(nacp.data());
        NacpLanguageEntry* lang = nullptr;
        if (R_SUCCEEDED(nacpGetLanguageEntry(n, &lang)) && lang && lang->name[0]) {
            out.title.assign(lang->name, strnlen(lang->name, sizeof(lang->name)));
        }
        out.displayVersion.assign(n->display_version, strnlen(n->display_version, sizeof(n->display_version)));
    }
    std::string icon = findFile(fs, [](const std::string& n) { return n == "icon_AmericanEnglish.dat"; });
    if (icon.empty()) icon = findFile(fs, [](const std::string& n) { return util::startsWith(n, "icon_"); });
    readFile(fs, icon, out.icon, 0x20000);
}

bool Job::inspect(nsp::PackageInfo& out) {
    report_ = false;
    if (!nsp::readEntries(path_, entries_, error)) return false;
    collectIdHints();
    file_ = fopen(path_.c_str(), "rb");
    if (!file_) return fail("Couldn't open the package");
    if (!openServices()) return false;

    // The main content meta decides the title: a game before its update, an update before DLC.
    auto rank = [](uint8_t type) { return type == nsp::MetaApplication ? 0 : type == nsp::MetaPatch ? 1 : 2; };
    std::vector<nsp::Meta> metas;
    for (const auto& e : entries_) {
        if (!util::endsWith(util::toLower(e.name), ".cnmt.nca") || e.size > 16 * 1024 * 1024) continue;
        uint8_t id[16];
        NcmPlaceHolderId ph;
        nsp::Meta meta;
        if (!parseContentId(e.name, id) || !writeContent(e, id, nullptr, ph) || !readMeta(ph, meta)) return false;
        metas.push_back(meta);
    }
    if (metas.empty()) return fail("This package has nothing to install");
    std::stable_sort(metas.begin(), metas.end(), [&](const nsp::Meta& a, const nsp::Meta& b) { return rank(a.type) < rank(b.type); });
    for (const auto& m : metas) out.types.push_back(m.type);
    out.version = metas[0].version;

    for (const auto& c : metas[0].contents) {
        const nsp::Entry* entry = c.type == nsp::ContentControl ? nsp::findEntry(entries_, nsp::hexId(c.id) + ".nca") : nullptr;
        if (!entry || entry->size > 32 * 1024 * 1024) continue;
        NcmPlaceHolderId ph;
        FsFileSystem fs;
        if (!writeContent(*entry, c.id, c.hash, ph)) return false;
        // Control data of content with title key encryption only opens once its ticket is installed.
        Result rc = openContent(ph, FsFileSystemType_ContentControl, fs, metas[0].id);
        if (R_FAILED(rc)) {
            core_.log("Package control data can't be read before installing (0x%x)", rc);
            break;
        }
        readControl(fs, out);
        fsFsClose(&fs);
        break;
    }

    // DLC has no control data, and some packages can't be read yet; the installed game has the same title and icon.
    if (out.title.empty() || out.icon.empty()) {
        auto data = std::make_unique<NsApplicationControlData>();
        u64 size = 0;
        if (R_SUCCEEDED(nsGetApplicationControlData(NsApplicationControlSource_Storage, nsp::applicationId(metas[0]), data.get(),
                                                    sizeof(*data), &size)) &&
            size > sizeof(data->nacp)) {
            NacpLanguageEntry* lang = nullptr;
            if (out.title.empty() && R_SUCCEEDED(nacpGetLanguageEntry(&data->nacp, &lang)) && lang) {
                out.title.assign(lang->name, strnlen(lang->name, sizeof(lang->name)));
            }
            if (out.icon.empty()) out.icon.assign(reinterpret_cast<const char*>(data->icon), size_t(size - sizeof(data->nacp)));
        }
    }
    return true;
}

std::vector<Job::InstalledKey> Job::installedKeys(u64 applicationId) {
    std::vector<InstalledKey> out;
    for (auto& s : stores_) {
        if (!s.open) continue;
        std::vector<NcmContentMetaKey> keys(32);
        s32 total = 0, written = 0;
        for (int attempt = 0; attempt < 2; attempt++) {
            if (R_FAILED(ncmContentMetaDatabaseList(&s.db, &total, &written, keys.data(), s32(keys.size()), NcmContentMetaType_Unknown,
                                                    applicationId, 0, UINT64_MAX, NcmContentInstallType_Full))) {
                written = 0;
                break;
            }
            if (total <= s32(keys.size())) break;
            keys.resize(size_t(total));
        }
        for (s32 i = 0; i < written && i < s32(keys.size()); i++) out.push_back({keys[size_t(i)], &s});
    }
    return out;
}

bool Job::importTickets() {
    if (ticketsDone_) return true;
    ticketsDone_ = true;
    const nsp::Entry* anyCert = nullptr;
    for (const auto& e : entries_) {
        if (util::endsWith(util::toLower(e.name), ".cert")) anyCert = &e;
    }
    auto read = [&](const nsp::Entry& e, std::string& out) {
        if (e.size == 0 || e.size > 1024 * 1024) return false;
        out.resize(size_t(e.size));
        return fseeko(file_, off_t(e.offset), SEEK_SET) == 0 && fread(out.data(), 1, out.size(), file_) == out.size();
    };
    for (const auto& e : entries_) {
        std::string lower = util::toLower(e.name);
        if (!util::endsWith(lower, ".tik")) continue;
        const nsp::Entry* cert = nsp::findEntry(entries_, e.name.substr(0, e.name.size() - 4) + ".cert");
        if (!cert) cert = anyCert;
        if (!cert) return fail("The package has a ticket without its certificate");
        std::string ticket, chain;
        if (!read(e, ticket) || !read(*cert, chain)) return fail("Couldn't read the package's ticket");
        if (!es_) {
            Result rc = smGetService(&esSrv_, "es");
            if (R_FAILED(rc)) return fail("Couldn't open the ticket service", rc);
            es_ = true;
        }
        Result rc = importTicket(&esSrv_, ticket, chain);
        if (R_FAILED(rc)) return fail("The console didn't accept the package's ticket. Signature patches may be missing", rc);
        core_.log("Imported ticket %s", e.name.c_str());
    }
    return true;
}

void Job::removeOld(const nsp::Meta& meta, const std::vector<InstalledKey>& keys, const std::vector<NcmContentId>& keep) {
    for (const auto& k : keys) {
        // Only one update is installed at a time; other content replaces its own older versions.
        bool replaced = k.key.type == meta.type && (k.key.id == meta.id || meta.type == nsp::MetaPatch);
        if (!replaced) continue;
        Store& s = *k.store;
        NcmContentMetaHeader header;
        u64 size = 0;
        if (R_SUCCEEDED(ncmContentMetaDatabaseGet(&s.db, &k.key, &size, &header, sizeof(header))) && size >= sizeof(header)) {
            std::vector<NcmContentInfo> infos(header.content_count);
            s32 count = 0;
            if (!infos.empty() &&
                R_SUCCEEDED(ncmContentMetaDatabaseListContentInfo(&s.db, &count, infos.data(), s32(infos.size()), &k.key, 0))) {
                for (s32 i = 0; i < count && i < s32(infos.size()); i++) {
                    const NcmContentId& id = infos[size_t(i)].content_id;
                    // Content the new version shares with the old one stays.
                    bool kept = &s == &stores_[0] &&
                                std::any_of(keep.begin(), keep.end(), [&](const NcmContentId& c) { return memcmp(c.c, id.c, 16) == 0; });
                    bool has = false;
                    if (!kept && R_SUCCEEDED(ncmContentStorageHas(&s.cs, &has, &id)) && has) ncmContentStorageDelete(&s.cs, &id);
                }
            }
        }
        ncmContentMetaDatabaseRemove(&s.db, &k.key);
        ncmContentMetaDatabaseCommit(&s.db);
        core_.log("Removed %016lx v%u", k.key.id, k.key.version);
    }
}

bool Job::installMeta(const nsp::Entry& entry) {
    Store& target = stores_[0];
    owner_.setStep(nsp::InstallStatus::Step::Copying);

    uint8_t metaId[16];
    if (!parseContentId(entry.name, metaId)) return fail("The package has an unexpected layout");
    NcmPlaceHolderId metaPlaceholder;
    if (!writeContent(entry, metaId, nullptr, metaPlaceholder)) return false;
    nsp::Meta meta;
    if (!readMeta(metaPlaceholder, meta)) return false;

    if (meta.type != nsp::MetaApplication && meta.type != nsp::MetaPatch && meta.type != nsp::MetaAddOnContent &&
        meta.type != nsp::MetaDataPatch) {
        return fail(util::format("This package holds content of type 0x%x, which can't be installed", meta.type));
    }
    u64 applicationId = nsp::applicationId(meta);
    core_.log("Package content %016lx v%u type 0x%x for %016lx, needs system %u", meta.id, meta.version, meta.type,
              applicationId, nsp::requiredSystemVersion(meta));

    uint64_t contentBytes = 0;
    for (const auto& c : meta.contents) contentBytes += c.size;

    std::vector<InstalledKey> keys = installedKeys(applicationId);
    for (const auto& k : keys) {
        if (k.key.id != meta.id || k.key.type != meta.type) continue;
        if (k.key.version == meta.version) {
            core_.log("Already installed, skipping");
            skipped++;
            owner_.addTotal(-int64_t(contentBytes));
            return true;
        }
        if (k.key.version > meta.version && !allowDowngrade_) {
            newerInstalled = true;
            installedVersion = k.key.version;
            packageVersion = meta.version;
            return fail(util::format("Version %u is already installed, which is newer than this one (%u)", k.key.version, meta.version));
        }
    }

    std::vector<Item> items;
    uint64_t needed = 0;
    for (const auto& c : meta.contents) {
        Item item;
        item.info = c;
        item.entry = nsp::findEntry(entries_, nsp::hexId(c.id) + ".nca");
        if (!item.entry) return fail("The package is missing " + nsp::hexId(c.id) + ".nca");
        if (item.entry->size != c.size) return fail(item.entry->name + " has the wrong size");
        NcmContentId cid = contentId(c.id);
        bool has = false;
        item.write = !(R_SUCCEEDED(ncmContentStorageHas(&target.cs, &has, &cid)) && has);
        if (item.write) needed += c.size;
        else owner_.addTotal(-int64_t(c.size));
        items.push_back(item);
    }
    s64 freeBytes = 0;
    if (hosversionAtLeast(2, 0, 0) && R_SUCCEEDED(ncmContentStorageGetFreeSpaceSize(&target.cs, &freeBytes)) && uint64_t(freeBytes) < needed) {
        return fail(util::format("Not enough space: it needs %s and %s is free", util::formatSize(needed).c_str(),
                                 util::formatSize(uint64_t(freeBytes)).c_str()));
    }

    for (auto& item : items) {
        if (item.write && !writeContent(*item.entry, item.info.id, item.info.hash, item.placeholder)) return false;
    }

    // Nothing on the console has changed up to here; failing earlier only leaves placeholders, which are removed.
    owner_.setStep(nsp::InstallStatus::Step::Registering);
    if (!importTickets()) return false;

    std::vector<NcmContentId> keep = {contentId(metaId)};
    for (const auto& item : items) keep.push_back(contentId(item.info.id));
    removeOld(meta, keys, keep);

    std::vector<NcmContentId> registered;
    auto undo = [&] {
        for (auto& id : registered) ncmContentStorageDelete(&target.cs, &id);
    };
    auto registerContent = [&](const uint8_t id[16], const NcmPlaceHolderId& ph) {
        NcmContentId cid = contentId(id);
        bool has = false;
        if (R_SUCCEEDED(ncmContentStorageHas(&target.cs, &has, &cid)) && has) return Result(0);
        Result rc = ncmContentStorageRegister(&target.cs, &cid, &ph);
        if (R_SUCCEEDED(rc)) registered.push_back(cid);
        return rc;
    };
    Result rc = registerContent(metaId, metaPlaceholder);
    for (auto& item : items) {
        if (R_SUCCEEDED(rc) && item.write) rc = registerContent(item.info.id, item.placeholder);
    }
    if (R_FAILED(rc)) {
        undo();
        return fail("Couldn't register the installed content", rc);
    }

    NcmContentMetaKey key = {};
    key.id = meta.id;
    key.version = meta.version;
    key.type = meta.type;
    key.install_type = NcmContentInstallType_Full;
    std::string record = nsp::installRecord(meta, metaId, entry.size, true);
    rc = ncmContentMetaDatabaseSet(&target.db, &key, record.data(), record.size());
    if (R_SUCCEEDED(rc)) rc = ncmContentMetaDatabaseCommit(&target.db);
    if (R_FAILED(rc)) {
        undo();
        return fail("Couldn't save the content record", rc);
    }

    StorageRecord storageRecord = {};
    storageRecord.key = key;
    storageRecord.storageId = u8(target.id);
    rc = pushApplicationRecord(&nsAm_, applicationId, storageRecord);
    if (R_FAILED(rc)) {
        ncmContentMetaDatabaseRemove(&target.db, &key);
        ncmContentMetaDatabaseCommit(&target.db);
        undo();
        return fail("Couldn't add the game to the HOME menu", rc);
    }

    // The console refuses to start a game older than the newest version it launched, which an install may lower.
    if (hosversionAtLeast(6, 0, 0) && (meta.type == nsp::MetaApplication || meta.type == nsp::MetaPatch)) {
        u32 launchVersion = meta.version;
        if (meta.type == nsp::MetaApplication) {
            for (const auto& k : keys) {
                if (k.key.type == nsp::MetaPatch) launchVersion = std::max(launchVersion, k.key.version);
            }
        }
        if (R_SUCCEEDED(rc = avmInitialize())) {
            rc = avmPushLaunchVersion(applicationId, launchVersion);
            avmExit();
        }
        if (R_FAILED(rc)) core_.log("Couldn't set the launch version: 0x%x", rc);
    }

    installed++;
    core_.log("Installed %016lx v%u to %s", meta.id, meta.version, sd_ ? "the SD card" : "system memory");
    readTitle(applicationId);
    return true;
}

void Job::readTitle(u64 applicationId) {
    invalidateControlCache(&nsAm_, applicationId);
    auto data = std::make_unique<NsApplicationControlData>();
    u64 size = 0;
    NacpLanguageEntry* lang = nullptr;
    if (R_SUCCEEDED(nsGetApplicationControlData(NsApplicationControlSource_Storage, applicationId, data.get(), sizeof(*data), &size)) &&
        size >= sizeof(data->nacp) && R_SUCCEEDED(nacpGetLanguageEntry(&data->nacp, &lang)) && lang && lang->name[0]) {
        title.assign(lang->name, strnlen(lang->name, sizeof(lang->name)));
    }
}

} // namespace

std::unique_ptr<nsp::Installer> makeSwitchInstaller(ls::Core& core) {
    return std::make_unique<SwitchInstaller>(core);
}
