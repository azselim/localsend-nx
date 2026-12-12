#include "nsp.hpp"

#include <algorithm>
#include <cstdio>
#include <cctype>
#include <cstdlib>
#include <cstring>

#include "util.hpp"

namespace nsp {
namespace {

uint16_t le16(const uint8_t* p) { return uint16_t(p[0] | p[1] << 8); }
uint32_t le32(const uint8_t* p) { return uint32_t(p[0]) | uint32_t(p[1]) << 8 | uint32_t(p[2]) << 16 | uint32_t(p[3]) << 24; }
uint64_t le64(const uint8_t* p) { return uint64_t(le32(p)) | uint64_t(le32(p + 4)) << 32; }
void put16(uint8_t* p, uint16_t v) { p[0] = uint8_t(v); p[1] = uint8_t(v >> 8); }

constexpr size_t kPackagedHeaderSize = 0x20;
constexpr size_t kPackagedInfoSize = 0x38;

} // namespace

namespace {

const char* const kNotPackage = "This isn't an NSP, NSZ or XCI package";
const char* const kDamaged = "The package is damaged or incomplete";

}  // namespace

Locator::Locator(uint64_t fileSize) : fileSize_(fileSize) {}

size_t Locator::size() const {
    if (stage_ == Stage::Done || stage_ == Stage::Failed) return 0;
    return want_ - blob_.size();
}

bool Locator::fail(const std::string& message) {
    if (error_.empty()) error_ = message;
    stage_ = Stage::Failed;
    entries_.clear();
    return false;
}

void Locator::next(uint64_t at, Stage stage) {
    blobAt_ = at;
    blob_.clear();
    want_ = 16;
    stage_ = stage;
}

// A PFS0 or HFS0 file table: its first 16 bytes give its size, then the rest arrives.
bool Locator::table(const char* magic, size_t entrySize, bool& complete) {
    complete = blob_.size() > 16;
    if (complete) return true;
    const auto* p = reinterpret_cast<const uint8_t*>(blob_.data());
    uint32_t count = le32(p + 4), namesSize = le32(p + 8);
    // Packages hold a handful of files; anything far larger isn't one.
    if (memcmp(p, magic, 4) != 0 || count == 0 || count > 4096 || namesSize > 1024 * 1024) return false;
    want_ = 16 + size_t(count) * entrySize + namesSize;
    return true;
}

bool Locator::parse(size_t entrySize, bool gamecard, std::vector<Entry>& out) {
    out.clear();
    const auto* bytes = reinterpret_cast<const uint8_t*>(blob_.data());
    uint32_t count = le32(bytes + 4), namesSize = le32(bytes + 8);
    uint64_t dataStart = blobAt_ + blob_.size();
    const char* names = blob_.data() + 16 + size_t(count) * entrySize;
    for (uint32_t i = 0; i < count; i++) {
        const uint8_t* e = bytes + 16 + size_t(i) * entrySize;
        Entry entry;
        uint64_t relative = le64(e);
        entry.size = le64(e + 8);
        entry.gamecard = gamecard;
        uint32_t nameAt = le32(e + 16);
        if (nameAt >= namesSize || relative > fileSize_ || entry.size > fileSize_) return false;
        entry.offset = dataStart + relative;
        if (entry.offset > fileSize_ - entry.size) return false;
        entry.name.assign(names + nameAt, strnlen(names + nameAt, namesSize - nameAt));
        out.push_back(std::move(entry));
    }
    return true;
}

bool Locator::give(const char* data, size_t size) {
    size = std::min(size, this->size());
    if (size == 0) return stage_ != Stage::Failed;
    blob_.append(data, size);
    if (blob_.size() < want_) return true;
    bool complete = false;
    switch (stage_) {
        case Stage::Detect:
            if (memcmp(blob_.data(), "PFS0", 4) != 0) {
                // A game card image starts with its header, or with a key area before it in full dumps.
                stage_ = Stage::Card;
                want_ = 0x200;
                break;
            }
            stage_ = Stage::Pfs;
            [[fallthrough]];
        case Stage::Pfs:
            if (!table("PFS0", 0x18, complete)) return fail(kNotPackage);
            if (!complete) break;
            if (!parse(0x18, false, entries_)) return fail(kDamaged);
            stage_ = Stage::Done;
            return true;
        case Stage::Card: {
            size_t base = 0;
            if (blob_.size() == 0x200 && memcmp(blob_.data() + 0x100, "HEAD", 4) != 0) {
                want_ = 0x1200;
                break;
            }
            if (blob_.size() == 0x1200) {
                if (memcmp(blob_.data() + 0x1100, "HEAD", 4) != 0) return fail(kNotPackage);
                base = 0x1000;
            }
            // The root partition table, which lists the update, normal and secure partitions. It's at 0xF000 on
            // every card, which also covers images whose header doesn't say.
            uint64_t root = base + le64(reinterpret_cast<const uint8_t*>(blob_.data()) + base + 0x130);
            if (root < offset() || root >= fileSize_) root = base + 0xF000;
            if (root >= fileSize_) return fail(kDamaged);
            next(root, Stage::Root);
            break;
        }
        case Stage::Root: {
            if (!table("HFS0", 0x40, complete)) return fail(kDamaged);
            if (!complete) break;
            std::vector<Entry> partitions;
            if (!parse(0x40, false, partitions)) return fail(kDamaged);
            const Entry* secure = findEntry(partitions, "secure");
            if (!secure) return fail("The game card image has no secure partition");
            next(secure->offset, Stage::Secure);
            break;
        }
        case Stage::Secure:
            if (!table("HFS0", 0x40, complete)) return fail(kDamaged);
            if (!complete) break;
            if (!parse(0x40, true, entries_)) return fail(kDamaged);
            stage_ = Stage::Done;
            return true;
        case Stage::Done:
        case Stage::Failed: break;
    }
    if (stage_ != Stage::Failed && blobAt_ + want_ > fileSize_) return fail(blobAt_ == 0 ? kNotPackage : kDamaged);
    return stage_ != Stage::Failed;
}

bool readEntries(const std::string& path, std::vector<Entry>& out, std::string& error) {
    out.clear();
    FILE* f = fopen(path.c_str(), "rb");
    if (!f) {
        error = "Couldn't open the file";
        return false;
    }
    fseeko(f, 0, SEEK_END);
    Locator locator(uint64_t(ftello(f)));
    std::string buffer;
    while (locator.size() > 0) {
        buffer.resize(locator.size());
        if (fseeko(f, off_t(locator.offset()), SEEK_SET) != 0 || fread(buffer.data(), 1, buffer.size(), f) != buffer.size()) {
            fclose(f);
            error = locator.offset() < 16 ? kNotPackage : kDamaged;
            return false;
        }
        if (!locator.give(buffer.data(), buffer.size())) break;
    }
    fclose(f);
    if (!locator.done()) {
        error = locator.error().empty() ? kNotPackage : locator.error();
        return false;
    }
    out = locator.entries();
    return true;
}

StreamReader::StreamReader(uint64_t fileSize, Handler handler) : handler_(std::move(handler)), locator_(fileSize) {}

bool StreamReader::fail(const std::string& message) {
    if (error_.empty()) error_ = message;
    failed_ = true;
    return false;
}

bool StreamReader::advance() {
    while (current_ < entries_.size()) {
        const Entry& e = entries_[current_];
        if (!inEntry_) {
            if (pos_ < e.offset) return true;
            inEntry_ = true;
        }
        if (pos_ < e.offset + e.size) return true;
        inEntry_ = false;
        current_++;
        if (handler_.end && !handler_.end(e)) return fail("");
    }
    return true;
}

bool StreamReader::write(const char* data, size_t size) {
    if (failed_) return false;
    while (!ready_ && size > 0) {
        // Parts of the package before the headers it needs, like a game card's update partition, are passed over.
        if (pos_ < locator_.offset()) {
            size_t skip = size_t(std::min<uint64_t>(size, locator_.offset() - pos_));
            pos_ += skip, data += skip, size -= skip;
            continue;
        }
        size_t take = std::min(size, locator_.size());
        if (!locator_.give(data, take)) return fail(locator_.error());
        pos_ += take, data += take, size -= take;
        if (!locator_.done()) continue;
        entries_ = locator_.entries();
        std::stable_sort(entries_.begin(), entries_.end(), [](const Entry& a, const Entry& b) { return a.offset < b.offset; });
        for (size_t i = 1; i < entries_.size(); i++) {
            if (entries_[i].offset < entries_[i - 1].offset + entries_[i - 1].size) return fail("The package is damaged or incomplete");
        }
        ready_ = true;
        if (handler_.header && !handler_.header(entries_)) return fail("");
    }
    if (!ready_) return true;
    while (true) {
        if (!advance()) return false;
        if (size == 0) return true;
        if (current_ == entries_.size()) {
            pos_ += size;  // padding after the last file
            return true;
        }
        const Entry& e = entries_[current_];
        if (!inEntry_) {
            size_t skip = size_t(std::min<uint64_t>(size, e.offset - pos_));
            pos_ += skip, data += skip, size -= skip;
            continue;
        }
        size_t take = size_t(std::min<uint64_t>(size, e.offset + e.size - pos_));
        if (handler_.data && !handler_.data(e, pos_ - e.offset, data, take)) return fail("");
        pos_ += take, data += take, size -= take;
    }
}

bool StreamReader::complete() const {
    return ready_ && !failed_ && current_ == entries_.size();
}

const Entry* findEntry(const std::vector<Entry>& entries, const std::string& name) {
    for (const auto& e : entries) {
        if (util::iequals(e.name, name)) return &e;
    }
    return nullptr;
}

bool parseMeta(const std::string& data, Meta& out, std::string& error) {
    out = Meta();
    const auto* p = reinterpret_cast<const uint8_t*>(data.data());
    if (data.size() < kPackagedHeaderSize) {
        error = "The content metadata is too short";
        return false;
    }
    out.id = le64(p);
    out.version = le32(p + 8);
    out.type = p[0xC];
    memcpy(out.header, p + 0xE, sizeof(out.header));
    size_t extSize = le16(out.header), count = le16(out.header + 2);
    size_t infosAt = kPackagedHeaderSize + extSize;
    if (data.size() < infosAt + count * kPackagedInfoSize) {
        error = "The content metadata is truncated";
        return false;
    }
    out.extendedHeader.assign(p + kPackagedHeaderSize, p + infosAt);
    for (size_t i = 0; i < count; i++) {
        const uint8_t* info = p + infosAt + i * kPackagedInfoSize;
        Content c;
        memcpy(c.hash, info, sizeof(c.hash));
        memcpy(c.raw, info + 0x20, sizeof(c.raw));
        memcpy(c.id, c.raw, sizeof(c.id));
        c.size = uint64_t(le32(c.raw + 0x10)) | uint64_t(c.raw[0x14]) << 32;
        c.type = c.raw[0x16];
        if (c.type == ContentDeltaFragment) continue;
        out.contents.push_back(c);
    }
    return true;
}

uint64_t applicationId(uint8_t type, uint64_t id) {
    switch (type) {
        case MetaPatch: return id ^ 0x800;
        case MetaAddOnContent: return (id ^ 0x1000) & ~uint64_t(0xFFF);
        default: return id;
    }
}

uint64_t applicationId(const Meta& meta) {
    const std::vector<uint8_t>& ext = meta.extendedHeader;
    switch (meta.type) {
        case MetaPatch:
        case MetaAddOnContent:
            if (ext.size() >= 8) return le64(ext.data());
            break;
        case MetaDataPatch:
            if (ext.size() >= 16) return le64(ext.data() + 8);
            break;
        default: break;
    }
    return applicationId(meta.type, meta.id);
}

uint32_t requiredSystemVersion(const Meta& meta) {
    if ((meta.type == MetaApplication || meta.type == MetaPatch) && meta.extendedHeader.size() >= 12) {
        return le32(meta.extendedHeader.data() + 8);
    }
    return 0;
}

std::string installRecord(const Meta& meta, const uint8_t metaContentId[16], uint64_t metaSize, bool ignoreSystemVersion) {
    uint8_t header[8];
    memcpy(header, meta.header, sizeof(header));
    put16(header + 2, uint16_t(meta.contents.size() + 1));
    header[7] = 0;  // storage id, filled in by ncm

    std::vector<uint8_t> ext = meta.extendedHeader;
    if (ignoreSystemVersion && (meta.type == MetaApplication || meta.type == MetaPatch) && ext.size() >= 12) {
        memset(ext.data() + 8, 0, 4);
    }

    uint8_t self[kContentInfoSize] = {};
    memcpy(self, metaContentId, 16);
    for (int i = 0; i < 5; i++) self[0x10 + i] = uint8_t(metaSize >> (8 * i));
    self[0x16] = ContentMeta;

    std::string out(reinterpret_cast<const char*>(header), sizeof(header));
    out.append(reinterpret_cast<const char*>(ext.data()), ext.size());
    out.append(reinterpret_cast<const char*>(self), sizeof(self));
    for (const auto& c : meta.contents) out.append(reinterpret_cast<const char*>(c.raw), sizeof(c.raw));
    return out;
}

void parseFileName(const std::string& name, uint64_t& titleId, bool& hasVersion, uint32_t& version) {
    titleId = 0;
    hasVersion = false;
    version = 0;
    auto isHex = [](char c) { return isxdigit(static_cast<unsigned char>(c)) != 0; };
    auto isWord = [](char c) { return isalnum(static_cast<unsigned char>(c)) != 0; };
    // A title id is 16 hex digits starting with 01, wherever it is: "[0100ABCD12340000]", "_0100ABCD12340000_", ...
    for (size_t at = 0; at < name.size() && !titleId;) {
        if (!isHex(name[at])) {
            at++;
            continue;
        }
        size_t end = at;
        while (end < name.size() && isHex(name[end])) end++;
        if (end - at == 16 && name.compare(at, 2, "01") == 0 && (end == name.size() || !isWord(name[end]))) {
            titleId = strtoull(name.substr(at, 16).c_str(), nullptr, 16);
        }
        at = end;
    }
    // The version is a v and digits standing alone: "[v196608]", "_v0", " v65536". "v1.2" is a display version, not this.
    for (size_t at = 0; at < name.size() && !hasVersion; at++) {
        if ((name[at] != 'v' && name[at] != 'V') || (at > 0 && isWord(name[at - 1]))) continue;
        size_t end = at + 1;
        while (end < name.size() && isdigit(static_cast<unsigned char>(name[end]))) end++;
        bool dotted = end + 1 < name.size() && name[end] == '.' && isdigit(static_cast<unsigned char>(name[end + 1]));
        if (end == at + 1 || end - at > 11 || (end < name.size() && isWord(name[end])) || dotted) continue;
        unsigned long long v = strtoull(name.c_str() + at + 1, nullptr, 10);
        if (v <= 0xFFFFFFFFull) hasVersion = true, version = uint32_t(v);
    }
}

std::string titleFromFileName(const std::string& name) {
    uint64_t id = 0;
    bool hasVersion = false;
    uint32_t version = 0;
    parseFileName(name, id, hasVersion, version);
    if (!id) return "";
    std::string base = name;
    size_t dot = base.rfind('.');
    if (dot != std::string::npos) base.resize(dot);
    // Drops bracketed tags, the id and version wherever they are, and the separators left around them.
    std::string out;
    int depth = 0;
    for (char c : base) {
        if (c == '[' || c == '(' || c == '{') depth++;
        else if ((c == ']' || c == ')' || c == '}') && depth > 0) depth--;
        else if (depth == 0) out += c == '_' ? ' ' : c;
    }
    std::string words, word;
    auto flush = [&] {
        uint64_t wordId = 0;
        bool wordHasVersion = false;
        uint32_t wordVersion = 0;
        parseFileName(word, wordId, wordHasVersion, wordVersion);
        bool tag = wordId || (wordHasVersion && word.size() > 1 && (word[0] == 'v' || word[0] == 'V'));
        if (!word.empty() && !tag) words += (words.empty() ? "" : " ") + word;
        word.clear();
    };
    for (char c : out) {
        if (c == ' ') flush();
        else word += c;
    }
    flush();
    while (!words.empty() && (words.back() == '-' || words.back() == ' ')) words.pop_back();
    while (!words.empty() && (words.front() == '-' || words.front() == ' ')) words.erase(0, 1);
    return words;
}

uint8_t guessType(uint64_t titleId) {
    switch (titleId & 0xFFF) {
        case 0x000: return MetaApplication;
        case 0x800: return MetaPatch;
        default: return MetaAddOnContent;
    }
}

bool isPackageName(const std::string& name) {
    std::string ext = util::extension(name);
    return util::iequals(ext, "nsp") || util::iequals(ext, "nsz") || util::iequals(ext, "xci");
}

std::string hexId(const uint8_t id[16]) {
    static const char digits[] = "0123456789abcdef";
    std::string s(32, '0');
    for (int i = 0; i < 16; i++) {
        s[size_t(i) * 2] = digits[id[i] >> 4];
        s[size_t(i) * 2 + 1] = digits[id[i] & 15];
    }
    return s;
}

} // namespace nsp
