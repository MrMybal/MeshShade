// SPDX-License-Identifier: GPL-3.0-or-later
#include "meshshade/image.hpp"
#include "meshshade/workers.hpp"
#include "parallel.hpp"

#include <stb_image.h>
#include <stb_image_write.h>
#include <algorithm>
#include <cctype>
#include <cmath>
#include <fstream>
#include <memory>
#include <string>

namespace meshshade {
namespace {
using cymcp::Error;

std::string read_bytes(const std::filesystem::path& path) {
    std::ifstream input(path, std::ios::binary);
    if (!input) throw Error("ImageRead", "Cannot open " + cymcp::path_utf8(path));
    std::string data{std::istreambuf_iterator<char>(input), {}};
    if (data.empty() || data.size() > 512u * 1024 * 1024) throw Error("ImageRead", "Empty or oversized image");
    return data;
}

const unsigned char* bytes(const std::string& data) { return reinterpret_cast<const unsigned char*>(data.data()); }

// Five by seven characters.
constexpr std::string_view letters = "ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-_.%";
constexpr std::array<std::array<unsigned char, 7>, 40> glyphs{{
    {14, 17, 17, 31, 17, 17, 17}, {30, 17, 17, 30, 17, 17, 30}, {14, 17, 16, 16, 16, 17, 14}, {30, 17, 17, 17, 17, 17, 30},
    {31, 16, 16, 30, 16, 16, 31}, {31, 16, 16, 30, 16, 16, 16}, {14, 17, 16, 23, 17, 17, 15}, {17, 17, 17, 31, 17, 17, 17},
    {14, 4, 4, 4, 4, 4, 14}, {7, 2, 2, 2, 2, 18, 12}, {17, 18, 20, 24, 20, 18, 17}, {16, 16, 16, 16, 16, 16, 31},
    {17, 27, 21, 21, 17, 17, 17}, {17, 25, 21, 19, 17, 17, 17}, {14, 17, 17, 17, 17, 17, 14}, {30, 17, 17, 30, 16, 16, 16},
    {14, 17, 17, 17, 21, 18, 13}, {30, 17, 17, 30, 20, 18, 17}, {15, 16, 16, 14, 1, 1, 30}, {31, 4, 4, 4, 4, 4, 4},
    {17, 17, 17, 17, 17, 17, 14}, {17, 17, 17, 17, 17, 10, 4}, {17, 17, 17, 21, 21, 27, 17}, {17, 17, 10, 4, 10, 17, 17},
    {17, 17, 10, 4, 4, 4, 4}, {31, 1, 2, 4, 8, 16, 31}, {14, 17, 19, 21, 25, 17, 14}, {4, 12, 4, 4, 4, 4, 14},
    {14, 17, 1, 2, 4, 8, 31}, {31, 2, 4, 2, 1, 17, 14}, {2, 6, 10, 18, 31, 2, 2}, {31, 16, 30, 1, 1, 17, 14},
    {6, 8, 16, 30, 17, 17, 14}, {31, 1, 2, 4, 8, 8, 8}, {14, 17, 17, 14, 17, 17, 14}, {14, 17, 17, 15, 1, 2, 12},
    {0, 0, 0, 31, 0, 0, 0}, {0, 0, 0, 0, 0, 0, 31}, {0, 0, 0, 0, 0, 12, 12}, {24, 25, 2, 4, 8, 19, 3}}};
} // namespace

std::array<int, 2> image_size(const std::filesystem::path& path) {
    const auto data = read_bytes(path);
    int width = 0, height = 0, channels = 0;
    if (!stbi_info_from_memory(bytes(data), static_cast<int>(data.size()), &width, &height, &channels) || width < 1 || height < 1 ||
        width > image_side_limit || height > image_side_limit)
        throw Error("ImageRead", "Choose a PNG or JPEG picture of at most 16384 pixels a side");
    return {width, height};
}

Pixels read_image(const std::filesystem::path& path) {
    const auto data = read_bytes(path);
    Pixels result;
    int channels = 0;
    const std::unique_ptr<unsigned char, decltype(&stbi_image_free)> image(stbi_load_from_memory(bytes(data),
        static_cast<int>(data.size()), &result.width, &result.height, &channels, 3), stbi_image_free);
    if (!image || result.width > image_side_limit || result.height > image_side_limit)
        throw Error("ImageRead", "Could not read " + cymcp::path_utf8(path));
    result.rgb.assign(image.get(), image.get() + std::size_t(3) * result.width * result.height);
    return result;
}

void write_png(const std::filesystem::path& path, const Pixels& image) {
    std::string data;
    const auto append = [](void* context, void* chunk, int count) {
        static_cast<std::string*>(context)->append(static_cast<const char*>(chunk), static_cast<std::size_t>(count));
    };
    if (!stbi_write_png_to_func(append, &data, image.width, image.height, 3, image.rgb.data(), image.width * 3))
        throw Error("ImageWrite", "Could not encode the image");
    write_bytes(path, data, SIZE_MAX);
}

Pixels shrink(const Pixels& source, int side) {
    const auto largest = std::max(source.width, source.height);
    if (largest <= side) return source;
    Pixels result(std::max(1, source.width * side / largest), std::max(1, source.height * side / largest), 0);
    // Area average, one axis at a time, so thin lines stay visible.
    const auto pass = [](const auto& in, int count, int from, int to, int stride, int step, auto& out, int out_stride, int out_step) {
        for (int i = 0; i < to; ++i) {
            const double begin = double(i) * from / to, end = double(i + 1) * from / to;
            for (int line = 0; line < count; ++line) for (int c = 0; c < 3; ++c) {
                double total = 0;
                for (int k = int(begin); k < from && k < end; ++k)
                    total += in[std::size_t(line) * step + std::size_t(k) * stride + c] * (std::min(end, k + 1.) - std::max(begin, double(k)));
                out[std::size_t(line) * out_step + std::size_t(i) * out_stride + c] = static_cast<float>(total / (end - begin));
            }
        }
    };
    std::vector<float> rows(std::size_t(3) * result.width * source.height), columns(result.rgb.size());
    pass(source.rgb, source.height, source.width, result.width, 3, source.width * 3, rows, 3, result.width * 3);
    pass(rows, result.width, source.height, result.height, result.width * 3, 3, columns, result.width * 3, 3);
    std::ranges::transform(columns, result.rgb.begin(), [](float v) { return static_cast<unsigned char>(std::clamp(v + .5f, 0.f, 255.f)); });
    return result;
}

void paste_window(const Pixels& source, std::array<double, 4> window, Pixels& target, int left, int top, int width, int height) {
    const double sx = (window[2] - window[0]) / width, sy = (window[3] - window[1]) / height;
    const int samples = std::clamp(static_cast<int>(std::ceil(std::max(sx, sy))), 1, 8);
    parallel_blocks(static_cast<std::size_t>(height), 64, [&](std::size_t begin, std::size_t end) {
        for (int y = int(begin); y < int(end); ++y) for (int x = 0; x < width; ++x) {
            std::array<double, 3> sum{};
            int inside = 0;
            for (int j = 0; j < samples; ++j) for (int i = 0; i < samples; ++i) {
                const double u = window[0] + (x + (i + .5) / samples) * sx, v = window[1] + (y + (j + .5) / samples) * sy;
                if (u < 0 || v < 0 || u >= source.width || v >= source.height) continue;
                ++inside;
                const double a = std::clamp(u - .5, 0., source.width - 1.), b = std::clamp(v - .5, 0., source.height - 1.);
                const int x0 = int(a), y0 = int(b), x1 = std::min(x0 + 1, source.width - 1), y1 = std::min(y0 + 1, source.height - 1);
                const double s = a - x0, t = b - y0;
                for (int c = 0; c < 3; ++c)
                    sum[c] += (1 - t) * ((1 - s) * source.at(x0, y0)[c] + s * source.at(x1, y0)[c]) +
                              t * ((1 - s) * source.at(x0, y1)[c] + s * source.at(x1, y1)[c]);
            }
            if (!inside || left + x < 0 || top + y < 0 || left + x >= target.width || top + y >= target.height) continue;
            for (int c = 0; c < 3; ++c) target.at(left + x, top + y)[c] = static_cast<unsigned char>(sum[c] / inside + .5);
        }
    });
}

void draw_line(Pixels& image, double x0, double y0, double x1, double y1, std::array<unsigned char, 3> color, double thickness) {
    if (!std::isfinite(x0 + y0 + x1 + y1)) return;
    const double half = thickness / 2, dx = x1 - x0, dy = y1 - y0, square = dx * dx + dy * dy;
    const int left = int(std::max(0., std::floor(std::min(x0, x1) - half - 1))), right = int(std::min(image.width - 1., std::max(x0, x1) + half + 1));
    const int top = int(std::max(0., std::floor(std::min(y0, y1) - half - 1))), bottom = int(std::min(image.height - 1., std::max(y0, y1) + half + 1));
    for (int y = top; y <= bottom; ++y) for (int x = left; x <= right; ++x) {
        const double px = x + .5 - x0, py = y + .5 - y0;
        const double t = square > 0 ? std::clamp((px * dx + py * dy) / square, 0., 1.) : 0;
        const double cover = std::clamp(half + .5 - std::hypot(px - t * dx, py - t * dy), 0., 1.);
        if (cover > 0) for (int c = 0; c < 3; ++c) {
            auto& value = image.at(x, y)[c];
            value = static_cast<unsigned char>(value + (color[c] - value) * cover + .5);
        }
    }
}

void draw_label(Pixels& image, int left, int top, std::string_view text, int scale) {
    const auto plot = [&](int x, int y, unsigned char value) { image.set(x, y, {value, value, value}); };
    const int width = static_cast<int>(text.size()) * 6 * scale + scale, height = 9 * scale;
    for (int y = 0; y < height; ++y) for (int x = 0; x < width; ++x) plot(left + x, top + y, 18);
    for (std::size_t i = 0; i < text.size(); ++i) {
        const auto index = letters.find(static_cast<char>(std::toupper(static_cast<unsigned char>(text[i]))));
        if (index == letters.npos) continue;
        for (int row = 0; row < 7; ++row) for (int column = 0; column < 5; ++column)
            if (glyphs[index][row] >> (4 - column) & 1)
                for (int y = 0; y < scale; ++y) for (int x = 0; x < scale; ++x)
                    plot(left + scale + (static_cast<int>(i) * 6 + column) * scale + x, top + (row + 1) * scale + y, 235);
    }
}

Pixels tile(const std::vector<Pixels>& cells, const std::vector<std::string_view>& labels, int columns) {
    if (cells.empty() || columns < 1) throw Error("ImageWrite", "The sheet has no view");
    constexpr int gap = 2;
    const int width = cells.front().width, height = cells.front().height;
    const auto rows = (static_cast<int>(cells.size()) + columns - 1) / columns;
    Pixels sheet(columns * (width + gap) - gap, rows * (height + gap) - gap, 40);
    for (std::size_t i = 0; i < cells.size(); ++i) {
        const auto& image = cells[i];
        if (image.width != width || image.height != height) throw Error("ImageWrite", "Views must share one size");
        const int left = static_cast<int>(i) % columns * (width + gap), top = static_cast<int>(i) / columns * (height + gap);
        for (int row = 0; row < height; ++row) std::copy_n(image.at(0, row), width * 3, sheet.at(left, top + row));
        if (i < labels.size() && !labels[i].empty()) draw_label(sheet, left + 6, top + 6, labels[i], std::max(1, height / 256));
    }
    return sheet;
}
} // namespace meshshade
