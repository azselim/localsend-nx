#pragma once

#include <atomic>
#include <cstdint>
#include <deque>
#include <mutex>
#include <string>
#include <unordered_map>
#include <unordered_set>

#include "gfx.hpp"
#include "platform.hpp"

namespace ui {

// Decodes image thumbnails of a fixed size on a background thread.
// The most recently requested images are decoded first, so the visible ones win while scrolling.
class ThumbnailCache {
public:
    ThumbnailCache(int w, int h, size_t capacity);
    ~ThumbnailCache();
    ThumbnailCache(const ThumbnailCache&) = delete;
    ThumbnailCache& operator=(const ThumbnailCache&) = delete;

    int width() const { return w_; }
    int height() const { return h_; }

    // Call once per frame before get(); images not used for a while may be evicted.
    void beginFrame();
    // Returns the thumbnail when it is ready and queues it otherwise. Returns null for images that failed to load.
    const Image* get(const std::string& path);

private:
    struct Entry {
        Image image;
        bool failed = false;
        uint64_t usedFrame = 0;
    };

    void loop();
    void evict();

    int w_, h_;
    size_t capacity_;
    uint64_t frame_ = 0;
    std::mutex mutex_;
    std::deque<std::string> queue_;
    std::unordered_set<std::string> queued_;
    std::unordered_map<std::string, Entry> cache_;
    std::atomic<bool> stop_{false};
    plat::Thread thread_;
};

} // namespace ui
