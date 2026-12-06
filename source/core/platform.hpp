#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>

namespace plat {

void randomBytes(void* buf, size_t len);
uint64_t nowMs();
void sleepMs(uint32_t ms);

// IPv4 address and netmask of the active network interface, in network byte order.
bool localIpv4(uint32_t& addr, uint32_t& mask);

std::string deviceModel();
// Console or OS language as a code such as "en", "ja" or "zh-TW".
std::string systemLanguage();
std::string dataDir();
std::string defaultSaveDir();
// Where the Homebrew Menu looks for apps, and the menu's own .nro (empty where there is none).
std::string homebrewDir();
std::string homebrewMenuPath();

// Keeps the console awake while transfers run.
void setKeepAwake(bool awake);

// Memory the app can still allocate.
uint64_t freeMemory();

// Free bytes on the storage holding dir.
bool freeSpace(const std::string& dir, uint64_t& bytes);

// Creates an empty file that may grow past 4 GB even on a FAT32 SD card. Returns false where
// that isn't needed or possible, in which case the caller creates the file normally.
bool createLargeFile(const std::string& path);

class Thread {
public:
    Thread() = default;
    ~Thread();
    Thread(const Thread&) = delete;
    Thread& operator=(const Thread&) = delete;

    bool start(std::function<void()> fn, size_t stackSize = 256 * 1024);
    void join();
    bool started() const { return impl_ != nullptr; }

private:
    struct Impl;
    Impl* impl_ = nullptr;
};

} // namespace plat
