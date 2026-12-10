#pragma once

#include <atomic>
#include <cstdint>
#include <deque>
#include <map>
#include <mutex>
#include <string>

#include "platform.hpp"

namespace ls {

// Game names and icons from api.nlib.cc by application id, fetched on a background thread.
// Found titles are kept in `cacheDir` so each is only fetched once.
class TitleLookup {
public:
    struct Title {
        enum class State { Pending, Found, Missing } state = State::Pending;
        std::string name;
        std::string icon;  // JPEG, may be empty
    };

    // `rootsPath` is a PEM bundle of trusted CAs.
    TitleLookup(std::string rootsPath, std::string cacheDir);
    ~TitleLookup();
    TitleLookup(const TitleLookup&) = delete;
    TitleLookup& operator=(const TitleLookup&) = delete;

    // What is known about the title so far; queues a lookup the first time it's asked for.
    Title get(uint64_t applicationId);

private:
    void run();
    Title fetch(uint64_t applicationId);
    bool loadCached(uint64_t applicationId, Title& out) const;
    void saveCached(uint64_t applicationId, const Title& t) const;

    std::string roots_, dir_;
    std::mutex mutex_;
    std::map<uint64_t, Title> titles_;
    std::deque<uint64_t> queue_;
    bool running_ = false;
    std::atomic<bool> stop_{false};
    plat::Thread thread_;
};

} // namespace ls
