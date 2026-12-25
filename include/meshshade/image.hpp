// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <algorithm>
#include <array>
#include <cstddef>
#include <filesystem>
#include <string_view>
#include <vector>

namespace meshshade {

struct Pixels {
    int width{}, height{};
    std::vector<unsigned char> rgb;

    Pixels() = default;
    Pixels(int w, int h, unsigned char value) : width(w), height(h), rgb(std::size_t(3) * w * h, value) {}
    unsigned char* at(int x, int y) { return rgb.data() + (std::size_t(y) * width + x) * 3; }
    const unsigned char* at(int x, int y) const { return rgb.data() + (std::size_t(y) * width + x) * 3; }
    void set(int x, int y, std::array<unsigned char, 3> color) {
        if (x >= 0 && y >= 0 && x < width && y < height) std::copy_n(color.data(), 3, at(x, y));
    }
};

inline constexpr int image_side_limit = 16384;
std::array<int, 2> image_size(const std::filesystem::path& path);
Pixels read_image(const std::filesystem::path& path);
void write_png(const std::filesystem::path& path, const Pixels& image);
// Reduce the longest side, averaging every pixel so thin lines stay visible.
Pixels shrink(const Pixels& source, int side);
// Draw one window of an image over a rectangle of another, reading four neighbours or averaging.
void paste_window(const Pixels& source, std::array<double, 4> window, Pixels& target, int left, int top, int width, int height);
void draw_line(Pixels& image, double x0, double y0, double x1, double y1, std::array<unsigned char, 3> color, double thickness);
// Capitals, digits and dashes. Other characters leave a gap.
void draw_label(Pixels& image, int left, int top, std::string_view text, int scale);
Pixels tile(const std::vector<Pixels>& cells, const std::vector<std::string_view>& labels, int columns);

} // namespace meshshade
