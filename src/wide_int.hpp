// SPDX-License-Identifier: GPL-3.0-or-later
// Fixed-size two's complement integers for exact geometric predicates. Sizes are chosen by the caller so
// that no product can overflow.
#pragma once

#include <array>
#include <cmath>
#include <cstdint>
#ifdef _MSC_VER
#include <intrin.h>
#endif

namespace meshshade {

inline std::uint64_t multiply_wide(std::uint64_t a, std::uint64_t b, std::uint64_t& high) {
#ifdef _MSC_VER
    return _umul128(a, b, &high);
#else
    __extension__ using Pair = unsigned __int128;
    const auto product = static_cast<Pair>(a) * b;
    high = static_cast<std::uint64_t>(product >> 64);
    return static_cast<std::uint64_t>(product);
#endif
}

template<int N>
struct Wide {
    std::array<std::uint64_t, N> v{};

    Wide() = default;
    Wide(std::int64_t value) {
        v.fill(value < 0 ? ~std::uint64_t(0) : 0);
        v[0] = static_cast<std::uint64_t>(value);
    }
    template<int M> requires (M != N)
    explicit Wide(const Wide<M>& other) {
        for (int i = 0; i < N; ++i) v[i] = i < M ? other.v[i] : other.negative() ? ~std::uint64_t(0) : 0;
    }
    bool negative() const { return v[N - 1] >> 63; }
    int sign() const {
        if (negative()) return -1;
        for (const auto limb : v) if (limb) return 1;
        return 0;
    }
    Wide operator-() const {
        Wide result;
        std::uint64_t carry = 1;
        for (int i = 0; i < N; ++i) {
            result.v[i] = ~v[i] + carry;
            carry = carry && !result.v[i];
        }
        return result;
    }
    Wide operator+(const Wide& other) const {
        Wide result;
        std::uint64_t carry = 0;
        for (int i = 0; i < N; ++i) {
            const auto sum = v[i] + other.v[i];
            const auto total = sum + carry;
            carry = std::uint64_t(sum < v[i]) | std::uint64_t(total < sum);
            result.v[i] = total;
        }
        return result;
    }
    Wide operator-(const Wide& other) const { return *this + -other; }
    bool operator==(const Wide&) const = default;

    // Relative error below 2^-51.
    double approximate() const {
        const auto size = negative() ? -*this : *this;
        double result = 0;
        for (int i = N - 1; i >= 0; --i) if (size.v[i]) {
            result = std::ldexp(static_cast<double>(size.v[i]), 64 * i);
            if (i) result += std::ldexp(static_cast<double>(size.v[i - 1]), 64 * (i - 1));
            break;
        }
        return negative() ? -result : result;
    }
};

template<int R, int A, int B>
Wide<R> multiply(const Wide<A>& a, const Wide<B>& b) {
    const auto x = a.negative() ? -a : a;
    const auto y = b.negative() ? -b : b;
    Wide<R> result;
    for (int i = 0; i < A; ++i) {
        if (!x.v[i]) continue;
        std::uint64_t carry = 0;
        for (int j = 0; i + j < R; ++j) {
            if (j >= B && !carry) break;
            std::uint64_t high = 0;
            auto low = j < B ? multiply_wide(x.v[i], y.v[j], high) : 0;
            low += carry;
            high += low < carry;
            auto& out = result.v[i + j];
            out += low;
            carry = high + (out < low);
        }
    }
    return a.negative() != b.negative() ? -result : result;
}

} // namespace meshshade
