#include "title_lookup.hpp"

#include "http.hpp"
#include "json.hpp"
#include "tls.hpp"
#include "util.hpp"

namespace ls {
namespace {

constexpr const char* kApi = "https://api.nlib.cc/nx/";
constexpr size_t kMaxIcon = 256 * 1024;

std::string idText(uint64_t id) { return util::format("%016llX", (unsigned long long)id); }

} // namespace

TitleLookup::TitleLookup(std::string rootsPath, std::string cacheDir) : roots_(std::move(rootsPath)), dir_(std::move(cacheDir)) {}

TitleLookup::~TitleLookup() {
    stop_ = true;
    thread_.join();
}

TitleLookup::Title TitleLookup::get(uint64_t applicationId) {
    std::lock_guard<std::mutex> lock(mutex_);
    auto it = titles_.find(applicationId);
    if (it != titles_.end()) return it->second;
    Title& t = titles_[applicationId];
    if (loadCached(applicationId, t)) return t;
    queue_.push_back(applicationId);
    if (!running_) {
        // The previous run has drained its queue and is finishing; it isn't joined while holding the lock it may need.
        running_ = true;
        mutex_.unlock();
        thread_.join();
        bool started = thread_.start([this] { run(); }, 64 * 1024);
        mutex_.lock();
        if (!started) {
            running_ = false;
            queue_.clear();
            t.state = Title::State::Missing;
        }
    }
    return titles_[applicationId];
}

void TitleLookup::run() {
    while (!stop_) {
        uint64_t id;
        {
            std::lock_guard<std::mutex> lock(mutex_);
            if (queue_.empty()) {
                running_ = false;
                return;
            }
            id = queue_.front();
            queue_.pop_front();
        }
        Title t = fetch(id);
        if (t.state == Title::State::Found) saveCached(id, t);
        std::lock_guard<std::mutex> lock(mutex_);
        titles_[id] = t;
    }
    std::lock_guard<std::mutex> lock(mutex_);
    running_ = false;
}

TitleLookup::Title TitleLookup::fetch(uint64_t applicationId) {
    Title t;
    t.state = Title::State::Missing;
    std::string error;
    if (!tls::loadTrustedRoots(roots_, &error)) return t;
    http::ClientRequest req;
    req.connectTimeoutMs = 4000;
    req.ioTimeoutMs = 6000;
    req.responseTimeoutMs = 6000;
    req.cancel = &stop_;
    http::ClientResponse res = http::get(std::string(kApi) + idText(applicationId) + "?fields=name", req);
    json::Value v;
    if (!res.transportOk || res.status != 200 || !json::parse(res.body, v)) return t;
    t.name = v["name"].asString("");
    if (t.name.empty()) return t;
    t.state = Title::State::Found;
    http::ClientResponse icon = http::get(std::string(kApi) + idText(applicationId) + "/icon/128/128", req);
    // Only a JPEG of reasonable size is kept.
    if (icon.transportOk && icon.status == 200 && icon.body.size() <= kMaxIcon && icon.body.size() > 2 &&
        uint8_t(icon.body[0]) == 0xFF && uint8_t(icon.body[1]) == 0xD8) {
        t.icon = icon.body;
    }
    return t;
}

bool TitleLookup::loadCached(uint64_t applicationId, Title& out) const {
    std::string text;
    json::Value v;
    std::string base = util::joinPath(dir_, idText(applicationId));
    if (!util::readFile(base + ".json", text) || !json::parse(text, v) || v["name"].asString("").empty()) return false;
    out.state = Title::State::Found;
    out.name = v["name"].asString("");
    util::readFile(base + ".jpg", out.icon);
    return true;
}

void TitleLookup::saveCached(uint64_t applicationId, const Title& t) const {
    util::makeDirs(dir_);
    std::string base = util::joinPath(dir_, idText(applicationId));
    json::Value v = json::Value::object();
    v.set("name", t.name);
    if (!t.icon.empty()) util::writeFileAtomic(base + ".jpg", t.icon);
    util::writeFileAtomic(base + ".json", v.dump());
}

} // namespace ls
