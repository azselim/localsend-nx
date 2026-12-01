#include "core.hpp"

#include <algorithm>
#include <cstdarg>
#include <cstdio>

#include "tls.hpp"
#include "util.hpp"

namespace ls {

TransferTotals totals(const std::vector<TransferFile>& files) {
    TransferTotals t;
    for (const auto& f : files) {
        if (f.state == FileState::Skipped) continue;
        t.files++;
        t.totalBytes += f.dto.size;
        t.doneBytes += f.state == FileState::Done ? f.dto.size : f.transferred;
        if (f.state == FileState::Done) t.finishedFiles++;
        if (f.state == FileState::Failed) t.failedFiles++;
    }
    return t;
}

Core::Core() = default;

Core::~Core() {
    stop();
    if (logFile_) fclose(logFile_);
}

std::string Core::settingsPath() const {
    return util::joinPath(dataDir_, "settings.json");
}

bool Core::start(std::string* error) {
    if (started_) return true;
    dataDir_ = plat::dataDir();
    util::makeDirs(dataDir_);

    Settings s;
    s.saveDir = plat::defaultSaveDir();
    if (!s.load(settingsPath()) || s.alias.empty()) {
        if (s.alias.empty()) s.alias = randomAlias();
        s.save(settingsPath());
    }
    if (s.saveDir.empty()) s.saveDir = plat::defaultSaveDir();
    {
        std::lock_guard<std::mutex> lock(mutex_);
        settings_ = s;
        updateLogFile();
    }

    std::string tlsError;
    if (!tls::initIdentity(dataDir_, &tlsError)) {
        if (error) *error = tlsError;
        log("Certificate error: %s", tlsError.c_str());
        return false;
    }
    log("Fingerprint %s", tls::fingerprint().c_str());

    stop_ = false;
    started_ = true;

    std::string serverError;
    if (!startServer(&serverError)) log("Server failed: %s", serverError.c_str());

    discoveryThread_.start([this] { discoveryLoop(); });
    registerThread_.start([this] { registerLoop(); });
    probeFavorites();
    return true;
}

void Core::stop() {
    if (!started_) return;
    stop_ = true;
    sendCancel_ = true;
    stopServer();
    discoveryThread_.join();
    registerThread_.join();
    scanThread_.join();
    sendThread_.join();
    started_ = false;
}

Settings Core::settings() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return settings_;
}

void Core::applySettings(const Settings& s) {
    bool portChanged, aliasChanged;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        portChanged = s.port != settings_.port;
        aliasChanged = s.alias != settings_.alias;
        settings_ = s;
        settings_.save(settingsPath());
        updateLogFile();
    }
    if (portChanged && started_) {
        stopServer();
        std::string error;
        if (!startServer(&error)) log("Server failed: %s", error.c_str());
        std::lock_guard<std::mutex> lock(mutex_);
        rebindDiscovery_ = true;
    } else if (aliasChanged) {
        // Let other devices see the new alias.
        scheduleAnnouncements();
    }
}

DeviceInfo Core::self() const {
    DeviceInfo info;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        info.alias = settings_.alias;
        info.port = settings_.port;
    }
    info.version = kProtocolVersion;
    info.deviceModel = plat::deviceModel();
#ifdef __SWITCH__
    info.deviceType = DeviceType::Mobile;
#else
    info.deviceType = DeviceType::Desktop;
#endif
    info.fingerprint = tls::fingerprint();
    info.https = false;
    info.download = false;
    return info;
}

NetworkStatus Core::networkStatus() const {
    std::lock_guard<std::mutex> lock(mutex_);
    NetworkStatus st;
    st.ip = localIp_;
    st.serverRunning = serverRunning_;
    st.serverError = serverError_;
    st.multicastOk = multicastOk_;
    st.multicastError = multicastError_;
    return st;
}

std::vector<Device> Core::devices() const {
    std::lock_guard<std::mutex> lock(mutex_);
    std::vector<Device> out;
    std::vector<bool> used(devices_.size(), false);
    for (const auto& fav : settings_.favorites) {
        Device d;
        bool found = false;
        for (size_t i = 0; i < devices_.size(); i++) {
            if (!used[i] && util::iequals(devices_[i].info.fingerprint, fav.fingerprint)) {
                d = devices_[i];
                used[i] = found = true;
                break;
            }
        }
        if (!found) {
            d.info.alias = fav.alias;
            d.info.fingerprint = fav.fingerprint;
            d.info.port = fav.port;
            d.info.https = fav.https;
            d.info.deviceModel = fav.deviceModel;
            d.info.deviceType = parseDeviceType(fav.deviceType);
            d.ip = fav.ip;
            d.online = false;
        }
        d.favorite = true;
        out.push_back(d);
    }
    for (size_t i = 0; i < devices_.size(); i++) {
        if (!used[i]) out.push_back(devices_[i]);
    }
    return out;
}

void Core::setFavorite(const Device& device, bool favorite) {
    if (device.info.fingerprint.empty()) return;
    Settings s = settings();
    auto& favs = s.favorites;
    favs.erase(std::remove_if(favs.begin(), favs.end(),
                              [&](const FavoriteDevice& f) { return util::iequals(f.fingerprint, device.info.fingerprint); }),
               favs.end());
    if (favorite) {
        FavoriteDevice f;
        f.fingerprint = device.info.fingerprint;
        f.alias = device.info.alias;
        f.ip = device.ip;
        f.port = device.info.port;
        f.https = device.info.https;
        f.deviceModel = device.info.deviceModel;
        f.deviceType = deviceTypeName(device.info.deviceType);
        favs.push_back(f);
    }
    applySettings(s);
}

void Core::probeFavorites() {
    for (const auto& fav : settings().favorites) {
        if (fav.ip.empty()) continue;
        RegisterJob job;
        job.ip = fav.ip;
        job.port = fav.port;
        job.https = fav.https;
        if (fav.https) job.fingerprint = fav.fingerprint;
        queueRegister(job);
    }
}

void Core::addDevice(const DeviceInfo& info, const std::string& ip) {
    if (info.fingerprint == tls::fingerprint()) return;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        // Keep a favorite's last known details current so it stays reachable when discovery misses it.
        for (auto& fav : settings_.favorites) {
            if (!util::iequals(fav.fingerprint, info.fingerprint)) continue;
            if (fav.ip != ip || fav.port != info.port || fav.https != info.https || fav.alias != info.alias ||
                fav.deviceModel != info.deviceModel) {
                fav.ip = ip;
                fav.port = info.port;
                fav.https = info.https;
                fav.alias = info.alias;
                fav.deviceModel = info.deviceModel;
                fav.deviceType = deviceTypeName(info.deviceType);
                settings_.save(settingsPath());
            }
        }
        for (auto& d : devices_) {
            bool same = !info.fingerprint.empty() ? util::iequals(d.info.fingerprint, info.fingerprint) : (d.ip == ip && d.info.port == info.port);
            if (same) {
                d.info = info;
                d.ip = ip;
                d.lastSeenMs = plat::nowMs();
                return;
            }
        }
        Device d;
        d.info = info;
        d.ip = ip;
        d.lastSeenMs = plat::nowMs();
        devices_.push_back(d);
    }
    log("Found %s (%s, %s)", info.alias.c_str(), ip.c_str(), info.https ? "https" : "http");
}

void Core::refreshDevices(bool clear) {
    if (clear) {
        std::lock_guard<std::mutex> lock(mutex_);
        devices_.clear();
    }
    scheduleAnnouncements();
    probeFavorites();
}

std::vector<std::string> Core::logLines() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return std::vector<std::string>(log_.begin(), log_.end());
}

void Core::log(const char* fmt, ...) {
    char buf[512];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
#ifndef __SWITCH__
    fprintf(stderr, "[core] %s\n", buf);
#endif
    std::string line = util::format("[%llu] %s", (unsigned long long)plat::nowMs(), buf);
    std::lock_guard<std::mutex> lock(mutex_);
    if (logFile_) {
        // Flushed per line so the file shows how far the app got if it crashes.
        fprintf(logFile_, "%s\n", line.c_str());
        fflush(logFile_);
    }
    log_.push_back(line);
    while (log_.size() > 200) log_.pop_front();
}

void Core::updateLogFile() {
    // Caller holds mutex_.
    if (settings_.debugLog && !logFile_) {
        util::makeDirs(plat::dataDir());
        logFile_ = fopen(util::joinPath(plat::dataDir(), "log.txt").c_str(), "w");
        if (!logFile_) return;
        // Includes what happened before the setting was loaded, such as startup.
        for (const auto& line : log_) fprintf(logFile_, "%s\n", line.c_str());
        fflush(logFile_);
    } else if (!settings_.debugLog && logFile_) {
        fclose(logFile_);
        logFile_ = nullptr;
    }
}

} // namespace ls
