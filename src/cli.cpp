// SPDX-License-Identifier: GPL-3.0-or-later
#include "meshshade/session.hpp"

#include <cymcp/mcp.hpp>
#include <iostream>
#include <string>

namespace {

using cymcp::Json;

int run(const std::vector<std::string>& args, const std::filesystem::path& executable) {
    try {
        meshshade::Session session(executable.parent_path() / "resources");
        const auto& tools = session.tools();
        if (args.empty() || args[0] == "--help") {
            std::cout << "MeshShade CLI\n"
                         "  describe\n  invoke TOOL [JSON]\n  jsonl\n  mcp\n";
        } else if (args[0] == "describe" && args.size() == 1) {
            std::cout << tools.describe().dump(2) << '\n';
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
                                                               {"message", error.what()}}}}.dump() << std::endl;
                } catch (const std::exception& error) {
                    std::cout << Json{{"ok", false}, {"error", {{"code", "InvalidRequest"},
                                                               {"message", error.what()}}}}.dump() << std::endl;
                }
            }
        } else if (args[0] == "mcp" && args.size() == 1) {
            cymcp::McpServer(tools, "MeshShade").serve_stdio(std::cin, std::cout);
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
    return run(args, std::filesystem::absolute(argv[0]));
}
#else
int main(int argc, char** argv) {
    const std::filesystem::path invoked(argv[0]);
    const auto found = invoked.has_parent_path() ? invoked : cymcp::find_executable(argv[0]);
    return run({argv + 1, argv + argc}, std::filesystem::absolute(found));
}
#endif
