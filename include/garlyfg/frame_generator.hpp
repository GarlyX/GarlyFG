#pragma once
// High level pipeline: feed real frames, receive the presentation sequence
// (generated frames + real frames) for 2x / 3x / 4x multi frame generation.

#include <memory>
#include <string>
#include <vector>

#include "garlyfg/interpolator.hpp"

namespace gfg {

struct OutputFrame {
    ImageRGBA8 image;
    bool generated = false;
    int realIndex = 0;     // index of the real frame this frame follows
    int subIndex = 0;      // 0 = real frame, 1..multiplier-1 = generated
    int multiplier = 1;
    double sourceTime = 0; // content time in seconds the frame represents
};

class FrameGenerator {
public:
    bool initialize(int width, int height, const FGSettings& s, std::string* error);
    void reset();

    // Submit a real frame with its content timestamp (seconds).
    // Appends to `out`: the generated frames between the previous real frame and this one
    // (t = k / multiplier), followed by this real frame. The very first frame is passed through.
    // Interpolation needs the next frame, so output trails input by one real frame.
    void submit(const ImageRGBA8& frame, double timestamp, std::vector<OutputFrame>& out);

    void setMultiplier(int m);
    int multiplier() const { return settings_.multiplier; }

    IFrameInterpolator* interpolator() { return interp_.get(); }
    const InterpStats& lastStats() const { return interp_->stats(); }
    double lastSubmitMs() const { return lastSubmitMs_; }
    double lastGenerateMs() const { return lastGenerateMs_; }  // sum of interpolate() of last submit

private:
    std::unique_ptr<IFrameInterpolator> interp_;
    FGSettings settings_{};
    bool havePrev_ = false;
    double prevTimestamp_ = 0.0;
    int realIndex_ = 0;
    double lastSubmitMs_ = 0.0;
    double lastGenerateMs_ = 0.0;
};

}  // namespace gfg
