#pragma once
// Minimal fork-join thread pool used by the CPU backend, scene renderer and tools.

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <functional>
#include <mutex>
#include <thread>
#include <vector>

namespace gfg {

class ThreadPool {
public:
    // threads == 0 -> std::thread::hardware_concurrency()
    explicit ThreadPool(unsigned threads = 0);
    ~ThreadPool();
    ThreadPool(const ThreadPool&) = delete;
    ThreadPool& operator=(const ThreadPool&) = delete;

    // Total threads taking part in parallelFor (workers + caller).
    unsigned threadCount() const { return static_cast<unsigned>(workers_.size()) + 1u; }

    // Calls fn(begin, end) for chunks of [0, count). Blocks until all chunks are done.
    // Not re-entrant: do not call parallelFor from inside fn.
    void parallelFor(int count, const std::function<void(int, int)>& fn, int grain = 1);

private:
    void workerLoop();
    void runChunks();

    std::vector<std::thread> workers_;
    std::mutex mutex_;
    std::condition_variable wakeCv_;
    std::condition_variable doneCv_;
    const std::function<void(int, int)>* fn_ = nullptr;
    int count_ = 0;
    int grain_ = 1;
    std::atomic<int> next_{0};
    int active_ = 0;
    uint64_t generation_ = 0;
    bool stop_ = false;
};

}  // namespace gfg
