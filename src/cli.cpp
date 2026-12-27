// SPDX-License-Identifier: GPL-3.0-or-later
#include "meshshade/automation.hpp"
#include "meshshade/session.hpp"

#include <cymcp/mcp.hpp>
#include <iostream>
#include <string>
#ifdef _WIN32
#include <windows.h>
#endif

namespace {

using cymcp::Json;

int run(const std::vector<std::string>& args, const std::filesystem::path& executable) {
    try {
        meshshade::Session session(executable.parent_path() / "resources");
        const auto& tools = session.tools();
        if (args.size() == 1 && (args[0] == "--version" || args[0] == "version")) {
            std::cout << "MeshShade " MESHSHADE_VERSION "\n";
        } else if (args.empty() || args[0] == "--help") {
            std::cout << "MeshShade " MESHSHADE_VERSION " CLI\n"
                         "  --version\n  describe [--tools PROFILE]\n  invoke TOOL [JSON]\n  jsonl\n  mcp [--tools PROFILE]\n"
                         "Tool profiles:";
            for (const auto profile : meshshade::tool_profile_names()) std::cout << ' ' << profile;
            std::cout << '\n';
        } else if (args[0] == "describe" && (args.size() == 1 || (args.size() == 3 && args[1] == "--tools"))) {
            const auto profile = args.size() == 3 ? meshshade::make_tool_profile(tools, args[2]) : nullptr;
            std::cout << (profile ? *profile : tools).describe().dump(2) << '\n';
        } else if (args[0] == "invoke" && (args.size() == 2 || args.size() == 3)) {
            const auto params = args.size() == 3 ? cymcp::parse_json(args[2]) : Json::object();
            std::cout << tools.invoke(args[1], params).dump() << '\n';
        } else if (args[0] == "jsonl" && args.size() == 1) {
            std::string line;
            while (std::getline(std::cin, line)) {
                try {
                    std::cout << cymcp::dispatch_app(tools, cymcp::parse_json(line)).dump() << std::endl;
                } catch (const cymcp::Error& error) {
                    std::cout << Json{{"ok", false}, {"error", {{"code", error.code},
                                                               {"message", meshshade::to_utf8(error.what())}}}}.dump() << std::endl;
                } catch (const std::exception& error) {
                    std::cout << Json{{"ok", false}, {"error", {{"code", "InvalidRequest"},
                                                               {"message", meshshade::to_utf8(error.what())}}}}.dump() << std::endl;
                }
            }
        } else if (args[0] == "mcp" && (args.size() == 1 || (args.size() == 3 && args[1] == "--tools"))) {
            const auto profile = args.size() == 3 ? meshshade::make_tool_profile(tools, args[2]) : nullptr;
            meshshade::ImageMessageStream output(std::cout);
            cymcp::McpServer(profile ? *profile : tools, "MeshShade").serve_stdio(std::cin, output);
        } else {
            throw cymcp::Error("InvalidArguments", "Run meshshade-cli --help");
        }
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}

} // namespace

#ifdef _WIN32
int wmain(int argc, wchar_t** argv) {
    std::vector<std::string> args;
    for (int i = 1; i < argc; ++i) args.push_back(cymcp::path_utf8(argv[i]));
    // argv[0] has no folder when the CLI is found through PATH.
    std::wstring executable(32768, L'\0');
    executable.resize(GetModuleFileNameW(nullptr, executable.data(), static_cast<DWORD>(executable.size())));
    return run(args, executable.empty() ? std::filesystem::absolute(argv[0]) : std::filesystem::path(executable));
}
#else
int main(int argc, char** argv) {
    const std::filesystem::path invoked(argv[0]);
    const auto found = invoked.has_parent_path() ? invoked : cymcp::find_executable(argv[0]);
    return run({argv + 1, argv + argc}, std::filesystem::absolute(found));
}
#endif
