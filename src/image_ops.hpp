// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once
#include <cstdint>
#include <vector>

namespace pc {
// Same arithmetic as the web editor's library (@imgly/background-removal 1.5.5),
// so the desktop app feeds the model the same numbers as the website does.
std::vector<std::uint8_t> resize_bilinear(const std::uint8_t* src, int sw, int sh, int channels, int dw, int dh);
// RGBA bytes -> planar RGB floats, (value - 128) / 256.
std::vector<float> to_planar_input(const std::uint8_t* rgba, std::size_t pixels);
// Model output 0..1 -> alpha bytes.
std::vector<std::uint8_t> to_alpha(const float* values, std::size_t count);
}  // namespace pc
