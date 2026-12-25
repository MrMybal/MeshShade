// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <span>
#include <stdexcept>
#include <vector>

namespace meshshade {
// Factor of a large symmetric positive matrix with few values a row. A reverse Cuthill-McKee order keeps the values
// close to the diagonal, and each row is stored from its first value.
class EnvelopeCholesky {
public:
    struct Entry {
        std::uint32_t row, column;
        double value;
    };
    EnvelopeCholesky() = default;
    // Lower half with the diagonal, in any order. Repeated places are added.
    EnvelopeCholesky(std::size_t n, std::vector<Entry> entries) : order_(n), first_(n), start_(n + 1) {
        std::ranges::sort(entries, [](const Entry& a, const Entry& b) { return a.row != b.row ? a.row < b.row : a.column < b.column; });
        std::size_t kept = 0;
        for (const auto& e : entries) {
            if (kept && entries[kept - 1].row == e.row && entries[kept - 1].column == e.column) entries[kept - 1].value += e.value;
            else entries[kept++] = e;
        }
        entries.resize(kept);
        arrange(entries);
        for (std::size_t i = 0; i < n; ++i) first_[i] = static_cast<std::uint32_t>(i);
        for (const auto& e : entries) {
            const auto a = order_[e.row], b = order_[e.column];
            first_[std::max(a, b)] = std::min(first_[std::max(a, b)], std::min(a, b));
        }
        for (std::size_t i = 0; i < n; ++i) start_[i + 1] = start_[i] + i - first_[i] + 1;
        values_.resize(start_[n]);
        for (const auto& e : entries) {
            const auto a = order_[e.row], b = order_[e.column];
            at(std::max(a, b), std::min(a, b)) = e.value;
        }
        for (std::size_t i = 0; i < n; ++i) {
            auto* row = values_.data() + start_[i];
            for (std::size_t j = first_[i]; j < i; ++j) {
                const std::size_t from = std::max(first_[i], first_[j]);
                row[j - first_[i]] = (row[j - first_[i]] - dot(row + from - first_[i], values_.data() + start_[j] + from - first_[j], j - from)) /
                    values_[start_[j + 1] - 1];
            }
            const double d = row[i - first_[i]] - dot(row, row, i - first_[i]);
            if (!(d > 0)) throw std::runtime_error("The sparse system is not positive");
            row[i - first_[i]] = std::sqrt(d);
        }
    }

    void solve(std::span<double> x) const {
        const auto n = order_.size();
        std::vector<double> y(n);
        for (std::size_t i = 0; i < n; ++i) y[order_[i]] = x[i];
        for (std::size_t i = 0; i < n; ++i) {
            const auto* row = values_.data() + start_[i];
            const auto length = i - first_[i];
            y[i] = (y[i] - dot(row, y.data() + first_[i], length)) / row[length];
        }
        for (std::size_t i = n; i-- > 0;) {
            const auto* row = values_.data() + start_[i];
            const auto length = i - first_[i];
            const double v = y[i] /= row[length];
            auto* out = y.data() + first_[i];
            for (std::size_t k = 0; k < length; ++k) out[k] -= v * row[k];
        }
        for (std::size_t i = 0; i < n; ++i) x[i] = y[order_[i]];
    }

private:
    double& at(std::size_t row, std::size_t column) { return values_[start_[row] + column - first_[row]]; }

    static double dot(const double* a, const double* b, std::size_t n) {
        double s0 = 0, s1 = 0, s2 = 0, s3 = 0;
        std::size_t i = 0;
        for (; i + 4 <= n; i += 4) {
            s0 += a[i] * b[i];
            s1 += a[i + 1] * b[i + 1];
            s2 += a[i + 2] * b[i + 2];
            s3 += a[i + 3] * b[i + 3];
        }
        for (; i < n; ++i) s0 += a[i] * b[i];
        return s0 + s1 + s2 + s3;
    }

    // New place of each row.
    void arrange(const std::vector<Entry>& entries) {
        const auto n = order_.size();
        std::vector<std::uint32_t> offset(n + 1), next;
        for (const auto& e : entries) if (e.row != e.column) ++offset[e.row + 1], ++offset[e.column + 1];
        for (std::size_t i = 0; i < n; ++i) offset[i + 1] += offset[i];
        std::vector<std::uint32_t> links(offset[n]);
        next.assign(offset.begin(), offset.end() - 1);
        for (const auto& e : entries) if (e.row != e.column) links[next[e.row]++] = e.column, links[next[e.column]++] = e.row;
        const auto degree = [&](std::uint32_t i) { return offset[i + 1] - offset[i]; };
        std::vector<std::uint32_t> queue, seen(n);
        std::uint32_t turn = 0;
        const auto flood = [&](std::uint32_t from) {
            ++turn;
            queue.assign(1, from);
            seen[from] = turn;
            for (std::size_t head = 0; head < queue.size(); ++head) {
                const auto i = queue[head];
                const auto begin = queue.size();
                for (auto k = offset[i]; k < offset[i + 1]; ++k) if (seen[links[k]] != turn) seen[links[k]] = turn, queue.push_back(links[k]);
                std::sort(queue.begin() + std::ptrdiff_t(begin), queue.end(), [&](auto a, auto b) { return degree(a) != degree(b) ? degree(a) < degree(b) : a < b; });
            }
        };
        std::vector<unsigned char> placed(n);
        std::size_t place = 0;
        for (std::uint32_t i = 0; i < n; ++i) if (!placed[i]) {
            flood(i);
            for (int k = 0; k < 3; ++k) flood(queue.back()); // From one end to the other.
            for (const auto j : queue) placed[j] = 1, order_[j] = static_cast<std::uint32_t>(n - 1 - place++);
        }
    }

    std::vector<std::uint32_t> order_, first_;
    std::vector<std::size_t> start_;
    std::vector<double> values_;
};
} // namespace meshshade
