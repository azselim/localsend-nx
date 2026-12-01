#include "core.hpp"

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
    bool portChanged;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        portChanged = s.port != settings_.port;
        settings_ = s;
        settings_.save(settingsPath());
    }
    if (portChanged && started_) {
        stopServer();
        std::string error;
        if (!startServer(&error)) log("Server failed: %s", error.c_str());
        std::lock_guard<std::mutex> lock(mutex_);
        rebindDiscovery_ = true;
    } else {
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
    return devices_;
}

void Core::addDevice(const DeviceInfo& info, const std::string& ip) {
    if (info.fingerprint == tls::fingerprint()) return;
    std::lock_guard<std::mutex> lock(mutex_);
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
    log_.push_back(util::format("Found %s (%s, %s)", info.alias.c_str(), ip.c_str(), info.https ? "https" : "http"));
    while (log_.size() > 200) log_.pop_front();
}

void Core::refreshDevices(bool clear) {
    if (clear) {
        std::lock_guard<std::mutex> lock(mutex_);
        devices_.clear();
    }
    scheduleAnnouncements();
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
    std::lock_guard<std::mutex> lock(mutex_);
#ifdef __SWITCH__
    // Flushed per line so the file shows how far the app got if it crashes.
    static FILE* file = nullptr;
    if (!file) {
        util::makeDirs(plat::dataDir());
        file = fopen(util::joinPath(plat::dataDir(), "log.txt").c_str(), "w");
    }
    if (file) {
        fprintf(file, "[%llu] %s\n", (unsigned long long)plat::nowMs(), buf);
        fflush(file);
    }
#else
    fprintf(stderr, "[core] %s\n", buf);
#endif
    log_.push_back(buf);
    while (log_.size() > 200) log_.pop_front();
}

} // namespace ls
