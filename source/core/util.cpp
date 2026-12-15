#include "util.hpp"

#include <cerrno>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <sys/socket.h>
#include <sys/stat.h>
#include <arpa/inet.h>
#include <unistd.h>

#include "platform.hpp"

namespace util {

std::string toLower(std::string s) {
    for (auto& c : s) {
        if (c >= 'A' && c <= 'Z') c = char(c - 'A' + 'a');
    }
    return s;
}

std::string trim(const std::string& s) {
    size_t a = 0, b = s.size();
    while (a < b && (s[a] == ' ' || s[a] == '\t' || s[a] == '\r' || s[a] == '\n')) a++;
    while (b > a && (s[b - 1] == ' ' || s[b - 1] == '\t' || s[b - 1] == '\r' || s[b - 1] == '\n')) b--;
    return s.substr(a, b - a);
}

bool startsWith(const std::string& s, const std::string& prefix) {
    return s.size() >= prefix.size() && s.compare(0, prefix.size(), prefix) == 0;
}

bool endsWith(const std::string& s, const std::string& suffix) {
    return s.size() >= suffix.size() && s.compare(s.size() - suffix.size(), suffix.size(), suffix) == 0;
}

bool iequals(const std::string& a, const std::string& b) {
    return a.size() == b.size() && toLower(a) == toLower(b);
}

std::vector<std::string> split(const std::string& s, char sep) {
    std::vector<std::string> out;
    size_t start = 0;
    while (true) {
        size_t pos = s.find(sep, start);
        if (pos == std::string::npos) {
            out.push_back(s.substr(start));
            break;
        }
        out.push_back(s.substr(start, pos - start));
        start = pos + 1;
    }
    return out;
}

std::string format(const char* fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    char small[256];
    va_list ap2;
    va_copy(ap2, ap);
    int n = vsnprintf(small, sizeof(small), fmt, ap);
    va_end(ap);
    if (n < 0) {
        va_end(ap2);
        return {};
    }
    if (size_t(n) < sizeof(small)) {
        va_end(ap2);
        return std::string(small, size_t(n));
    }
    std::string out(size_t(n) + 1, '\0');
    vsnprintf(out.data(), out.size(), fmt, ap2);
    va_end(ap2);
    out.resize(size_t(n));
    return out;
}

std::string formatSize(uint64_t bytes) {
    if (bytes < 1024) return format("%llu B", (unsigned long long)bytes);
    const char* units[] = {"KB", "MB", "GB", "TB"};
    double v = double(bytes) / 1024.0;
    int u = 0;
    while (v >= 1024.0 && u < 3) {
        v /= 1024.0;
        u++;
    }
    return format(v < 10 ? "%.2f %s" : (v < 100 ? "%.1f %s" : "%.0f %s"), v, units[u]);
}

std::string formatSpeed(double bytesPerSecond) {
    if (bytesPerSecond < 0) bytesPerSecond = 0;
    return formatSize(uint64_t(bytesPerSecond)) + "/s";
}

std::string formatDuration(uint64_t seconds) {
    if (seconds < 60) return format("%llus", (unsigned long long)seconds);
    if (seconds < 3600) return format("%llum %02llus", (unsigned long long)(seconds / 60), (unsigned long long)(seconds % 60));
    return format("%lluh %02llum", (unsigned long long)(seconds / 3600), (unsigned long long)((seconds / 60) % 60));
}

std::string randomHex(size_t bytes) {
    std::vector<uint8_t> buf(bytes);
    plat::randomBytes(buf.data(), buf.size());
    static const char* hex = "0123456789abcdef";
    std::string out;
    out.reserve(bytes * 2);
    for (uint8_t b : buf) {
        out.push_back(hex[b >> 4]);
        out.push_back(hex[b & 15]);
    }
    return out;
}

std::string uuidV4() {
    uint8_t b[16];
    plat::randomBytes(b, sizeof(b));
    b[6] = uint8_t((b[6] & 0x0F) | 0x40);
    b[8] = uint8_t((b[8] & 0x3F) | 0x80);
    return format("%02x%02x%02x%02x-%02x%02x-%02x%02x-%02x%02x-%02x%02x%02x%02x%02x%02x",
                  b[0], b[1], b[2], b[3], b[4], b[5], b[6], b[7], b[8], b[9], b[10], b[11], b[12], b[13], b[14], b[15]);
}

static int hexValue(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

std::string urlDecode(const std::string& s) {
    std::string out;
    out.reserve(s.size());
    for (size_t i = 0; i < s.size(); i++) {
        if (s[i] == '%' && i + 2 < s.size()) {
            int hi = hexValue(s[i + 1]);
            int lo = hexValue(s[i + 2]);
            if (hi >= 0 && lo >= 0) {
                out.push_back(char(hi * 16 + lo));
                i += 2;
                continue;
            }
        }
        out.push_back(s[i] == '+' ? ' ' : s[i]);
    }
    return out;
}

std::string base64(const std::string& data) {
    static const char* digits = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string out;
    out.reserve((data.size() + 2) / 3 * 4);
    for (size_t i = 0; i < data.size(); i += 3) {
        uint32_t n = uint32_t(uint8_t(data[i])) << 16;
        if (i + 1 < data.size()) n |= uint32_t(uint8_t(data[i + 1])) << 8;
        if (i + 2 < data.size()) n |= uint8_t(data[i + 2]);
        out += digits[(n >> 18) & 63];
        out += digits[(n >> 12) & 63];
        out += i + 1 < data.size() ? digits[(n >> 6) & 63] : '=';
        out += i + 2 < data.size() ? digits[n & 63] : '=';
    }
    return out;
}

std::string browserName(const std::string& ua) {
    auto has = [&](const char* s) { return ua.find(s) != std::string::npos; };
    const char* browser = has("Edg/") ? "Edge" : has("OPR/") ? "Opera" : has("SamsungBrowser/") ? "Samsung Internet"
                        : has("Firefox/") || has("FxiOS/") ? "Firefox" : has("Chrome/") || has("CriOS/") ? "Chrome"
                        : has("Safari/") ? "Safari" : "Browser";
    const char* os = has("iPhone") ? "iPhone" : has("iPad") ? "iPad" : has("Android") ? "Android" : has("CrOS") ? "ChromeOS"
                   : has("Mac OS X") || has("Macintosh") ? "Mac" : has("Windows") ? "Windows" : has("Linux") ? "Linux" : nullptr;
    return os ? format("%s on %s", browser, os) : browser;
}

std::string cookie(const std::string& header, const std::string& name) {
    size_t at = 0;
    while (at < header.size()) {
        size_t end = header.find(';', at);
        if (end == std::string::npos) end = header.size();
        std::string part = trim(header.substr(at, end - at));
        size_t eq = part.find('=');
        if (eq != std::string::npos && part.compare(0, eq, name) == 0 && eq == name.size()) return part.substr(eq + 1);
        at = end + 1;
    }
    return "";
}

std::string urlEncode(const std::string& s) {
    static const char* hex = "0123456789ABCDEF";
    std::string out;
    for (unsigned char c : s) {
        if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '.' || c == '~') {
            out.push_back(char(c));
        } else {
            out.push_back('%');
            out.push_back(hex[c >> 4]);
            out.push_back(hex[c & 15]);
        }
    }
    return out;
}

std::string ipToString(uint32_t addr) {
    in_addr a;
    a.s_addr = addr;
    char buf[INET_ADDRSTRLEN] = {};
    inet_ntop(AF_INET, &a, buf, sizeof(buf));
    return buf;
}

bool parseIpv4(const std::string& s, uint32_t& addr) {
    in_addr a;
    if (inet_pton(AF_INET, s.c_str(), &a) != 1) return false;
    addr = a.s_addr;
    return true;
}

std::string ipSuffix(const std::string& ip) {
    size_t pos = ip.rfind('.');
    return pos == std::string::npos ? ip : ip.substr(pos + 1);
}

std::string joinPath(const std::string& a, const std::string& b) {
    if (a.empty()) return b;
    if (b.empty()) return a;
    if (a.back() == '/') return a + (b.front() == '/' ? b.substr(1) : b);
    return a + (b.front() == '/' ? b : "/" + b);
}

std::string baseName(const std::string& path) {
    size_t end = path.size();
    while (end > 1 && path[end - 1] == '/') end--;
    size_t pos = path.rfind('/', end - 1);
    return pos == std::string::npos ? path.substr(0, end) : path.substr(pos + 1, end - pos - 1);
}

std::string parentPath(const std::string& path) {
    size_t end = path.size();
    while (end > 1 && path[end - 1] == '/') end--;
    size_t pos = path.rfind('/', end - 1);
    if (pos == std::string::npos) return "";
    if (pos == 0) return "/";
    // Keep the root of device paths such as "sdmc:/".
    if (path[pos - 1] == ':') return path.substr(0, pos + 1);
    return path.substr(0, pos);
}

std::string extension(const std::string& name) {
    std::string base = baseName(name);
    size_t pos = base.rfind('.');
    if (pos == std::string::npos || pos == 0) return "";
    return toLower(base.substr(pos + 1));
}

bool makeDirs(const std::string& path) {
    if (path.empty()) return false;
    if (isDirectory(path)) return true;
    size_t start = path.find(":/");
    start = start == std::string::npos ? 1 : start + 2;
    for (size_t pos = path.find('/', start); ; pos = path.find('/', pos + 1)) {
        std::string part = pos == std::string::npos ? path : path.substr(0, pos);
        if (!part.empty() && !isDirectory(part)) {
            if (mkdir(part.c_str(), 0777) != 0 && errno != EEXIST) return false;
        }
        if (pos == std::string::npos) break;
    }
    return isDirectory(path);
}

bool fileExists(const std::string& path) {
    struct stat st;
    return stat(path.c_str(), &st) == 0;
}

bool isDirectory(const std::string& path) {
    struct stat st;
    return stat(path.c_str(), &st) == 0 && S_ISDIR(st.st_mode);
}

bool readFile(const std::string& path, std::string& out) {
    FILE* f = fopen(path.c_str(), "rb");
    if (!f) return false;
    out.clear();
    char buf[16384];
    size_t n;
    while ((n = fread(buf, 1, sizeof(buf), f)) > 0) out.append(buf, n);
    bool ok = !ferror(f);
    fclose(f);
    return ok;
}

bool writeFileAtomic(const std::string& path, const std::string& data) {
    std::string tmp = path + ".tmp";
    FILE* f = fopen(tmp.c_str(), "wb");
    if (!f) return false;
    bool ok = fwrite(data.data(), 1, data.size(), f) == data.size();
    ok = (fclose(f) == 0) && ok;
    if (!ok) {
        remove(tmp.c_str());
        return false;
    }
    remove(path.c_str());
    return rename(tmp.c_str(), path.c_str()) == 0;
}

static std::string sanitizeComponent(const std::string& in) {
    std::string out;
    for (unsigned char c : in) {
        if (c < 0x20 || c == '\\' || c == ':' || c == '*' || c == '?' || c == '"' || c == '<' || c == '>' || c == '|') {
            out.push_back('_');
        } else {
            out.push_back(char(c));
        }
    }
    // FAT does not allow trailing dots or spaces.
    while (!out.empty() && (out.back() == '.' || out.back() == ' ')) out.pop_back();
    if (out.size() > 200) {
        std::string ext = extension(out);
        out = utf8Truncate(out, ext.empty() ? 200 : 199 - ext.size());
        if (!ext.empty()) out += "." + ext;
    }
    return out;
}

std::string sanitizeRelativePath(const std::string& name) {
    std::string normalized = name;
    for (auto& c : normalized) {
        if (c == '\\') c = '/';
    }
    std::string out;
    for (const auto& part : split(normalized, '/')) {
        if (part.empty() || part == "." || part == "..") continue;
        std::string clean = sanitizeComponent(part);
        if (clean.empty()) continue;
        out = out.empty() ? clean : out + "/" + clean;
    }
    return out.empty() ? "file" : out;
}

std::string uniquePath(const std::string& path) {
    if (!fileExists(path)) return path;
    std::string dir = parentPath(path);
    std::string base = baseName(path);
    std::string ext;
    size_t dot = base.rfind('.');
    if (dot != std::string::npos && dot > 0) {
        ext = base.substr(dot);
        base = base.substr(0, dot);
    }
    for (int i = 1; i < 10000; i++) {
        std::string candidate = joinPath(dir, format("%s (%d)%s", base.c_str(), i, ext.c_str()));
        if (!fileExists(candidate)) return candidate;
    }
    return joinPath(dir, base + "-" + randomHex(4) + ext);
}

std::string mimeType(const std::string& fileName) {
    struct Entry {
        const char* ext;
        const char* mime;
    };
    static const Entry table[] = {
        {"jpg", "image/jpeg"}, {"jpeg", "image/jpeg"}, {"png", "image/png"}, {"gif", "image/gif"},
        {"webp", "image/webp"}, {"bmp", "image/bmp"}, {"heic", "image/heic"}, {"svg", "image/svg+xml"},
        {"mp4", "video/mp4"}, {"mov", "video/quicktime"}, {"mkv", "video/x-matroska"}, {"webm", "video/webm"},
        {"avi", "video/x-msvideo"}, {"mp3", "audio/mpeg"}, {"wav", "audio/wav"}, {"ogg", "audio/ogg"},
        {"flac", "audio/flac"}, {"m4a", "audio/mp4"}, {"txt", "text/plain"}, {"md", "text/markdown"},
        {"json", "application/json"}, {"xml", "application/xml"}, {"html", "text/html"}, {"csv", "text/csv"},
        {"log", "text/plain"}, {"ini", "text/plain"}, {"pdf", "application/pdf"}, {"zip", "application/zip"},
        {"7z", "application/x-7z-compressed"}, {"rar", "application/vnd.rar"}, {"gz", "application/gzip"},
        {"apk", "application/vnd.android.package-archive"}, {"nro", "application/octet-stream"},
        {"nsp", "application/octet-stream"}, {"nsz", "application/octet-stream"}, {"xci", "application/octet-stream"},
    };
    std::string ext = extension(fileName);
    for (const auto& e : table) {
        if (ext == e.ext) return e.mime;
    }
    return "application/octet-stream";
}

std::string isoTime(time_t t) {
    struct tm tmv;
    gmtime_r(&t, &tmv);
    char buf[32];
    strftime(buf, sizeof(buf), "%Y-%m-%dT%H:%M:%SZ", &tmv);
    return buf;
}

std::string utf8Truncate(const std::string& s, size_t maxBytes) {
    if (s.size() <= maxBytes) return s;
    size_t end = maxBytes;
    while (end > 0 && (uint8_t(s[end]) & 0xC0) == 0x80) end--;
    return s.substr(0, end);
}

uint32_t utf8Next(const std::string& s, size_t& i) {
    uint8_t c = uint8_t(s[i]);
    int extra;
    uint32_t cp;
    if (c < 0x80) {
        i++;
        return c;
    } else if ((c & 0xE0) == 0xC0) {
        extra = 1;
        cp = c & 0x1F;
    } else if ((c & 0xF0) == 0xE0) {
        extra = 2;
        cp = c & 0x0F;
    } else if ((c & 0xF8) == 0xF0) {
        extra = 3;
        cp = c & 0x07;
    } else {
        i++;
        return 0xFFFD;
    }
    if (i + size_t(extra) >= s.size()) {
        i = s.size();
        return 0xFFFD;
    }
    for (int k = 1; k <= extra; k++) {
        uint8_t cc = uint8_t(s[i + size_t(k)]);
        if ((cc & 0xC0) != 0x80) {
            i += size_t(k);
            return 0xFFFD;
        }
        cp = (cp << 6) | (cc & 0x3F);
    }
    i += size_t(extra) + 1;
    return cp;
}

} // namespace util
