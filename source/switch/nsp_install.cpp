#include "nsp_install.hpp"

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <switch.h>
#include <vector>

#include "platform.hpp"
#include "util.hpp"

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

class SwitchInstaller;

// One run of the installer over a single .nsp.
class Job {
public:
    Job(SwitchInstaller& owner, ls::Core& core, const std::string& path, nsp::Storage storage, bool allowDowngrade)
        : owner_(owner), core_(core), path_(path), sd_(storage == nsp::Storage::SdCard), allowDowngrade_(allowDowngrade) {}
    ~Job();

    bool run();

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
    FILE* file_ = nullptr;
    std::vector<nsp::Entry> entries_;
    std::vector<uint8_t> buffer_;
    Store stores_[2];  // the target first, then the other storage when it's available
    bool ncm_ = false, ns_ = false, nsAmOwned_ = false, es_ = false, ticketsDone_ = false;
    Service nsAm_{}, esSrv_{};
    std::vector<NcmPlaceHolderId> placeholders_;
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
    buffer_.resize(kChunk);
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
    for (uint64_t at = 0; at < entry.size;) {
        if (owner_.canceled()) {
            canceled = true;
            return fail("Canceled");
        }
        size_t n = size_t(std::min<uint64_t>(buffer_.size(), entry.size - at));
        if (fread(buffer_.data(), 1, n, file_) != n) return fail("Couldn't read the package");
        sha256ContextUpdate(&sha, buffer_.data(), n);
        rc = ncmContentStorageWritePlaceHolder(cs, &out, at, buffer_.data(), n);
        if (R_FAILED(rc)) return fail("Couldn't write " + entry.name, rc);
        at += n;
        owner_.addDone(n);
    }
    uint8_t hash[32];
    sha256ContextGetHash(&sha, hash);
    // Content ids are the first half of the SHA-256 of the content, and the meta lists the full hash.
    if (memcmp(hash, id, 16) != 0 || (fullHash && memcmp(hash, fullHash, 32) != 0)) {
        return fail(entry.name + " is damaged. Try sending the package again.");
    }
    return true;
}

bool Job::readMeta(const NcmPlaceHolderId& placeholder, nsp::Meta& meta) {
    NcmContentStorage* cs = &stores_[0].cs;
    if (hosversionAtLeast(3, 0, 0)) ncmContentStorageFlushPlaceHolder(cs);
    char path[FS_MAX_PATH] = {};
    Result rc = ncmContentStorageGetPlaceHolderPath(cs, path, sizeof(path), &placeholder);
    if (R_FAILED(rc)) return fail("Couldn't find the package metadata", rc);

    // Newer firmware wants the program id of the content when opening it; it can be read without keys.
    u64 programId = 0;
    if (hosversionAtLeast(17, 0, 0) && R_FAILED(fsGetProgramId(&programId, path, FsContentAttributes_All))) programId = 0;
    FsFileSystem fs;
    rc = fsOpenFileSystemWithId(&fs, programId, FsFileSystemType_ContentMeta, path, FsContentAttributes_All);
    if (R_FAILED(rc) && programId) rc = fsOpenFileSystemWithId(&fs, 0, FsFileSystemType_ContentMeta, path, FsContentAttributes_All);
    if (R_FAILED(rc)) return fail("Couldn't open the package metadata. The game may need a newer system version", rc);

    std::string name;
    FsDir dir;
    if (R_SUCCEEDED(fsFsOpenDirectory(&fs, "/", FsDirOpenMode_ReadFiles, &dir))) {
        FsDirectoryEntry e;
        s64 count = 0;
        while (name.empty() && R_SUCCEEDED(fsDirRead(&dir, &count, 1, &e)) && count == 1) {
            if (util::endsWith(util::toLower(e.name), ".cnmt")) name = std::string("/") + e.name;
        }
        fsDirClose(&dir);
    }
    std::string data;
    FsFile file;
    if (!name.empty() && R_SUCCEEDED(rc = fsFsOpenFile(&fs, name.c_str(), FsOpenMode_Read, &file))) {
        s64 size = 0;
        u64 got = 0;
        if (R_SUCCEEDED(rc = fsFileGetSize(&file, &size)) && size > 0 && size < 16 * 1024 * 1024) {
            data.resize(size_t(size));
            rc = fsFileRead(&file, 0, data.data(), data.size(), FsReadOption_None, &got);
            if (R_SUCCEEDED(rc) && got != data.size()) data.clear();
        }
        fsFileClose(&file);
    }
    fsFsClose(&fs);
    if (data.empty()) return fail("Couldn't read the package metadata", name.empty() ? 0 : rc);
    return nsp::parseMeta(data, meta, error);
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
    std::string hex = entry.name.substr(0, 32);
    for (int i = 0; i < 16; i++) {
        unsigned v = 0;
        if (hex.size() < 32 || sscanf(hex.c_str() + i * 2, "%2x", &v) != 1) return fail("The package has an unexpected layout");
        metaId[i] = uint8_t(v);
    }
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
