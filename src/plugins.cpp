// SPDX-License-Identifier: GPL-3.0-or-later
#include "meshshade/session.hpp"
#include "meshshade/workers.hpp"

#include <algorithm>
#include <cstdlib>
#include <regex>

namespace meshshade {
using cymcp::Json;
using cymcp::Error;

void Session::register_plugins() {
    std::vector roots{resources_ / "plugins"};
#ifdef _WIN32
    const auto* user_plugins = _wgetenv(L"MESHSHADE_PLUGINS");
#else
    const auto* user_plugins = std::getenv("MESHSHADE_PLUGINS");
#endif
    if (user_plugins && *user_plugins) roots.emplace_back(user_plugins);
    Json installed = Json::array();
    Json failures = Json::array();
    const std::regex component("[a-z][a-z0-9_-]{0,47}");
    for (const auto& root : roots) {
        std::error_code error;
        std::vector<std::filesystem::path> manifests;
        for (std::filesystem::directory_iterator it(root, error), end; !error && it != end; it.increment(error)) {
            const auto manifest = it->path() / "plugin.json";
            if (std::filesystem::is_regular_file(manifest)) manifests.push_back(manifest);
        }
        std::ranges::sort(manifests);
        for (const auto& manifest : manifests) {
            try {
                const auto data = read_json(manifest, 128 * 1024);
                if (data.at("api") != 1) throw Error("PluginVersion", "Unsupported plugin API revision");
                const auto id = data.at("id").get<std::string>();
                if (!std::regex_match(id, component)) throw Error("PluginManifest", "Invalid plugin ID");
                const auto description = data.value("description", std::string{});
                const auto version = data.at("version").get<std::string>();
                const auto script = path_of(data.at("entry"));
                if (script.has_parent_path() || script.extension() != ".py")
                    throw Error("PluginManifest", "Plugin entry must name a Python file adjacent to its manifest");
                const auto entry = std::filesystem::canonical(manifest.parent_path() / script);
                if (entry.parent_path() != std::filesystem::canonical(manifest.parent_path()))
                    throw Error("PluginManifest", "Plugin entry escaped the manifest directory");
                const auto& operations = data.at("tools");
                if (!operations.is_array() || operations.empty() || operations.size() > 32)
                    throw Error("PluginManifest", "A plugin must define 1 to 32 tools");
                std::vector<cymcp::Operation> definitions;
                Json names = Json::array();
                for (const auto& item : operations) {
                    const auto op = item.at("name").get<std::string>();
                    if (!std::regex_match(op, component)) throw Error("PluginManifest", "Invalid plugin tool name");
                    const auto name = "plugin." + id + "." + op;
                    const auto mode = item.value("mode", std::string("tool"));
                    if (mode != "tool" && mode != "mesh" && mode != "design")
                        throw Error("PluginManifest", "Unsupported plugin tool mode");
                    const auto input = item.at("input");
                    const auto output = item.value("output", Json{{"type", "object"}});
                    cymcp::check_schema(input);
                    cymcp::check_schema(output);
                    definitions.push_back({name, item.at("description").get<std::string>(), input, output,
                        mode != "mesh", [this, entry, op, mode, output](const Json& args, const cymcp::CallContext& context) {
                            Json request{{"entry", cymcp::path_utf8(entry)}, {"tool", op}, {"arguments", args}};
                            if (mode == "design") request["design_schema"] = tools_.describe("scene.add_primitives").at("inputSchema");
                            const auto result = run_worker(resources_, "plugin_host.py", request, context);
                            if (mode == "mesh") {
                                context.cancellation.check();
                                return tools_.invoke("mesh.create", result, context);
                            }
                            if (mode == "design")
                                cymcp::validate(result, request.at("design_schema"));
                            cymcp::validate(result, output);
                            return result;
                        }, {}});
                    names.push_back(name);
                }
                std::vector<std::string> added;
                try {
                    for (auto& operation : definitions) {
                        const auto name = operation.name;
                        register_extension(std::move(operation));
                        added.push_back(name);
                    }
                } catch (...) {
                    for (const auto& name : added) tools_.remove(name);
                    throw;
                }
                installed.push_back({{"id", id}, {"description", description},
                                     {"version", version}, {"tools", std::move(names)}});
            } catch (const std::exception& failure) {
                failures.push_back({{"manifest", cymcp::path_utf8(manifest)}, {"message", to_utf8(failure.what())}});
            }
        }
    }
    register_extension({"plugins.list", "List trusted local Python plugins and startup diagnostics.",
        {{"type", "object"}, {"additionalProperties", false}}, {{"type", "object"}}, true,
        [installed, failures](const Json&, const cymcp::CallContext&) {
            return Json{{"plugins", installed}, {"errors", failures}};
        }, {}});
}
} // namespace meshshade
