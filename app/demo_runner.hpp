#pragma once
// Background worker for the live demo: renders real frames of a synthetic scene
// at the chosen base FPS, runs frame generation and queues preview thumbnails.

#include <atomic>
#include <condition_variable>
#include <deque>
#include <mutex>
#include <string>
#include <thread>

#include "garlyfg/garlyfg.hpp"

namespace gfg::app {

struct DemoConfig {
    FGSettings settings;
    SceneType scene = SceneType::Objects;
    int width = 1280;
    int height = 720;
    double baseFps = 30.0;
};

struct PreviewFrame {
    ImageRGBA8 image;  // thumbnail sized for the preview box
    bool generated = false;
    int realIndex = 0;
    int subIndex = 0;
    int multiplier = 1;
};

struct DemoStats {
    bool running = false;
    std::string error;
    std::string backendName;
    std::string deviceName;
    int realFrames = 0;
    int sceneCuts = 0;
    double motionMs = 0;        // per real frame
    double genMsPerFrame = 0;   // per generated frame
    double gpuWorkMs = 0;       // motion + all generated frames
    double submitMs = 0;        // wall clock incl. readback/sync
    double readbackMs = 0;
    bool gpuTimes = false;
    bool sceneChange = false;
    float meanCost = 0;
    float inconsistent = 0;
};

class DemoRunner {
public:
    ~DemoRunner() { stop(); }

    void start(const DemoConfig& cfg, int previewW, int previewH);
    void stop();
    bool running() const { return running_.load(); }

    void setPreviewSize(int w, int h);
    bool popFrame(PreviewFrame& out);
    size_t queued() const;
    DemoStats stats() const;
    const DemoConfig& config() const { return cfg_; }

private:
    void loop();

    DemoConfig cfg_;
    std::thread thread_;
    std::atomic<bool> stop_{false};
    std::atomic<bool> running_{false};
    std::atomic<int> previewW_{64}, previewH_{36};
    mutable std::mutex mutex_;
    std::condition_variable cv_;
    std::deque<PreviewFrame> queue_;
    DemoStats stats_;
};

}  // namespace gfg::app
