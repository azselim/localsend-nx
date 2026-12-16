#include "core.hpp"

#include <algorithm>
#include <cstdarg>
#include <cstdio>

#include "json.hpp"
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
    pairKey_ = util::randomHex(16);
    dataDir_ = plat::dataDir();
    util::makeDirs(dataDir_);

    Settings s;
    s.saveDir = plat::defaultSaveDir();
    firstRun_ = !util::fileExists(settingsPath());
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
    loadHistory();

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
    {
        // An upload may be waiting on a streamed install's question.
        std::lock_guard<std::mutex> lock(mutex_);
        if (installer_) installer_->cancel();
    }
    stopServer();
    discoveryThread_.join();
    registerThread_.join();
    scanThread_.join();
    sendThread_.join();
    {
        std::lock_guard<std::mutex> lock(mutex_);
        flushHistory();
    }
    started_ = false;
}

Settings Core::settings() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return settings_;
}

void Core::applySettings(const Settings& s) {
    bool restartServer, rebind, announce;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        restartServer = s.port != settings_.port || s.encryption != settings_.encryption;
        rebind = restartServer || s.multicastGroup != settings_.multicastGroup;
        // Let other devices see the change.
        announce = s.alias != settings_.alias || (s.discoverable && !settings_.discoverable);
        settings_ = s;
        settings_.save(settingsPath());
        updateLogFile();
    }
    if (restartServer && started_) {
        stopServer();
        std::string error;
        if (!startServer(&error)) log("Server failed: %s", error.c_str());
    }
    if (rebind && started_) {
        std::lock_guard<std::mutex> lock(mutex_);
        rebindDiscovery_ = true;
    } else if (announce) {
        scheduleAnnouncements();
    }
}

DeviceInfo Core::self() const {
    DeviceInfo info;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        info.alias = settings_.alias;
        info.port = settings_.port;
        info.https = settings_.encryption;
        info.download = share_.active;
    }
    info.version = kProtocolVersion;
    info.deviceModel = plat::deviceModel();
#ifdef __SWITCH__
    info.deviceType = DeviceType::Mobile;
#else
    info.deviceType = DeviceType::Desktop;
#endif
    info.fingerprint = tls::fingerprint();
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

static constexpr size_t kMaxHistory = 500;

void Core::loadHistory() {
    std::string text;
    json::Value v;
    if (!util::readFile(util::joinPath(dataDir_, "history.json"), text) || !json::parse(text, v)) return;
    std::lock_guard<std::mutex> lock(mutex_);
    history_.clear();
    for (const auto& item : v.elements()) {
        HistoryEntry e;
        e.fileName = item["fileName"].asString("");
        e.path = item["path"].asString("");
        e.text = item["text"].asString("");
        e.sender = item["sender"].asString("");
        e.size = uint64_t(std::max<int64_t>(0, item["size"].asInt(0)));
        e.time = item["time"].asInt(0);
        e.message = item["message"].asBool(false);
        history_.push_back(e);
        if (history_.size() >= kMaxHistory) break;
    }
}

void Core::saveHistory() {
    json::Value v = json::Value::array();
    for (const auto& e : history_) {
        json::Value item = json::Value::object();
        item.set("fileName", e.fileName);
        if (!e.path.empty()) item.set("path", e.path);
        if (!e.text.empty()) item.set("text", e.text);
        item.set("sender", e.sender);
        item.set("size", (unsigned long long)e.size);
        item.set("time", (long long)e.time);
        if (e.message) item.set("message", true);
        v.push(item);
    }
    util::writeFileAtomic(util::joinPath(dataDir_, "history.json"), v.dump());
}

void Core::addHistory(const HistoryEntry& e) {
    history_.insert(history_.begin(), e);
    if (history_.size() > kMaxHistory) history_.resize(kMaxHistory);
    historyDirty_ = true;
}

void Core::flushHistory() {
    if (!historyDirty_) return;
    historyDirty_ = false;
    saveHistory();
}

std::vector<HistoryEntry> Core::history() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return history_;
}

void Core::removeHistory(size_t index) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (index >= history_.size()) return;
    history_.erase(history_.begin() + long(index));
    saveHistory();
}

void Core::moveHistoryPath(const std::string& from, const std::string& to) {
    std::lock_guard<std::mutex> lock(mutex_);
    bool changed = false;
    for (auto& e : history_) {
        if (e.path == from) e.path = to, changed = true;
    }
    if (changed) saveHistory();
}

void Core::clearHistory() {
    std::lock_guard<std::mutex> lock(mutex_);
    history_.clear();
    saveHistory();
}

std::vector<std::string> Core::logLines() const {
    std::lock_guard<std::mutex> lock(logMutex_);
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
    std::lock_guard<std::mutex> lock(logMutex_);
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
    std::lock_guard<std::mutex> lock(logMutex_);
    if (settings_.debugLog && !logFile_) {
        util::makeDirs(plat::dataDir());
        // The previous run's log is kept, since that is the one that shows a crash or freeze.
        std::string path = util::joinPath(plat::dataDir(), "log.txt");
        std::string old = util::joinPath(plat::dataDir(), "log.old.txt");
        remove(old.c_str());
        rename(path.c_str(), old.c_str());
        logFile_ = fopen(path.c_str(), "w");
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
