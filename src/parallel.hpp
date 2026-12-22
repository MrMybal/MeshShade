// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <algorithm>
#include <cstddef>
#include <exception>
#include <thread>
#include <vector>

namespace meshshade {
// Run task(begin, end) over [0, count) on a few threads. Blocks never overlap, so they may write their own output rows.
template<class Task>
void parallel_blocks(std::size_t count, std::size_t smallest, Task&& task) {
    const auto threads = std::min<std::size_t>({8, std::max(1u, std::thread::hardware_concurrency()),
                                                std::max<std::size_t>(1, count / std::max<std::size_t>(1, smallest))});
    if (threads == 1) {
        if (count) task(std::size_t{0}, count);
        return;
    }
    std::vector<std::exception_ptr> errors(threads);
    {
        std::vector<std::jthread> workers;
        workers.reserve(threads);
        for (std::size_t i = 0; i < threads; ++i) workers.emplace_back([&, i] {
            try { task(count * i / threads, count * (i + 1) / threads); }
            catch (...) { errors[i] = std::current_exception(); }
        });
    }
    for (const auto& error : errors) if (error) std::rethrow_exception(error);
}
} // namespace meshshade
