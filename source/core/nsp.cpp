#include "nsp.hpp"

#include <cstdio>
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

bool readEntries(const std::string& path, std::vector<Entry>& out, std::string& error) {
    out.clear();
    FILE* f = fopen(path.c_str(), "rb");
    if (!f) {
        error = "Couldn't open the file";
        return false;
    }
    std::string table;
    uint8_t head[16];
    bool ok = fread(head, 1, sizeof(head), f) == sizeof(head) && memcmp(head, "PFS0", 4) == 0;
    uint32_t count = ok ? le32(head + 4) : 0, namesSize = ok ? le32(head + 8) : 0;
    // Packages hold a handful of files; anything far larger is not an .nsp.
    ok = ok && count > 0 && count <= 4096 && namesSize <= 1024 * 1024;
    if (ok) {
        table.resize(size_t(count) * 0x18 + namesSize);
        ok = fread(table.data(), 1, table.size(), f) == table.size();
    }
    fseeko(f, 0, SEEK_END);
    uint64_t fileSize = uint64_t(ftello(f));
    fclose(f);
    if (!ok) {
        error = "This isn't an NSP package";
        return false;
    }
    uint64_t dataStart = 16 + table.size();
    const auto* bytes = reinterpret_cast<const uint8_t*>(table.data());
    const char* names = table.data() + size_t(count) * 0x18;
    for (uint32_t i = 0; i < count; i++) {
        const uint8_t* e = bytes + size_t(i) * 0x18;
        Entry entry;
        entry.offset = dataStart + le64(e);
        entry.size = le64(e + 8);
        uint32_t nameAt = le32(e + 16);
        if (nameAt >= namesSize || entry.offset < dataStart || entry.size > fileSize || entry.offset > fileSize - entry.size) {
            error = "The package is damaged or incomplete";
            out.clear();
            return false;
        }
        entry.name.assign(names + nameAt, strnlen(names + nameAt, namesSize - nameAt));
        out.push_back(std::move(entry));
    }
    return true;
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
