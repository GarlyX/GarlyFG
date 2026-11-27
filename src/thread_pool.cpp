#include "garlyfg/thread_pool.hpp"

#include <algorithm>

namespace gfg {

ThreadPool::ThreadPool(unsigned threads) {
    if (threads == 0) threads = std::max(1u, std::thread::hardware_concurrency());
    for (unsigned i = 1; i < threads; ++i) workers_.emplace_back([this] { workerLoop(); });
}

ThreadPool::~ThreadPool() {
    {
        std::lock_guard<std::mutex> lk(mutex_);
        stop_ = true;
    }
    wakeCv_.notify_all();
    for (auto& t : workers_) t.join();
}

void ThreadPool::runChunks() {
    for (;;) {
        const int b = next_.fetch_add(grain_, std::memory_order_relaxed);
        if (b >= count_) break;
        (*fn_)(b, std::min(b + grain_, count_));
    }
}

void ThreadPool::parallelFor(int count, const std::function<void(int, int)>& fn, int grain) {
    if (count <= 0) return;
    grain = std::max(1, grain);
    if (workers_.empty() || count <= grain) {
        fn(0, count);
        return;
    }
    {
        std::lock_guard<std::mutex> lk(mutex_);
        fn_ = &fn;
        count_ = count;
        grain_ = grain;
        next_.store(0, std::memory_order_relaxed);
        active_ = static_cast<int>(workers_.size());
        ++generation_;
    }
    wakeCv_.notify_all();
    runChunks();
    std::unique_lock<std::mutex> lk(mutex_);
    doneCv_.wait(lk, [this] { return active_ == 0; });
    fn_ = nullptr;
}

void ThreadPool::workerLoop() {
    uint64_t seen = 0;
    for (;;) {
        {
            std::unique_lock<std::mutex> lk(mutex_);
            wakeCv_.wait(lk, [&] { return stop_ || generation_ != seen; });
            if (stop_) return;
            seen = generation_;
        }
        runChunks();
        {
            std::lock_guard<std::mutex> lk(mutex_);
            if (--active_ == 0) doneCv_.notify_one();
        }
    }
}

}  // namespace gfg
