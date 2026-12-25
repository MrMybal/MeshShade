// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <algorithm>
#include <atomic>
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

// Run task(i) for each long job. Every job may use parallel_blocks itself, so only a few run at once.
template<class Task>
void parallel_jobs(std::size_t count, Task&& task) {
    const auto workers = std::clamp<std::size_t>(std::thread::hardware_concurrency() / 4, 1, 6);
    std::atomic<std::size_t> next{};
    parallel_blocks(std::min(count, workers), 1, [&](std::size_t begin, std::size_t end) {
        for (auto worker = begin; worker < end; ++worker) for (auto i = next++; i < count; i = next++) {
            try { task(i); }
            catch (...) { next = count; throw; }
        }
    });
}
} // namespace meshshade
