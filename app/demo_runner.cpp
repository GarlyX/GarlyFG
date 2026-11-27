#include "demo_runner.hpp"

#include <chrono>

namespace gfg::app {

void DemoRunner::start(const DemoConfig& cfg, int previewW, int previewH) {
    stop();
    cfg_ = cfg;
    previewW_ = std::max(8, previewW);
    previewH_ = std::max(8, previewH);
    {
        std::lock_guard<std::mutex> lk(mutex_);
        queue_.clear();
        stats_ = DemoStats{};
        stats_.running = true;
    }
    stop_ = false;
    running_ = true;
    thread_ = std::thread([this] { loop(); });
}

void DemoRunner::stop() {
    stop_ = true;
    cv_.notify_all();
    if (thread_.joinable()) thread_.join();
    running_ = false;
}

void DemoRunner::setPreviewSize(int w, int h) {
    previewW_ = std::max(8, w);
    previewH_ = std::max(8, h);
}

bool DemoRunner::popFrame(PreviewFrame& out) {
    std::lock_guard<std::mutex> lk(mutex_);
    if (queue_.empty()) return false;
    out = std::move(queue_.front());
    queue_.pop_front();
    cv_.notify_all();
    return true;
}

size_t DemoRunner::queued() const {
    std::lock_guard<std::mutex> lk(mutex_);
    return queue_.size();
}

DemoStats DemoRunner::stats() const {
    std::lock_guard<std::mutex> lk(mutex_);
    return stats_;
}

void DemoRunner::loop() {
    FrameGenerator gen;
    std::string err;
    if (!gen.initialize(cfg_.width, cfg_.height, cfg_.settings, &err)) {
        std::lock_guard<std::mutex> lk(mutex_);
        stats_.error = err.empty() ? "başlatılamadı" : err;
        stats_.running = false;
        running_ = false;
        return;
    }
    {
        std::lock_guard<std::mutex> lk(mutex_);
        stats_.backendName = gen.interpolator()->name();
        stats_.deviceName = gen.interpolator()->deviceName();
    }
    ThreadPool scenePool;
    SyntheticScene scene(cfg_.scene, cfg_.width, cfg_.height, 11);
    ImageRGBA8 frame;
    std::vector<OutputFrame> outs;
    const int m = gen.multiplier();
    const size_t maxQueue = static_cast<size_t>(3 * m);

    for (int n = 0; !stop_; ++n) {
        {
            std::unique_lock<std::mutex> lk(mutex_);
            cv_.wait_for(lk, std::chrono::milliseconds(50), [&] { return stop_ || queue_.size() < maxQueue; });
            if (stop_) break;
            if (queue_.size() >= maxQueue) { --n; continue; }
        }
        scene.render(n, frame, &scenePool);
        outs.clear();
        gen.submit(frame, n / cfg_.baseFps, outs);

        const int pw = previewW_, ph = previewH_;
        std::vector<PreviewFrame> previews;
        previews.reserve(outs.size());
        for (const OutputFrame& o : outs) {
            PreviewFrame p;
            p.image = resizeBox(o.image, pw, ph);
            p.generated = o.generated;
            p.realIndex = o.realIndex;
            p.subIndex = o.subIndex;
            p.multiplier = o.multiplier;
            previews.push_back(std::move(p));
        }

        const InterpStats& st = gen.lastStats();
        std::lock_guard<std::mutex> lk(mutex_);
        for (auto& p : previews) queue_.push_back(std::move(p));
        stats_.realFrames = n + 1;
        if (n > 0) {
            stats_.motionMs = st.motionMs;
            stats_.genMsPerFrame = m > 1 ? gen.lastGenerateMs() / (m - 1) : 0.0;
            stats_.gpuWorkMs = st.motionMs + gen.lastGenerateMs();
            stats_.submitMs = gen.lastSubmitMs();
            stats_.readbackMs = st.readbackMs;
            stats_.gpuTimes = st.gpuTimes;
            stats_.sceneChange = st.sceneChange;
            stats_.meanCost = st.meanCost;
            stats_.inconsistent = st.inconsistentFraction;
            if (st.sceneChange) ++stats_.sceneCuts;
        }
    }
    std::lock_guard<std::mutex> lk(mutex_);
    stats_.running = false;
    running_ = false;
}

}  // namespace gfg::app
