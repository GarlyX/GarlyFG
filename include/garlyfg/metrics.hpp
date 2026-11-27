#pragma once
// Image quality metrics for frame generation testing.

#include "garlyfg/image.hpp"

namespace gfg {

// PSNR over RGB in dB (capped at 99 for identical images).
double psnr(const ImageRGBA8& a, const ImageRGBA8& b);
// Mean SSIM on luma, 8x8 windows with stride 4.
double ssim(const ImageRGBA8& a, const ImageRGBA8& b);
// Mean absolute difference over RGB, 0..255.
double meanAbsDiff(const ImageRGBA8& a, const ImageRGBA8& b);

}  // namespace gfg
