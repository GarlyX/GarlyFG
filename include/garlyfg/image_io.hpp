#pragma once
// Dependency-free BMP (24/32 bit) reading and writing.

#include <string>

#include "garlyfg/image.hpp"

namespace gfg {

bool loadBMP(const std::string& path, ImageRGBA8& out, std::string* error = nullptr);
bool saveBMP(const std::string& path, const ImageRGBA8& img, std::string* error = nullptr);

// HSV color wheel visualization of a flow field (debugging).
struct FlowDebug;
ImageRGBA8 visualizeFlow(const FlowDebug& flow, int width, int height, float maxMagnitude = 0.0f);

}  // namespace gfg
