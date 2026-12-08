// SPDX-License-Identifier: AGPL-3.0-or-later
#include "image_ops.hpp"

#include <algorithm>
#include <cmath>

namespace pc {
std::vector<std::uint8_t> resize_bilinear(const std::uint8_t* src, int sw, int sh, int channels, int dw, int dh) {
    std::vector<std::uint8_t> out(std::size_t(dw) * dh * channels);
    const double scale_x = double(sw) / dw, scale_y = double(sh) / dh;
    std::vector<int> x1(dw), x2(dw);
    std::vector<double> dx(dw);
    for (int x = 0; x < dw; ++x) {
        const double position = x * scale_x;
        x1[x] = std::max(int(std::floor(position)), 0);
        x2[x] = std::min(int(std::ceil(position)), sw - 1);
        dx[x] = position - x1[x];
    }
    std::uint8_t* target = out.data();
    for (int y = 0; y < dh; ++y) {
        const double position = y * scale_y;
        const int y1 = std::max(int(std::floor(position)), 0);
        const int y2 = std::min(int(std::ceil(position)), sh - 1);
        const double dy = position - y1;
        const std::uint8_t* top = src + std::size_t(y1) * sw * channels;
        const std::uint8_t* bottom = src + std::size_t(y2) * sw * channels;
        for (int x = 0; x < dw; ++x) {
            for (int c = 0; c < channels; ++c) {
                const double value = (1 - dx[x]) * (1 - dy) * top[x1[x] * channels + c] +
                                     dx[x] * (1 - dy) * top[x2[x] * channels + c] +
                                     (1 - dx[x]) * dy * bottom[x1[x] * channels + c] +
                                     dx[x] * dy * bottom[x2[x] * channels + c];
                *target++ = static_cast<std::uint8_t>(value);  // truncates, like a JS Uint8Array
            }
        }
    }
    return out;
}

std::vector<float> to_planar_input(const std::uint8_t* rgba, std::size_t pixels) {
    std::vector<float> out(pixels * 3);
    for (std::size_t i = 0; i < pixels; ++i)
        for (std::size_t c = 0; c < 3; ++c) out[c * pixels + i] = (rgba[i * 4 + c] - 128.0f) / 256.0f;
    return out;
}

std::vector<std::uint8_t> to_alpha(const float* values, std::size_t count) {
    std::vector<std::uint8_t> out(count);
    for (std::size_t i = 0; i < count; ++i)
        out[i] = static_cast<std::uint8_t>(std::clamp(values[i] * 255.0f, 0.0f, 255.0f));
    return out;
}
}  // namespace pc
