#include "thumbs.hpp"

#include <algorithm>
#include <vector>

namespace ui {

static constexpr size_t kMaxQueue = 48;

ThumbnailCache::ThumbnailCache(int w, int h, size_t capacity) : w_(w), h_(h), capacity_(capacity) {
    thread_.start([this] { loop(); });
}

ThumbnailCache::~ThumbnailCache() {
    stop_ = true;
    thread_.join();
}

void ThumbnailCache::beginFrame() {
    {
        std::lock_guard<std::mutex> lock(mutex_);
        frame_++;
    }
    evict();
}

const Image* ThumbnailCache::get(const std::string& path) {
    std::lock_guard<std::mutex> lock(mutex_);
    auto it = cache_.find(path);
    if (it != cache_.end()) {
        it->second.usedFrame = frame_;
        return it->second.failed ? nullptr : &it->second.image;
    }
    if (queued_.count(path)) {
        // Move it to the front: it is visible now.
        auto q = std::find(queue_.begin(), queue_.end(), path);
        if (q != queue_.end() && q != queue_.begin()) {
            queue_.erase(q);
            queue_.push_front(path);
        }
        return nullptr;
    }
    queue_.push_front(path);
    queued_.insert(path);
    while (queue_.size() > kMaxQueue) {
        queued_.erase(queue_.back());
        queue_.pop_back();
    }
    return nullptr;
}

void ThumbnailCache::evict() {
    // Runs on the drawing thread, so no returned pointer is in use while entries are removed.
    std::lock_guard<std::mutex> lock(mutex_);
    if (cache_.size() <= capacity_) return;
    std::vector<std::pair<uint64_t, std::string>> byAge;
    for (const auto& kv : cache_) {
        if (kv.second.usedFrame + 2 < frame_) byAge.emplace_back(kv.second.usedFrame, kv.first);
    }
    std::sort(byAge.begin(), byAge.end());
    for (size_t i = 0; i < byAge.size() && cache_.size() > capacity_; i++) cache_.erase(byAge[i].second);
}

void ThumbnailCache::loop() {
    while (!stop_) {
        std::string path;
        {
            std::lock_guard<std::mutex> lock(mutex_);
            if (!queue_.empty()) {
                path = queue_.front();
                queue_.pop_front();
            }
        }
        if (path.empty()) {
            plat::sleepMs(15);
            continue;
        }
        Entry e;
        e.failed = !e.image.loadThumbnail(path, w_, h_);
        std::lock_guard<std::mutex> lock(mutex_);
        queued_.erase(path);
        e.usedFrame = frame_;
        cache_[path] = std::move(e);
    }
}

} // namespace ui
