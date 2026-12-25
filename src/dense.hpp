// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <cmath>
#include <cstddef>
#include <span>
#include <stdexcept>
#include <vector>

namespace meshshade {
// Cholesky factor of a small symmetric matrix, stored by rows in its lower half. False when it is not positive.
inline bool cholesky(std::vector<double>& a, std::size_t n) {
    for (std::size_t j = 0; j < n; ++j) {
        auto* rj = a.data() + j * n;
        double d = rj[j];
        for (std::size_t k = 0; k < j; ++k) d -= rj[k] * rj[k];
        if (!(d > 0)) return false;
        rj[j] = d = std::sqrt(d);
        for (std::size_t i = j + 1; i < n; ++i) {
            auto* ri = a.data() + i * n;
            double s = ri[j];
            for (std::size_t k = 0; k < j; ++k) s -= ri[k] * rj[k];
            ri[j] = s / d;
        }
    }
    return true;
}
inline void cholesky_solve(const std::vector<double>& a, std::size_t n, std::span<double> x) {
    for (std::size_t i = 0; i < n; ++i) {
        for (std::size_t k = 0; k < i; ++k) x[i] -= a[i * n + k] * x[k];
        x[i] /= a[i * n + i];
    }
    for (std::size_t i = n; i-- > 0;) {
        for (std::size_t k = i + 1; k < n; ++k) x[i] -= a[k * n + i] * x[k];
        x[i] /= a[i * n + i];
    }
}

// Normal equations of a small least squares problem.
class DenseSystem {
public:
    explicit DenseSystem(std::size_t n) : n_(n), matrix_(n * n), right_(n) {}
    void clear() {
        matrix_.assign(matrix_.size(), 0);
        right_.assign(n_, 0);
    }
    void add(const std::vector<double>& row, double residual, double weight, std::span<const std::size_t> used) {
        for (const auto i : used) {
            right_[i] += weight * row[i] * residual;
            for (const auto j : used) if (j <= i) matrix_[i * n_ + j] += weight * row[i] * row[j];
        }
    }
    // Step to subtract, with each diagonal enlarged by the damping.
    std::vector<double> solve(double damping) const {
        auto a = matrix_;
        for (std::size_t i = 0; i < n_; ++i) a[i * n_ + i] = a[i * n_ + i] * (1 + damping) + 1e-300;
        if (!cholesky(a, n_)) throw std::runtime_error("Singular least squares system");
        auto x = right_;
        cholesky_solve(a, n_, x);
        return x;
    }

private:
    std::size_t n_;
    std::vector<double> matrix_, right_;
};
} // namespace meshshade
