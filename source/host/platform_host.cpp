#include "platform.hpp"

#include <arpa/inet.h>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <ifaddrs.h>
#include <net/if.h>
#include <netinet/in.h>
#include <sys/statvfs.h>
#include <thread>

#include "util.hpp"

namespace plat {

void randomBytes(void* buf, size_t len) {
    arc4random_buf(buf, len);
}

uint64_t nowMs() {
    using namespace std::chrono;
    return uint64_t(duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count());
}

void sleepMs(uint32_t ms) {
    std::this_thread::sleep_for(std::chrono::milliseconds(ms));
}

bool localIpv4(uint32_t& addr, uint32_t& mask) {
    if (const char* forced = getenv("LSNX_IP")) {
        mask = htonl(0xFFFFFF00u);
        return util::parseIpv4(forced, addr);
    }
    ifaddrs* list = nullptr;
    if (getifaddrs(&list) != 0) return false;
    bool found = false;
    for (ifaddrs* it = list; it; it = it->ifa_next) {
        if (!it->ifa_addr || it->ifa_addr->sa_family != AF_INET) continue;
        if (!(it->ifa_flags & IFF_UP) || (it->ifa_flags & IFF_LOOPBACK)) continue;
        if (strncmp(it->ifa_name, "en", 2) != 0) continue;
        addr = reinterpret_cast<sockaddr_in*>(it->ifa_addr)->sin_addr.s_addr;
        mask = it->ifa_netmask ? reinterpret_cast<sockaddr_in*>(it->ifa_netmask)->sin_addr.s_addr : htonl(0xFFFFFF00u);
        found = true;
        break;
    }
    freeifaddrs(list);
    return found;
}

std::string deviceModel() {
    return "macOS";
}

std::string systemLanguage() {
    if (const char* forced = getenv("LSNX_LANG")) return forced;
    return "en";
}

std::string dataDir() {
    const char* dir = getenv("LSNX_DATA");
    return dir ? dir : "host-data";
}

std::string homebrewDir() {
    if (const char* dir = getenv("LSNX_HOMEBREW")) return dir;
    return util::joinPath(dataDir(), "switch");
}

std::string homebrewMenuPath() {
    return "";
}

std::string defaultSaveDir() {
    return util::joinPath(dataDir(), "received");
}

void setKeepAwake(bool) {}

uint64_t freeMemory() {
    return 4ull << 30;
}

bool freeSpace(const std::string& dir, uint64_t& bytes) {
    if (const char* fake = getenv("LSNX_FREE_SPACE")) {
        bytes = strtoull(fake, nullptr, 10);
        return true;
    }
    struct statvfs st;
    if (statvfs(dir.c_str(), &st) != 0) return false;
    bytes = uint64_t(st.f_bavail) * st.f_frsize;
    return true;
}

bool createLargeFile(const std::string&) {
    return false;
}

struct Thread::Impl {
    std::thread thread;
};

Thread::~Thread() {
    join();
}

bool Thread::start(std::function<void()> fn, size_t) {
    join();
    impl_ = new Impl();
    impl_->thread = std::thread(std::move(fn));
    return true;
}

void Thread::join() {
    if (!impl_) return;
    if (impl_->thread.joinable()) impl_->thread.join();
    delete impl_;
    impl_ = nullptr;
}

} // namespace plat
