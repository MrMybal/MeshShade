// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cymcp/core.hpp>
#include <filesystem>
#include <functional>
#include <string_view>

namespace meshshade {
inline constexpr std::size_t max_scene_bytes = 1024ull * 1024 * 1024;

using CyveylRender = std::function<cymcp::Json(cymcp::Json, const cymcp::Json&,
                                             const std::function<cymcp::Json()>&, const cymcp::CallContext&)>;
#ifdef MESHSHADE_HAS_CYVEYL
CyveylRender make_cyveyl_render(const std::filesystem::path& executable);
#endif

// The optional path tracer is a sibling of the editor and CLI.
inline std::filesystem::path cyveyl_worker(const std::filesystem::path& resources) {
#ifdef MESHSHADE_HAS_CYVEYL
    if (!resources.empty()) {
        auto executable = resources.parent_path() / "meshshade-cyveyl";
#ifdef _WIN32
        executable += ".exe";
#endif
        if (std::filesystem::is_regular_file(executable) && std::filesystem::is_directory(resources / "cyveyl"))
            return executable;
    }
#else
    (void)resources;
#endif
    return {};
}

std::filesystem::path path_of(const cymcp::Json& value);
// System and worker messages use the code page of Windows. JSON only holds UTF-8.
std::string to_utf8(std::string text);
cymcp::Json read_json(const std::filesystem::path& path, std::size_t limit);
void write_bytes(const std::filesystem::path& path, std::string_view data, std::size_t limit);
void write_json(const std::filesystem::path& path, const cymcp::Json& value, std::size_t limit);
// Search PATH, then the places where Blender is usually installed (empty when missing).
std::filesystem::path find_program(const std::string& name);
std::filesystem::path find_blender();
cymcp::Json run_worker(const std::filesystem::path& resources, const std::filesystem::path& script,
                       const cymcp::Json& request, const cymcp::CallContext& context,
                       const std::filesystem::path& blender = {});
cymcp::Json run_render_job(const std::filesystem::path& executable, const cymcp::Json& request,
                           const cymcp::CallContext& context);

} // namespace meshshade
