// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <filesystem>
#include <string>
#include <vector>

namespace meshshade {
int run_desktop(const std::vector<std::string>& args, const std::filesystem::path& resources, bool application);
}
