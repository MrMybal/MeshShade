// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cymcp/core.hpp>
#include <filesystem>

namespace meshshade {
inline constexpr std::size_t max_scene_bytes = 1024ull * 1024 * 1024;

std::filesystem::path path_of(const cymcp::Json& value);
cymcp::Json read_json(const std::filesystem::path& path, std::size_t limit);
void write_json(const std::filesystem::path& path, const cymcp::Json& value, std::size_t limit);
cymcp::Json run_worker(const std::filesystem::path& resources, const std::filesystem::path& script,
                       const cymcp::Json& request, const cymcp::CallContext& context,
                       const std::filesystem::path& blender = {});
cymcp::Json run_render_job(const std::filesystem::path& executable, const cymcp::Json& request,
                           const cymcp::CallContext& context);

} // namespace meshshade
