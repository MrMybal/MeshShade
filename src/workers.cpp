// SPDX-License-Identifier: GPL-3.0-or-later
#include "meshshade/workers.hpp"

#include <cymcp/process.hpp>
#include <algorithm>
#include <cstdlib>
#include <fstream>
#ifdef MESHSHADE_HAS_CYVEYL
#include <condition_variable>
#include <thread>
#endif

namespace meshshade {
using cymcp::Error;
using cymcp::Json;

std::filesystem::path path_of(const Json& value) {
    const auto& text = value.get_ref<const std::string&>();
    if (text.find('\0') != std::string::npos)
        throw Error("InvalidPath", "Path contains a null character");
    return std::filesystem::path(std::u8string(text.begin(), text.end()));
}

Json read_json(const std::filesystem::path& path, std::size_t limit) {
    std::error_code error;
    const auto bytes = std::filesystem::file_size(path, error);
    if (error || bytes > limit)
        throw Error("ReadError", "Cannot read file or file exceeds the size limit");
    std::ifstream file(path, std::ios::binary);
    std::string data(static_cast<std::size_t>(bytes), '\0');
    if (!file.read(data.data(), static_cast<std::streamsize>(data.size()))
        || file.peek() != std::char_traits<char>::eof())
        throw Error("ReadError", "File changed or could not be read");
    return cymcp::parse_json(data, limit);
}

void write_json(const std::filesystem::path& path, const Json& value, std::size_t limit) {
    write_bytes(path, value.dump(), limit);
}

void write_bytes(const std::filesystem::path& path, std::string_view data, std::size_t limit) {
    auto temporary = path;
    temporary += "." + cymcp::random_token(16) + ".tmp";
    if (data.size() > limit) throw Error("WriteError", "File exceeds the size limit");
    try {
        std::ofstream file(temporary, std::ios::binary | std::ios::trunc);
        file.write(data.data(), static_cast<std::streamsize>(data.size()));
        file.close();
        if (!file) throw Error("WriteError", "Could not write the file");
        std::filesystem::rename(temporary, path);
    } catch (...) {
        std::error_code ignored;
        std::filesystem::remove(temporary, ignored);
        throw;
    }
}

static std::filesystem::path python_executable(const std::filesystem::path& resources) {
#ifdef _WIN32
    const auto* configured = _wgetenv(L"MESHSHADE_PYTHON");
    const auto bundled = resources / "python" / "python.exe";
    constexpr auto fallback = "python";
#else
    const auto* configured = std::getenv("MESHSHADE_PYTHON");
    const auto bundled = resources / "python" / "bin" / "python3";
    constexpr auto fallback = "python3";
#endif
    if (configured && *configured) return configured;
    if (std::filesystem::is_regular_file(bundled)) return std::filesystem::absolute(bundled);
    try {
        return cymcp::find_executable(fallback);
    } catch (const Error& error) {
        if (error.code != "ExecutableMissing") throw;
        throw Error("PythonMissing", "Install Python 3.11+ or configure MESHSHADE_PYTHON");
    }
}

static Json run_request(cymcp::ProcessOptions options, const Json& request,
                        const cymcp::CallContext& context, int minutes = 4) {
    constexpr auto limit = max_scene_bytes;
    const auto serialized = request.dump();
    if (serialized.size() > limit) throw Error("WorkerLimit", "Worker request is too large");
    cymcp::PrivateFile input("request.json", serialized);
    cymcp::PrivateFile result("result.json", "");
    options.arguments.push_back(cymcp::path_utf8(input.path()));
    options.arguments.push_back(cymcp::path_utf8(result.path()));
    options.max_line_bytes = 1024 * 1024;
    cymcp::Process process(options);
    process.close_input();
    auto cancellation = context.cancellation.child();
    cancellation.deadline = std::min(cancellation.deadline, cymcp::Clock::now() + std::chrono::minutes(minutes));
    std::string diagnostic;
    cymcp::ProcessLine line;
    while (process.next(line, cancellation)) {
        if (!line.text.empty()) diagnostic = line.text.substr(0, 512);
    }
    if (process.wait(cancellation) != 0)
        throw Error("WorkerFailed", "Worker exited before producing a result. " +
                                   cymcp::redact_error_message(diagnostic));
    const auto reply = read_json(result.path(), limit);
    if (reply.contains("error")) throw Error("WorkerError", reply.at("error").get<std::string>());
    return reply.at("result");
}

Json run_worker(const std::filesystem::path& resources, const std::filesystem::path& script,
                const Json& request, const cymcp::CallContext& context,
                const std::filesystem::path& blender) {
    const auto entry = std::filesystem::absolute(resources / script);
    if (!std::filesystem::is_regular_file(entry))
        throw Error("WorkerMissing", "Required worker script is missing");
    cymcp::ProcessOptions options;
    options.executable = blender.empty() ? python_executable(resources) : blender;
    if (blender.empty()) options.arguments = {"-I", "-B"};
    else options.arguments = {"--background", "--factory-startup", "--disable-autoexec",
                              "--python-exit-code", "7", "--python"};
    options.arguments.push_back(cymcp::path_utf8(entry));
    if (!blender.empty()) options.arguments.push_back("--");
    return run_request(std::move(options), request, context, script == "reconstruction.py" ? 180 : 4);
}

#ifdef MESHSHADE_HAS_CYVEYL
// One serialized renderer per MeshShade session. Keep GPU pipelines warm during a
// sequence of exports, but return the device and its VRAM after a short pause.
CyveylRender make_cyveyl_render(const std::filesystem::path& executable) {
    struct Worker {
        std::timed_mutex mutex;
        std::condition_variable_any wake;
        std::unique_ptr<cymcp::Process> process;
        cymcp::Clock::time_point expires{};
        Json scene_key;
        std::jthread idle;

        void keep_warm() {
            expires = cymcp::Clock::now() + std::chrono::seconds(30);
            if (!idle.joinable()) idle = std::jthread([this](std::stop_token stop) {
                std::unique_lock lock(mutex);
                while (!stop.stop_requested()) {
                    wake.wait(lock, stop, [&] { return process != nullptr; });
                    if (stop.stop_requested()) break;
                    const auto until = expires;
                    wake.wait_until(lock, stop, until, [&] { return until != expires || !process; });
                    if (process && cymcp::Clock::now() >= expires) process.reset();
                }
            });
            wake.notify_one();
        }
    };
    auto worker = std::make_shared<Worker>();
    return [executable, worker](Json options, const Json& key, const std::function<Json()>& describe,
                                const cymcp::CallContext& context) {
        auto cancel = context.cancellation.child();
        cancel.deadline = std::min(cancel.deadline, cymcp::Clock::now() + std::chrono::minutes(4));
        std::unique_lock lock(worker->mutex, std::defer_lock);
        while (!lock.try_lock_for(std::chrono::milliseconds(25))) cancel.check();
        cancel.check();
        std::unique_ptr<cymcp::PrivateFile> input;
        auto& process = worker->process;
        try {
            if (!process || !process->running()) {
                worker->scene_key = nullptr;
                cymcp::ProcessOptions start;
                start.executable = executable;
                start.arguments = {"--render-stream"};
                start.max_line_bytes = 1024 * 1024;
                process = std::make_unique<cymcp::Process>(start);
            }
            if (key.is_null() || key != worker->scene_key) {
                const auto data = describe().dump();
                if (data.size() > max_scene_bytes) throw Error("WorkerLimit", "Render request is too large");
                input = std::make_unique<cymcp::PrivateFile>("scene.json", data);
                options["document"] = cymcp::path_utf8(input->path());
            }
            process->write(options.dump() + "\n", cancel);
            cymcp::ProcessLine line;
            std::string diagnostic;
            constexpr std::string_view prefix = "MeshShadeResult ";
            while (process->next(line, cancel)) {
                if (!line.stderr_stream && line.text.starts_with(prefix)) {
                    const auto reply = cymcp::parse_json(line.text.substr(prefix.size()));
                    if (reply.contains("error")) throw Error("WorkerError", reply.at("error").get<std::string>());
                    worker->scene_key = key;
                    worker->keep_warm();
                    return reply.at("result");
                }
                if (!line.text.empty()) diagnostic = line.text.substr(0, 512);
            }
            throw Error("WorkerFailed", "Cyveyl exited before producing a result. " +
                        cymcp::redact_error_message(diagnostic));
        } catch (...) {
            // Never consume a late reply from a cancelled request on the next export.
            process.reset();
            throw;
        }
    };
}
#endif

Json run_render_job(const std::filesystem::path& executable, const Json& request,
                    const cymcp::CallContext& context) {
    cymcp::ProcessOptions options;
    options.executable = executable;
    options.arguments = {"--render-job"};
    return run_request(std::move(options), request, context);
}

} // namespace meshshade
