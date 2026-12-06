#include "platform.hpp"

#include <atomic>
#include <switch.h>

#include "util.hpp"

namespace plat {

void randomBytes(void* buf, size_t len) {
    randomGet(buf, len);
}

uint64_t nowMs() {
    return armTicksToNs(armGetSystemTick()) / 1000000ull;
}

void sleepMs(uint32_t ms) {
    svcSleepThread(int64_t(ms) * 1000000ll);
}

bool localIpv4(uint32_t& addr, uint32_t& mask) {
    u32 ip = 0, netmask = 0, gateway = 0, dns1 = 0, dns2 = 0;
    if (R_FAILED(nifmGetCurrentIpConfigInfo(&ip, &netmask, &gateway, &dns1, &dns2)) || ip == 0) return false;
    addr = ip;
    mask = netmask;
    return true;
}

std::string deviceModel() {
    return "Nintendo Switch";
}

std::string systemLanguage() {
    static const char* const codes[SetLanguage_Total] = {
        "ja", "en", "fr", "de", "it", "es", "zh-CN", "ko", "nl", "pt", "ru", "zh-TW", "en", "fr", "es", "zh-CN", "zh-TW", "pt-BR",
    };
    u64 code = 0;
    SetLanguage lang;
    std::string out = "en";
    if (R_SUCCEEDED(setInitialize())) {
        if (R_SUCCEEDED(setGetSystemLanguage(&code)) && R_SUCCEEDED(setMakeLanguage(code, &lang)) &&
            lang >= 0 && lang < SetLanguage_Total) {
            out = codes[lang];
        }
        setExit();
    }
    return out;
}

std::string dataDir() {
    return "sdmc:/switch/localsend-nx";
}

std::string homebrewDir() {
    return "sdmc:/switch";
}

std::string homebrewMenuPath() {
    return "sdmc:/hbmenu.nro";
}

std::string defaultSaveDir() {
    return "sdmc:/LocalSend";
}

void setKeepAwake(bool awake) {
    appletSetAutoSleepDisabled(awake);
    // Also covers applet mode, where AutoSleepDisabled has no effect, and stops the screen dimming.
    appletSetMediaPlaybackState(awake);
}

namespace {

// Splits "sdmc:/a/b" into the SD card file system and "/a/b".
FsFileSystem* sdPath(const std::string& path, std::string& rest) {
    if (!util::startsWith(path, "sdmc:/")) return nullptr;
    rest = path.substr(5);
    return fsdevGetDeviceFileSystem("sdmc");
}

} // namespace

uint64_t freeMemory() {
    u64 total = 0, used = 0;
    if (R_FAILED(svcGetInfo(&total, InfoType_TotalMemorySize, CUR_PROCESS_HANDLE, 0)) ||
        R_FAILED(svcGetInfo(&used, InfoType_UsedMemorySize, CUR_PROCESS_HANDLE, 0)) || used > total) {
        return 0;
    }
    return total - used;
}

bool freeSpace(const std::string& dir, uint64_t& bytes) {
    std::string rest;
    FsFileSystem* fs = sdPath(dir, rest);
    s64 free = 0;
    if (!fs || R_FAILED(fsFsGetFreeSpace(fs, "/", &free))) return false;
    bytes = uint64_t(free);
    return true;
}

bool createLargeFile(const std::string& path) {
    // A concatenation file: a folder with the archive bit that Horizon presents as one file,
    // stored as 4 GB parts so it fits on FAT32 as well as exFAT.
    std::string rest;
    FsFileSystem* fs = sdPath(path, rest);
    return fs && R_SUCCEEDED(fsFsCreateFile(fs, rest.c_str(), 0, FsCreateOption_BigFile));
}

struct Thread::Impl {
    ::Thread thread;
    std::function<void()> fn;
};

Thread::~Thread() {
    join();
}

bool Thread::start(std::function<void()> fn, size_t stackSize) {
    join();
    Impl* impl = new Impl();
    impl->fn = std::move(fn);
    auto threadEntry = [](void* arg) { static_cast<Impl*>(arg)->fn(); };
    // The UI renders on core 0, so background threads alternate between cores 1 and 2.
    static std::atomic<int> nextCore{0};
    size_t stack = (stackSize + 0xFFF) & ~size_t(0xFFF);
    int core = 1 + nextCore.fetch_add(1) % 2;
    if (R_FAILED(threadCreate(&impl->thread, threadEntry, impl, nullptr, stack, 0x2C, core)) &&
        R_FAILED(threadCreate(&impl->thread, threadEntry, impl, nullptr, stack, 0x2C, -2))) {
        delete impl;
        return false;
    }
    if (R_FAILED(threadStart(&impl->thread))) {
        threadClose(&impl->thread);
        delete impl;
        return false;
    }
    impl_ = impl;
    return true;
}

void Thread::join() {
    if (!impl_) return;
    threadWaitForExit(&impl_->thread);
    threadClose(&impl_->thread);
    delete impl_;
    impl_ = nullptr;
}

} // namespace plat
