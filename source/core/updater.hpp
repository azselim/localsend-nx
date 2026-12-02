#pragma once

#include <atomic>
#include <cstdint>
#include <mutex>
#include <string>

#include "platform.hpp"

namespace ls {

// Looks up the latest GitHub release of the app and downloads its .nro, on a background thread.
class Updater {
public:
    enum class State { Idle, Checking, UpToDate, Available, Downloading, Downloaded, Failed };

    struct Status {
        State state = State::Idle;
        std::string latest;  // version of the latest release, without a leading "v"
        uint64_t done = 0, total = 0;
        std::string path;    // the downloaded .nro, once Downloaded
        std::string error;
    };

    // `repo` is "owner/name"; `asset` the release file to download; `rootsPath` a PEM bundle of trusted CAs.
    Updater(std::string repo, std::string asset, std::string currentVersion, std::string rootsPath, std::string downloadDir);
    ~Updater();
    Updater(const Updater&) = delete;
    Updater& operator=(const Updater&) = delete;

    // Both do nothing while a check or download is running.
    void check();
    void download();
    Status status() const;

private:
    void run(bool download);
    void runCheck();
    void runDownload();
    void set(State state, const std::string& error = "");

    std::string repo_, asset_, current_, roots_, dir_;
    std::string url_, digest_;
    uint64_t size_ = 0;
    mutable std::mutex mutex_;
    Status status_;
    std::atomic<bool> busy_{false};
    std::atomic<bool> stop_{false};
    plat::Thread thread_;
};

} // namespace ls
