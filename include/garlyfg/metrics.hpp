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

// Edge PSNR: squared error weighted by the reference's luma gradient magnitude, so errors on
// object boundaries / texture edges (halo, tearing) dominate. dB, capped at 99.
double edgePsnr(const ImageRGBA8& out, const ImageRGBA8& ref);
// PSNR of the outer `strip` pixels only (all four sides): content entering / leaving the screen on camera motion.
double borderPsnr(const ImageRGBA8& out, const ImageRGBA8& ref, int strip = 32);
// Share of the total squared error that sits in the worst `fraction` of `block`x`block` tiles (0..1). Concentrated
// error (high share) is what the eye sees as blocks / tears; spread error reads as softness.
double worstBlockShare(const ImageRGBA8& out, const ImageRGBA8& ref, int block = 16, double fraction = 0.05);

// Temporal flicker of the error between two consecutive generated frames:
// mean |(out1 - ref1) - (out0 - ref0)| over RGB, 0..255. A stable generator keeps its (small)
// error consistent from frame to frame; lower is better.
double errorFlicker(const ImageRGBA8& out0, const ImageRGBA8& ref0, const ImageRGBA8& out1, const ImageRGBA8& ref1);

}  // namespace gfg
