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
std::string dataDir();
std::string defaultSaveDir();

// Keeps the console awake while transfers run.
void setKeepAwake(bool awake);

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
