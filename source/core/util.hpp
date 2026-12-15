#pragma once

#include <cstdint>
#include <ctime>
#include <string>
#include <vector>

namespace util {

std::string toLower(std::string s);
std::string trim(const std::string& s);
bool startsWith(const std::string& s, const std::string& prefix);
bool endsWith(const std::string& s, const std::string& suffix);
bool iequals(const std::string& a, const std::string& b);
std::vector<std::string> split(const std::string& s, char sep);

std::string format(const char* fmt, ...) __attribute__((format(printf, 1, 2)));
std::string formatSize(uint64_t bytes);
std::string formatSpeed(double bytesPerSecond);
std::string formatDuration(uint64_t seconds);

std::string randomHex(size_t bytes);
std::string uuidV4();

std::string urlDecode(const std::string& s);
std::string urlEncode(const std::string& s);
std::string base64(const std::string& data);
// A short name for a web browser from its User-Agent, such as "Chrome on Mac".
std::string browserName(const std::string& userAgent);
// The value of one cookie from a Cookie header, empty if it isn't there.
std::string cookie(const std::string& header, const std::string& name);

std::string ipToString(uint32_t networkOrderAddr);
bool parseIpv4(const std::string& s, uint32_t& networkOrderAddr);
std::string ipSuffix(const std::string& ip);

// Path helpers. Paths use '/' separators.
std::string joinPath(const std::string& a, const std::string& b);
std::string baseName(const std::string& path);
std::string parentPath(const std::string& path);
std::string extension(const std::string& name);
bool makeDirs(const std::string& path);
bool fileExists(const std::string& path);
bool isDirectory(const std::string& path);
bool readFile(const std::string& path, std::string& out);
bool writeFileAtomic(const std::string& path, const std::string& data);

// Turns a sender supplied (possibly nested) file name into a safe relative path.
std::string sanitizeRelativePath(const std::string& name);
// Returns `path`, or "name (n).ext" variants of it that do not exist yet.
std::string uniquePath(const std::string& path);

std::string mimeType(const std::string& fileName);
std::string isoTime(time_t t);

// Drops a trailing partial UTF-8 sequence so the string can be cut safely.
std::string utf8Truncate(const std::string& s, size_t maxBytes);
// Decodes the code point at s[i] and advances i. Invalid bytes yield U+FFFD.
uint32_t utf8Next(const std::string& s, size_t& i);

} // namespace util
