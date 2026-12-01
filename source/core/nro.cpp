#include "nro.hpp"

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <vector>

namespace nro {

// Layout: an NRO header at 0x10 ("NRO0", total size at 0x18), followed at that size by an
// asset header ("ASET") whose sections are relative to the asset header itself.
// The NACP starts with 16 language entries of 0x300 bytes (name 0x200, author 0x100),
// and the display version is at 0x3060.
static constexpr size_t kNacpSize = 0x4000;
static constexpr size_t kNacpVersionOffset = 0x3060;

static uint32_t le32(const uint8_t* p) {
    return uint32_t(p[0]) | uint32_t(p[1]) << 8 | uint32_t(p[2]) << 16 | uint32_t(p[3]) << 24;
}

static uint64_t le64(const uint8_t* p) {
    return uint64_t(le32(p)) | uint64_t(le32(p + 4)) << 32;
}

static std::string fixedString(const uint8_t* p, size_t max) {
    size_t n = 0;
    while (n < max && p[n]) n++;
    return std::string(reinterpret_cast<const char*>(p), n);
}

static bool readAt(FILE* f, uint64_t offset, void* buf, size_t len) {
    return fseek(f, long(offset), SEEK_SET) == 0 && fread(buf, 1, len, f) == len;
}

bool readInfo(const std::string& path, Info& out) {
    FILE* f = fopen(path.c_str(), "rb");
    if (!f) return false;
    bool ok = false;
    uint8_t header[0x20];
    uint8_t assets[0x38];
    if (readAt(f, 0, header, sizeof(header)) && memcmp(header + 0x10, "NRO0", 4) == 0) {
        uint64_t nroSize = le32(header + 0x18);
        if (readAt(f, nroSize, assets, sizeof(assets)) && memcmp(assets, "ASET", 4) == 0) {
            uint64_t nacpOffset = le64(assets + 0x18);
            uint64_t nacpSize = le64(assets + 0x20);
            std::vector<uint8_t> nacp(kNacpSize);
            if (nacpSize >= kNacpSize && readAt(f, nroSize + nacpOffset, nacp.data(), nacp.size())) {
                out.title = fixedString(nacp.data(), 0x200);
                out.author = fixedString(nacp.data() + 0x200, 0x100);
                out.version = fixedString(nacp.data() + kNacpVersionOffset, 0x10);
                ok = !out.title.empty();
            }
        }
    }
    fclose(f);
    return ok;
}

} // namespace nro
