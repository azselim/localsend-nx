#include "nro.hpp"

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <dirent.h>
#include <vector>

#include "util.hpp"

namespace nro {

// Layout: an NRO header at 0x10 ("NRO0", total size at 0x18), followed at that size by an
// asset header ("ASET") whose sections are relative to the asset header itself.
// The NACP starts with 16 language entries of 0x300 bytes (name 0x200, author 0x100),
// and the display version is at 0x3060.
static constexpr size_t kNacpSize = 0x4000;
static constexpr size_t kNacpVersionOffset = 0x3060;
static constexpr uint64_t kMaxIconSize = 512 * 1024;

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

bool readInfo(const std::string& path, Info& out, bool withIcon) {
    FILE* f = fopen(path.c_str(), "rb");
    if (!f) return false;
    bool ok = false;
    uint8_t header[0x20];
    uint8_t assets[0x38];
    if (readAt(f, 0, header, sizeof(header)) && memcmp(header + 0x10, "NRO0", 4) == 0) {
        uint64_t nroSize = le32(header + 0x18);
        if (readAt(f, nroSize, assets, sizeof(assets)) && memcmp(assets, "ASET", 4) == 0) {
            uint64_t iconOffset = le64(assets + 0x08);
            uint64_t iconSize = le64(assets + 0x10);
            uint64_t nacpOffset = le64(assets + 0x18);
            uint64_t nacpSize = le64(assets + 0x20);
            std::vector<uint8_t> nacp(kNacpSize);
            if (nacpSize >= kNacpSize && readAt(f, nroSize + nacpOffset, nacp.data(), nacp.size())) {
                out.title = fixedString(nacp.data(), 0x200);
                out.author = fixedString(nacp.data() + 0x200, 0x100);
                out.version = fixedString(nacp.data() + kNacpVersionOffset, 0x10);
                ok = !out.title.empty();
            }
            out.icon.clear();
            if (ok && withIcon && iconSize > 0 && iconSize <= kMaxIconSize) {
                out.icon.resize(size_t(iconSize));
                if (!readAt(f, nroSize + iconOffset, &out.icon[0], out.icon.size())) out.icon.clear();
            }
        }
    }
    fclose(f);
    return ok;
}

static std::string trimmedLower(const std::string& s) {
    return util::toLower(util::trim(s));
}

bool sameApp(const Info& a, const Info& b) {
    return trimmedLower(a.title) == trimmedLower(b.title) && trimmedLower(a.author) == trimmedLower(b.author);
}

static bool parseVersion(std::string s, std::vector<long>& parts) {
    s = util::trim(s);
    if (!s.empty() && (s[0] == 'v' || s[0] == 'V')) s.erase(0, 1);
    if (s.empty()) return false;
    for (const auto& p : util::split(s, '.')) {
        if (p.empty() || p.size() > 9 || p.find_first_not_of("0123456789") != std::string::npos) return false;
        parts.push_back(atol(p.c_str()));
    }
    return true;
}

int compareVersions(const std::string& a, const std::string& b) {
    std::vector<long> pa, pb;
    if (!parseVersion(a, pa) || !parseVersion(b, pb)) return 2;
    while (pa.size() < pb.size()) pa.push_back(0);
    while (pb.size() < pa.size()) pb.push_back(0);
    for (size_t i = 0; i < pa.size(); i++) {
        if (pa[i] != pb[i]) return pa[i] < pb[i] ? -1 : 1;
    }
    return 0;
}

std::vector<Installed> findInstalled(const std::string& dir, const std::string& extraFile) {
    std::vector<Installed> out;
    auto add = [&out](const std::string& path) {
        Installed app;
        if (readInfo(path, app.info)) {
            app.path = path;
            out.push_back(std::move(app));
        }
    };
    auto isNro = [](const std::string& name) { return util::toLower(util::extension(name)) == "nro"; };
    if (!extraFile.empty()) add(extraFile);
    DIR* d = opendir(dir.c_str());
    if (!d) return out;
    std::vector<std::string> subdirs;
    while (dirent* e = readdir(d)) {
        std::string name = e->d_name;
        if (name.empty() || name[0] == '.') continue;
        std::string path = util::joinPath(dir, name);
        if (isNro(name)) add(path);
        else if (util::isDirectory(path)) subdirs.push_back(path);
    }
    closedir(d);
    for (const auto& sub : subdirs) {
        DIR* sd = opendir(sub.c_str());
        if (!sd) continue;
        while (dirent* e = readdir(sd)) {
            std::string name = e->d_name;
            if (!name.empty() && name[0] != '.' && isNro(name)) add(util::joinPath(sub, name));
        }
        closedir(sd);
    }
    return out;
}

std::string installPath(const std::string& dir, const Info& info) {
    std::string name = util::sanitizeRelativePath(util::trim(info.title));
    for (char& c : name) {
        if (c == '/') c = '_';
    }
    return util::uniquePath(util::joinPath(util::joinPath(dir, name), name + ".nro"));
}

bool moveInto(const std::string& from, const std::string& to, std::string& error) {
    if (!util::makeDirs(util::parentPath(to))) {
        error = "Couldn't create " + util::parentPath(to);
        return false;
    }
    if (!util::fileExists(to)) {
        if (rename(from.c_str(), to.c_str()) == 0) return true;
        error = "Couldn't move the file into place";
        return false;
    }
    std::string backup = to + ".old";
    remove(backup.c_str());
    if (rename(to.c_str(), backup.c_str()) != 0) {
        error = "Couldn't move the installed version aside";
        return false;
    }
    if (rename(from.c_str(), to.c_str()) != 0) {
        rename(backup.c_str(), to.c_str());
        error = "Couldn't move the new version into place";
        return false;
    }
    remove(backup.c_str());
    return true;
}

} // namespace nro
