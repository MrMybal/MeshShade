// SPDX-License-Identifier: GPL-3.0-or-later
#include "meshshade/session.hpp"
#include "meshshade/workers.hpp"

#include <cymcp/ai.hpp>
#include <cymcp/http.hpp>
#include <cymcp/process.hpp>
#include <cymodelhub/client.hpp>
#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <string_view>

namespace meshshade {
namespace {
using cymcp::CallContext;
using cymcp::Error;
using cymcp::Json;
constexpr std::size_t proposal_limit = 64 * 1024;

template<class Read>
auto read_catalogue(const CallContext& context, Read read) {
    context.cancellation.check();
    cymodelhub::Options options;
    options.request_timeout = std::chrono::seconds(5);
    try {
        cymodelhub::Client hub(std::move(options));
        auto result = read(hub);
        context.cancellation.check();
        return result;
    } catch (const cymodelhub::Error& error) {
        if (error.code == "ServiceUnavailable")
            throw Error(error.code, std::string(error.what()) +
                "\nDownload the official setup at https://github.com/MrMybal/CyModelHub/releases/latest");
        throw Error(error.code, error.what());
    }
}

cymodelhub::Resolution check_shared_model(const std::string& id, const CallContext& context) {
    auto result = read_catalogue(context, [&](cymodelhub::Client& hub) {
        cymodelhub::Requirement need;
        need.id = id;
        need.format = "gguf";
        need.type = "model";
        need.modality = "text";
        return hub.check(need);
    });
    if (result.ready()) {
        if (result.entry.empty()) result.entry = result.path;
        auto extension = cymcp::path_utf8(result.entry.extension());
        std::transform(extension.begin(), extension.end(), extension.begin(),
                       [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        std::error_code error;
        if (extension != ".gguf" || (result.model && result.model->unsafe) ||
            !result.entry.is_absolute() || !std::filesystem::is_regular_file(result.entry, error)) {
            result.status = cymodelhub::Availability::incompatible;
            result.status_name = "incompatible";
            result.reasons.push_back("The model entry must be a readable local GGUF file");
        }
    }
    return result;
}

std::string complete_ollama(const Json& messages, const Json& schema, const CallContext& call) {
    std::string model;
    if (const auto* configured = std::getenv("MESHSHADE_OLLAMA_MODEL")) model = configured;
    std::string base = "http://127.0.0.1:11434";
    if (const auto* configured = std::getenv("MESHSHADE_OLLAMA_URL"); configured && *configured)
        base = configured;
    while (!base.empty() && base.back() == '/') base.pop_back();
    cymcp::parse_url(base);
    if (model.empty()) {
        cymcp::ProviderConfig config;
        config.settings["base_url"] = base;
        cymcp::ProviderRegistry providers;
        model = cymcp::default_model(providers.create("ollama", config)->list_models(call));
    }
    if (model.empty()) throw Error("ModelNotConfigured", "No installed Ollama model was found");
    cymcp::HttpRequest request;
    request.method = "POST";
    request.url = base + "/api/chat";
    request.headers["Content-Type"] = "application/json";
    request.max_response_bytes = 1024 * 1024;
    request.body = Json{{"model", model}, {"stream", false}, {"think", false},
        {"format", schema}, {"options", {{"temperature", 0}, {"num_predict", 1024}, {"num_ctx", 4096}}},
        {"messages", messages}}.dump();
    const auto response = cymcp::HttpClient().perform(request, call.cancellation);
    if (response.status != 200)
        throw Error("OllamaError", "Ollama returned HTTP " + std::to_string(response.status));
    const auto reply = cymcp::parse_json(response.body, request.max_response_bytes);
    return reply.at("message").at("content").get<std::string>();
}

std::string complete_shared_model(const std::filesystem::path& entry, const Json& messages,
                                  const Json& schema, const CallContext& call) {
    cymcp::ProcessOptions options;
#ifdef _WIN32
    if (const auto* configured = _wgetenv(L"MESHSHADE_LLAMA_COMPLETION"); configured && *configured)
#else
    if (const auto* configured = std::getenv("MESHSHADE_LLAMA_COMPLETION"); configured && *configured)
#endif
        options.executable = configured;
    else {
        try {
            options.executable = find_program("llama-completion");
        } catch (const Error& missing) {
            if (missing.code != "ExecutableMissing") throw;
        }
    }
    std::error_code error;
    if (!std::filesystem::is_regular_file(options.executable, error))
        throw Error("LlamaRuntimeMissing",
            "Install llama.cpp or set MESHSHADE_LLAMA_COMPLETION to its llama-completion executable.");
    options.executable = std::filesystem::absolute(options.executable);
    options.cwd = options.executable.parent_path();
    const cymcp::PrivateFile instructions("system.txt", messages[0]["content"].get<std::string>() +
        " Use only as many primitives as necessary, with short names and positive dimensions. "
        "Finish the JSON object as soon as the design is complete.");
    const cymcp::PrivateFile prompt("prompt.txt", messages[1]["content"].get<std::string>());
    const cymcp::PrivateFile grammar("schema.json", schema.dump());
    options.arguments = {"--model", cymcp::path_utf8(entry), "--file", cymcp::path_utf8(prompt.path()),
        "--system-prompt-file", cymcp::path_utf8(instructions.path()),
        "--json-schema-file", cymcp::path_utf8(grammar.path()), "--ctx-size", "4096",
        "--n-predict", "2048", "--temp", "0", "--no-display-prompt", "--conversation", "--single-turn",
        "--simple-io", "--no-warmup", "--no-perf"};
    options.max_line_bytes = 2 * proposal_limit;
    options.max_queue_bytes = 4 * proposal_limit;
    cymcp::Process process(options);
    process.close_input();
    cymcp::ProcessLine line;
    std::string content, failure;
    while (process.next(line, call.cancellation)) {
        if (line.stderr_stream) {
            if (!line.text.empty()) failure = line.text.substr(0, 256);
        } else {
            if (line.text.size() + content.size() >= proposal_limit)
                throw Error("LlamaOutputLimit", "llama-completion exceeded the design response limit");
            content += line.text + '\n';
        }
    }
    const auto exit = process.wait(call.cancellation);
    if (exit)
        throw Error("LlamaError", "llama-completion exited with code " + std::to_string(exit) +
            (failure.empty() ? "" : ". " + cymcp::redact_error_message(failure)));
    // The completion tool can append this marker to stdout after a successful single turn.
    constexpr std::string_view trailer = "[end of text]";
    const auto end = content.find_last_not_of(" \t\r\n");
    if (end != std::string::npos && end + 1 >= trailer.size() &&
        content.compare(end + 1 - trailer.size(), trailer.size(), trailer) == 0)
        content.erase(end + 1 - trailer.size());
    return content;
}
} // namespace

void Session::register_ai() {
    const Json hub_id{{"type", "string"}, {"minLength", 1}, {"maxLength", 256}};
    const Json output{{"type", "object"}};
    tools_.add({"ai.modelhub.list", "Find local text GGUF models in CyModelHub.",
        {{"type", "object"}, {"additionalProperties", false},
         {"properties", {{"query", {{"type", "string"}, {"maxLength", 160}}}}}},
        output, true, [](const Json& args, const CallContext& context) {
            return read_catalogue(context, [&](cymodelhub::Client& hub) {
                cymodelhub::Query query;
                query.type = "model";
                query.modality = "text";
                query.format = "gguf";
                query.text = args.value("query", std::string());
                std::size_t total = 0;
                Json models = Json::array();
                for (const auto& model : hub.list(query, &total))
                    if (!model.unsafe && !model.missing)
                        models.push_back({{"id", model.id}, {"name", model.name}, {"state", model.state},
                                          {"architecture", model.architecture}, {"quantization", model.quantization}});
                return Json{{"models", std::move(models)}, {"total", total}};
            });
        }, {}});
    tools_.add({"ai.modelhub.resolve", "Check an exact CyModelHub ID and return its shared GGUF path when ready.",
        {{"type", "object"}, {"additionalProperties", false}, {"required", {"id"}},
         {"properties", {{"id", hub_id}}}},
        output, true, [](const Json& args, const CallContext& context) {
            const auto resolution = check_shared_model(args.at("id").get<std::string>(), context);
            Json result{{"status", resolution.status_name}, {"reasons", resolution.reasons},
                        {"problems", resolution.problems}};
            if (resolution.ready()) {
                result["entry"] = cymcp::path_utf8(resolution.entry);
                result["path"] = cymcp::path_utf8(resolution.path);
            }
            return result;
        }, {}});
    tools_.add({"ai.suggest_design", "Generate a validated assembly with Ollama or a selected CyModelHub model.",
        {{"type", "object"}, {"additionalProperties", false}, {"required", {"prompt"}},
         {"properties", {{"prompt", {{"type", "string"}, {"minLength", 1}, {"maxLength", 3000}}},
                         {"modelhub_id", hub_id}}}},
        output, true, [this](const Json& args, const CallContext& context) {
            auto call = context;
            call.cancellation = context.cancellation.child();
            call.cancellation.deadline = std::min(call.cancellation.deadline,
                                                  cymcp::Clock::now() + std::chrono::minutes(2));
            auto schema = tools_.describe("scene.add_primitives").at("inputSchema");
            schema["properties"]["objects"]["items"]["required"] = {"type", "name", "dimensions", "position"};
            const Json messages = Json::array({
                {{"role", "system"}, {"content",
                    "Design an assembly of box, sphere or knot primitives in a right-handed Z-up world. "
                    "Dimensions and the centre position are in metres. Return a compact JSON object "
                    "with objects containing type, name, dimensions and position."}},
                {{"role", "user"}, {"content", args.at("prompt")}},
            });
            std::string content;
            if (args.contains("modelhub_id")) {
                const auto resolution = check_shared_model(args.at("modelhub_id").get<std::string>(), call);
                if (!resolution.ready()) {
                    const auto absent = resolution.status == cymodelhub::Availability::absent;
                    auto message = absent ? std::string("The selected model is absent from CyModelHub.")
                                          : "The selected CyModelHub model is " + resolution.status_name + ".";
                    if (!resolution.reasons.empty()) message += " " + resolution.reasons.front();
                    if (resolution.status == cymodelhub::Availability::unverified)
                        message += " Verify it in CyModelHub before using it.";
                    throw Error(absent ? "ModelAbsent" : "ModelNotReady", message);
                }
                content = complete_shared_model(resolution.entry, messages, schema, call);
            } else {
                content = complete_ollama(messages, schema, call);
            }
            try {
                auto proposal = cymcp::parse_json(content, proposal_limit);
                cymcp::validate(proposal, schema);
                return proposal;
            } catch (const Error& response_error) {
                if (!args.contains("modelhub_id")) throw;
                throw Error("InvalidModelResponse",
                    std::string("The shared model did not produce a complete, valid design. ") + response_error.what());
            }
        }, {}});
}
} // namespace meshshade
