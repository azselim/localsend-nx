#include "write_behind.hpp"

#include <algorithm>

namespace ls {

BufferBudget& BufferBudget::shared() {
    static BufferBudget budget(std::clamp<uint64_t>(plat::freeMemory() / 10, 16ull << 20, 64ull << 20));
    return budget;
}

bool BufferBudget::tryTake(uint64_t bytes) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (used_ + bytes > limit_) return false;
    used_ += bytes;
    return true;
}

void BufferBudget::give(uint64_t bytes) {
    std::lock_guard<std::mutex> lock(mutex_);
    used_ -= std::min(used_, bytes);
}

WriteBehind::WriteBehind(Sink sink, size_t chunkSize, size_t maxQueued, BufferBudget& budget)
    : sink_(std::move(sink)), chunkSize_(chunkSize), maxChunks_(std::max<size_t>(2, maxQueued / chunkSize)), budget_(budget) {
    // Without a thread, commit() writes the data itself.
    thread_.start([this] { writeLoop(); }, 64 * 1024);
}

WriteBehind::~WriteBehind() {
    abort();
    budget_.give(budgeted_);
}

char* WriteBehind::buffer() {
    std::unique_lock<std::mutex> lock(mutex_);
    while (true) {
        if (failed_ || aborted_) return nullptr;
        if (!free_.empty()) {
            filling_ = free_.back();
            free_.pop_back();
            return filling_;
        }
        // Two chunks are always allowed, so a transfer keeps moving when others hold the whole budget.
        if (chunks_.size() < maxChunks_) {
            bool budgeted = budget_.tryTake(chunkSize_);
            if (budgeted || chunks_.size() < 2) {
                if (budgeted) budgeted_ += chunkSize_;
                chunks_.emplace_back(new char[chunkSize_]);
                filling_ = chunks_.back().get();
                return filling_;
            }
        }
        cv_.wait(lock);
    }
}

void WriteBehind::commit(size_t size) {
    std::unique_lock<std::mutex> lock(mutex_);
    char* data = filling_;
    filling_ = nullptr;
    if (!data) return;
    if (!thread_.started()) {
        if (!failed_ && size > 0 && !sink_(data, size)) failed_ = true;
        free_.push_back(data);
        return;
    }
    queue_.push_back({data, size});
    cv_.notify_all();
}

bool WriteBehind::finish() {
    {
        std::unique_lock<std::mutex> lock(mutex_);
        closing_ = true;
        cv_.notify_all();
        cv_.wait(lock, [this] { return (queue_.empty() && !writing_) || aborted_; });
    }
    thread_.join();
    std::lock_guard<std::mutex> lock(mutex_);
    return !failed_ && !aborted_;
}

void WriteBehind::abort() {
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (!closing_ || !queue_.empty()) aborted_ = true;
        closing_ = true;
        for (auto& item : queue_) free_.push_back(item.data);
        queue_.clear();
        cv_.notify_all();
    }
    thread_.join();
}

void WriteBehind::writeLoop() {
    std::unique_lock<std::mutex> lock(mutex_);
    while (true) {
        cv_.wait(lock, [this] { return !queue_.empty() || closing_ || aborted_; });
        if (aborted_ || queue_.empty()) break;
        Item item = queue_.front();
        queue_.pop_front();
        writing_ = true;
        bool skip = failed_;
        lock.unlock();
        bool ok = skip || item.size == 0 || sink_(item.data, item.size);
        lock.lock();
        writing_ = false;
        if (!ok) failed_ = true;
        free_.push_back(item.data);
        cv_.notify_all();
    }
    cv_.notify_all();
}

} // namespace ls
