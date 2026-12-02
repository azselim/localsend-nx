#include "updater.hpp"

#include <cstdio>

#include "http.hpp"
#include "json.hpp"
#include "nro.hpp"
#include "tls.hpp"
#include "util.hpp"

namespace ls {

Updater::Updater(std::string repo, std::string asset, std::string currentVersion, std::string rootsPath, std::string downloadDir)
    : repo_(std::move(repo)), asset_(std::move(asset)), current_(std::move(currentVersion)), roots_(std::move(rootsPath)),
      dir_(std::move(downloadDir)) {}

Updater::~Updater() {
    stop_ = true;
    thread_.join();
}

void Updater::check() {
    run(false);
}

void Updater::download() {
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (status_.state != State::Available) return;
    }
    run(true);
}

Updater::Status Updater::status() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return status_;
}

void Updater::run(bool download) {
    if (busy_.exchange(true)) return;
    thread_.join();
    set(download ? State::Downloading : State::Checking);
    if (!thread_.start([this, download] {
            if (download) runDownload();
            else runCheck();
            busy_ = false;
        }, 512 * 1024)) {
        set(State::Failed, "couldn't start a thread");
        busy_ = false;
    }
}

void Updater::set(State state, const std::string& error) {
    std::lock_guard<std::mutex> lock(mutex_);
    status_.state = state;
    status_.error = error;
}

void Updater::runCheck() {
    std::string error;
    if (!tls::loadTrustedRoots(roots_, &error)) return set(State::Failed, error);
    http::ClientRequest req;
    req.headers = {{"Accept", "application/vnd.github+json"}, {"X-GitHub-Api-Version", "2022-11-28"}};
    req.cancel = &stop_;
    http::ClientResponse res = http::get("https://api.github.com/repos/" + repo_ + "/releases/latest", req);
    if (!res.transportOk) return set(State::Failed, res.error);
    if (res.status == 404) return set(State::Failed, "no releases yet");
    if (res.status == 403 || res.status == 429) return set(State::Failed, "GitHub is limiting requests, try again later");
    json::Value v;
    if (res.status != 200 || !json::parse(res.body, v)) return set(State::Failed, util::format("GitHub answered %d", res.status));

    std::string latest = v["tag_name"].asString("");
    if (!latest.empty() && (latest[0] == 'v' || latest[0] == 'V')) latest.erase(0, 1);
    url_.clear();
    for (const auto& a : v["assets"].elements()) {
        if (a["name"].asString("") != asset_) continue;
        url_ = a["browser_download_url"].asString("");
        size_ = uint64_t(a["size"].asInt(0));
        std::string digest = a["digest"].asString("");
        digest_ = util::startsWith(digest, "sha256:") ? digest.substr(7) : "";
    }
    if (latest.empty() || url_.empty()) return set(State::Failed, "the latest release has no " + asset_);

    std::lock_guard<std::mutex> lock(mutex_);
    status_.latest = latest;
    status_.error.clear();
    status_.state = nro::compareVersions(latest, current_) == 1 ? State::Available : State::UpToDate;
}

void Updater::runDownload() {
    util::makeDirs(dir_);
    std::string part = util::joinPath(dir_, asset_ + ".part");
    std::string path = util::joinPath(dir_, asset_);
    FILE* f = fopen(part.c_str(), "wb");
    if (!f) return set(State::Failed, "couldn't write to " + dir_);
    {
        std::lock_guard<std::mutex> lock(mutex_);
        status_.done = 0;
        status_.total = size_;
    }
    tls::Sha256 hash;
    http::ClientRequest req;
    req.cancel = &stop_;
    req.ioTimeoutMs = 30000;
    req.sink = [&](const char* data, size_t len, uint64_t total) {
        if (fwrite(data, 1, len, f) != len) return false;
        hash.update(data, len);
        std::lock_guard<std::mutex> lock(mutex_);
        status_.done += len;
        if (total) status_.total = total;
        return true;
    };
    http::ClientResponse res = http::get(url_, req);
    bool written = fclose(f) == 0;
    std::string error;
    nro::Info info;
    if (!res.transportOk) error = res.error;
    else if (res.status != 200) error = util::format("download failed (%d)", res.status);
    else if (!written) error = "couldn't save the download";
    else if (size_ && status().done != size_) error = "the download is incomplete";
    else if (!digest_.empty() && !util::iequals(hash.finishHex(), digest_)) error = "the download is damaged (checksum mismatch)";
    else if (!nro::readInfo(part, info) || info.title != "LocalSend NX") error = "the download isn't LocalSend NX";
    else {
        remove(path.c_str());
        if (rename(part.c_str(), path.c_str()) != 0) error = "couldn't save the download";
    }
    if (!error.empty()) {
        remove(part.c_str());
        return set(State::Failed, error);
    }
    std::lock_guard<std::mutex> lock(mutex_);
    status_.path = path;
    status_.error.clear();
    status_.state = State::Downloaded;
}

} // namespace ls
