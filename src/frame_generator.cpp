#include "garlyfg/frame_generator.hpp"

#include <algorithm>

#include "garlyfg/timer.hpp"

namespace gfg {

bool FrameGenerator::initialize(int width, int height, const FGSettings& s, std::string* error) {
    settings_ = s;
    settings_.multiplier = std::clamp(s.multiplier, kMinMultiplier, kMaxMultiplier);
    interp_ = createAndInitialize(settings_, width, height, error);
    reset();
    return interp_ != nullptr;
}

void FrameGenerator::reset() {
    havePrev_ = false;
    prevTimestamp_ = 0.0;
    realIndex_ = 0;
    if (interp_) interp_->reset();
}

void FrameGenerator::setMultiplier(int m) { settings_.multiplier = std::clamp(m, kMinMultiplier, kMaxMultiplier); }

void FrameGenerator::submit(const ImageRGBA8& frame, double timestamp, std::vector<OutputFrame>& out) {
    Timer total;
    const int m = settings_.multiplier;
    lastGenerateMs_ = 0.0;
    if (!havePrev_) {
        interp_->reset();
        interp_->pushFrame(frame);
        havePrev_ = true;
    } else if (interp_->pushFrame(frame)) {
        for (int k = 1; k < m; ++k) {
            OutputFrame o;
            const float t = static_cast<float>(k) / static_cast<float>(m);
            interp_->interpolate(t, &o.image);
            lastGenerateMs_ += interp_->stats().interpMs;
            o.generated = true;
            o.realIndex = realIndex_ - 1;
            o.subIndex = k;
            o.multiplier = m;
            o.sourceTime = prevTimestamp_ + t * (timestamp - prevTimestamp_);
            out.push_back(std::move(o));
        }
    }
    OutputFrame real;
    real.image = frame;
    real.generated = false;
    real.realIndex = realIndex_;
    real.subIndex = 0;
    real.multiplier = m;
    real.sourceTime = timestamp;
    out.push_back(std::move(real));

    prevTimestamp_ = timestamp;
    ++realIndex_;
    lastSubmitMs_ = total.ms();
}

}  // namespace gfg
