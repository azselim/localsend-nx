#pragma once

#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <vector>

#include "platform.hpp"

namespace ls {

// Memory that every WriteBehind shares, so parallel transfers can't use more than the console can spare.
class BufferBudget {
public:
    explicit BufferBudget(uint64_t bytes) : limit_(bytes) {}
    // Sized from the memory free the first time it is used: a tenth of it, between 16 and 64 MB.
    static BufferBudget& shared();

    bool tryTake(uint64_t bytes);
    void give(uint64_t bytes);
    uint64_t limit() const { return limit_; }

private:
    std::mutex mutex_;
    uint64_t limit_;
    uint64_t used_ = 0;
};

// Writes data on a background thread, so the next data can be read while the previous is being written.
class WriteBehind {
public:
    // `sink` runs on the background thread, in order, and returns false when writing failed.
    using Sink = std::function<bool(const char* data, size_t size)>;

    // Queues at most `maxQueued` bytes in chunks of `chunkSize`, less when the shared budget is short.
    WriteBehind(Sink sink, size_t chunkSize, size_t maxQueued, BufferBudget& budget = BufferBudget::shared());
    ~WriteBehind();
    WriteBehind(const WriteBehind&) = delete;
    WriteBehind& operator=(const WriteBehind&) = delete;

    size_t chunkSize() const { return chunkSize_; }
    // A chunk to fill, waiting while all of them are queued. nullptr once writing failed.
    char* buffer();
    // Queues the first `size` bytes of the chunk returned by buffer().
    void commit(size_t size);
    // Waits until everything queued is written. False if any write failed.
    bool finish();
    // Drops whatever is still queued and stops the background thread.
    void abort();

private:
    struct Item {
        char* data;
        size_t size;
    };
    void writeLoop();

    Sink sink_;
    size_t chunkSize_;
    size_t maxChunks_;
    BufferBudget& budget_;
    std::vector<std::unique_ptr<char[]>> chunks_;
    uint64_t budgeted_ = 0;
    std::vector<char*> free_;
    std::deque<Item> queue_;
    char* filling_ = nullptr;
    std::mutex mutex_;
    std::condition_variable cv_;
    bool closing_ = false, aborted_ = false, failed_ = false, writing_ = false;
    plat::Thread thread_;
};

} // namespace ls
