// SPDX-License-Identifier: GPL-3.0-or-later
#include "meshshade/workers.hpp"

#include <cymcp/process.hpp>
#include <algorithm>
#include <condition_variable>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <mutex>
#include <optional>
#include <thread>
#ifdef _WIN32
#include <windows.h>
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

std::string to_utf8(std::string text) {
    try {
        (void)Json(text).dump();
        return text;
    } catch (const Json::exception&) {}
#ifdef _WIN32
    const auto size = MultiByteToWideChar(CP_ACP, 0, text.data(), static_cast<int>(text.size()), nullptr, 0);
    std::wstring wide(static_cast<std::size_t>(std::max(size, 0)), L'\0');
    MultiByteToWideChar(CP_ACP, 0, text.data(), static_cast<int>(text.size()), wide.data(), size);
    const auto length = WideCharToMultiByte(CP_UTF8, 0, wide.data(), size, nullptr, 0, nullptr, nullptr);
    std::string result(static_cast<std::size_t>(std::max(length, 0)), '\0');
    WideCharToMultiByte(CP_UTF8, 0, wide.data(), size, result.data(), length, nullptr, nullptr);
    if (!result.empty()) return result;
#endif
    for (auto& c : text) if (static_cast<unsigned char>(c) > 127) c = '?';
    return text;
}

Json read_json(const std::filesystem::path& path, std::size_t limit) {
    std::error_code error;
    const auto name = cymcp::path_utf8(path);
    const auto bytes = std::filesystem::file_size(path, error);
    if (error) throw Error("ReadError", (std::filesystem::exists(path, error) ? "Cannot read " : "File not found: ") + name);
    if (bytes > limit)
        throw Error("FileTooLarge", name + " has " + std::to_string(bytes) + " bytes and the limit is " + std::to_string(limit) + " bytes");
    std::ifstream file(path, std::ios::binary);
    std::string data(static_cast<std::size_t>(bytes), '\0');
    if (!file.read(data.data(), static_cast<std::streamsize>(data.size()))
        || file.peek() != std::char_traits<char>::eof())
        throw Error("ReadError", "The file changed during the read, or could not be read: " + name);
    try {
        return cymcp::parse_json(data, limit);
    } catch (const Error& problem) {
        throw Error(problem.code, std::string(problem.what()) + ": " + name);
    }
}

void write_json(const std::filesystem::path& path, const Json& value, std::size_t limit) {
    write_bytes(path, value.dump(), limit);
}

void write_bytes(const std::filesystem::path& path, std::string_view data, std::size_t limit) {
    auto temporary = path;
    temporary += "." + cymcp::random_token(16) + ".tmp";
    if (data.size() > limit)
        throw Error("FileTooLarge", "Nothing was written: " + cymcp::path_utf8(path) + " would have " + std::to_string(data.size()) +
            " bytes, which could not be read back. The limit is " + std::to_string(limit) + " bytes");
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

std::filesystem::path find_program(const std::string& name) {
#ifdef _WIN32
    // PATH may hold folders outside the ANSI code page, so read it as UTF-16.
    if (const auto* value = _wgetenv(L"PATH")) {
        const std::wstring paths(value);
        for (std::size_t at = 0; at <= paths.size();) {
            const auto end = std::min(paths.find(L';', at), paths.size());
            auto folder = paths.substr(at, end - at);
            at = end + 1;
            std::erase(folder, L'"');
            if (folder.empty()) continue;
            auto candidate = std::filesystem::path(folder) / path_of(name);
            if (candidate.extension() != L".exe") candidate += L".exe";
            std::error_code error;
            if (std::filesystem::is_regular_file(candidate, error)) return std::filesystem::absolute(candidate);
        }
    }
    throw Error("ExecutableMissing", "Cannot find " + name + " in PATH");
#else
    return cymcp::find_executable(name);
#endif
}

#ifdef _WIN32
static std::filesystem::path registry_path(HKEY root, const wchar_t* key, const wchar_t* name) {
    DWORD bytes = 0;
    if (RegGetValueW(root, key, name, RRF_RT_REG_SZ, nullptr, nullptr, &bytes) != ERROR_SUCCESS || bytes < 4) return {};
    std::wstring value(bytes / sizeof(wchar_t), L'\0');
    if (RegGetValueW(root, key, name, RRF_RT_REG_SZ, nullptr, value.data(), &bytes) != ERROR_SUCCESS) return {};
    return std::filesystem::path(value.c_str());
}
#endif

// Steam records every library folder in a small VDF file next to the client.
static std::filesystem::path steam_blender() {
    std::vector<std::filesystem::path> clients;
#ifdef _WIN32
    clients = {registry_path(HKEY_CURRENT_USER, L"Software\\Valve\\Steam", L"SteamPath"),
               registry_path(HKEY_LOCAL_MACHINE, L"SOFTWARE\\WOW6432Node\\Valve\\Steam", L"InstallPath")};
    constexpr auto program = "blender.exe";
#else
    if (const auto* home = std::getenv("HOME"))
        clients = {std::filesystem::path(home) / ".steam/steam", std::filesystem::path(home) / ".local/share/Steam"};
    constexpr auto program = "blender";
#endif
    for (const auto& client : clients) {
        if (client.empty()) continue;
        std::vector libraries{client};
        std::ifstream file(client / "steamapps" / "libraryfolders.vdf", std::ios::binary);
        for (std::string line; std::getline(file, line);) {
            // A line holds a tab-separated pair: "path"  "J:\\_Steam"
            const auto key = line.find("\"path\"");
            if (key == std::string::npos) continue;
            const auto first = line.find('"', key + 6);
            if (first == std::string::npos) continue;
            std::string folder;
            for (auto i = first + 1; i < line.size() && line[i] != '"'; ++i) {
                if (line[i] == '\\' && i + 1 < line.size()) ++i;
                folder += line[i];
            }
            libraries.push_back(path_of(folder));
        }
        for (const auto& library : libraries) {
            const auto candidate = library / "steamapps" / "common" / "Blender" / program;
            std::error_code error;
            if (std::filesystem::is_regular_file(candidate, error)) return candidate;
        }
    }
    return {};
}

std::filesystem::path find_blender() {
#ifdef _WIN32
    const auto* configured = _wgetenv(L"MESHSHADE_BLENDER");
#else
    const auto* configured = std::getenv("MESHSHADE_BLENDER");
#endif
    if (configured && *configured) return std::filesystem::path(configured);
    try {
        return find_program("blender");
    } catch (const Error& error) {
        if (error.code != "ExecutableMissing") throw;
    }
#ifdef _WIN32
    std::filesystem::path newest;
    std::filesystem::file_time_type date{};
    for (const auto* variable : {L"ProgramFiles", L"ProgramW6432"}) {
        const auto* programs = _wgetenv(variable);
        if (!programs) continue;
        std::error_code error;
        const auto root = std::filesystem::path(programs) / L"Blender Foundation";
        for (std::filesystem::directory_iterator dir(root, error), end; !error && dir != end; dir.increment(error)) {
            const auto exe = dir->path() / L"blender.exe";
            std::error_code entry_error;
            if (!std::filesystem::is_regular_file(exe, entry_error)) continue;
            const auto modified = std::filesystem::last_write_time(exe, entry_error);
            if (!entry_error && (newest.empty() || modified > date)) {
                date = modified;
                newest = exe;
            }
        }
    }
    if (!newest.empty()) return newest;
#elif defined(__APPLE__)
    const std::filesystem::path app("/Applications/Blender.app/Contents/MacOS/Blender");
    std::error_code error;
    if (std::filesystem::is_regular_file(app, error)) return app;
#endif
    return steam_blender();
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
        return find_program(fallback);
    } catch (const Error& error) {
        if (error.code != "ExecutableMissing") throw;
        throw Error("PythonMissing", "Install Python 3.11+ or configure MESHSHADE_PYTHON");
    }
}

namespace {
// Exports are written next to their destination, then renamed. The folder belongs to
// this process because a cancelled worker is killed before it can clean up.
struct Staging {
    std::filesystem::path path;

    explicit Staging(const std::filesystem::path& target) {
        const auto parent = std::filesystem::absolute(target).parent_path();
        std::error_code error;
        if (!std::filesystem::is_directory(parent, error))
            throw Error("WriteError", "The destination folder does not exist: " + cymcp::path_utf8(parent));
        path = parent / (".meshshade-" + cymcp::random_token(16));
        if (!std::filesystem::create_directory(path, error))
            throw Error("WriteError", "Cannot write to the destination folder: " + cymcp::path_utf8(parent));
    }
    ~Staging() {
        // Windows may release the files of a killed process slightly later.
        for (int attempt = 0; attempt < 40; ++attempt) {
            std::error_code error;
            std::filesystem::remove_all(path, error);
            if (!std::filesystem::exists(path, error)) return;
            std::this_thread::sleep_for(std::chrono::milliseconds(50));
        }
    }
    Staging(const Staging&) = delete;
    Staging& operator=(const Staging&) = delete;
};

// Large vertex arrays travel in a binary file next to the JSON message:
// {"$array": [type, byte offset, rows, columns]}
struct ArrayField {
    std::string_view name;
    std::size_t columns;
    bool integer;
};
constexpr ArrayField array_fields[]{
    {"positions", 3, false}, {"normals", 3, false}, {"uv", 2, false}, {"uv1", 2, false}, {"uv2", 2, false}, {"uv3", 2, false}, {"colors", 4, false},
    {"mask", 1, false}, {"vertex_wear", 1, false}, {"indices", 1, true}, {"face_sizes", 1, true}, {"face_materials", 1, true}};
constexpr std::size_t small_array = 256;

bool pack_array(std::string_view key, const Json& value, std::string& text, std::string& binary) {
    const auto field = std::ranges::find(array_fields, key, &ArrayField::name);
    if (field == std::end(array_fields) || !value.is_array() || value.size() < small_array) return false;
    const auto start = binary.size();
    binary.resize(start + value.size() * field->columns * 4);
    auto* out = binary.data() + start;
    const auto append = [&](const Json& item) {
        if (!item.is_number()) return false;
        if (field->integer) {
            const auto number = item.get<std::uint32_t>();
            std::memcpy(out, &number, 4);
        } else {
            const auto number = item.get<float>();
            std::memcpy(out, &number, 4);
        }
        out += 4;
        return true;
    };
    for (const auto& row : value) {
        bool valid = field->columns == 1 ? append(row) : row.is_array() && row.size() == field->columns;
        if (valid && field->columns > 1)
            for (const auto& item : row) valid = valid && append(item);
        if (!valid) {
            binary.resize(start);
            return false;
        }
    }
    text += Json{{"$array", {field->integer ? "<u4" : "<f4", start, value.size(), field->columns}}}.dump();
    return true;
}

void pack_json(const Json& value, std::string& text, std::string& binary) {
    if (value.is_object()) {
        text += '{';
        bool first = true;
        for (const auto& [key, item] : value.items()) {
            if (!first) text += ',';
            first = false;
            text += Json(key).dump() + ':';
            if (!pack_array(key, item, text, binary)) pack_json(item, text, binary);
        }
        text += '}';
    } else if (value.is_array() && !value.empty() && value.front().is_structured()) {
        text += '[';
        for (std::size_t i = 0; i < value.size(); ++i) {
            if (i) text += ',';
            pack_json(value[i], text, binary);
        }
        text += ']';
    } else text += value.dump();
}

template<class T>
Json read_array(const char* data, std::size_t rows, std::size_t columns) {
    Json result = Json::array();
    auto& values = result.get_ref<Json::array_t&>();
    values.reserve(rows);
    const auto next = [&data] {
        T number;
        std::memcpy(&number, data, sizeof(T));
        data += sizeof(T);
        return number;
    };
    for (std::size_t row = 0; row < rows; ++row) {
        if (columns == 1) values.emplace_back(next());
        else {
            Json::array_t item;
            item.reserve(columns);
            for (std::size_t i = 0; i < columns; ++i) item.emplace_back(next());
            values.emplace_back(std::move(item));
        }
    }
    return result;
}

void unpack_json(Json& value, const std::string& binary) {
    if (value.is_object()) {
        if (const auto found = value.find("$array"); found != value.end()) {
            const auto& spec = *found;
            const auto start = spec.at(1).get<std::size_t>(), rows = spec.at(2).get<std::size_t>(),
                       columns = spec.at(3).get<std::size_t>();
            if (!columns || columns > 4 || start > binary.size() || rows > (binary.size() - start) / (4 * columns))
                throw Error("WorkerFailed", "Worker returned a truncated array");
            const auto* data = binary.data() + start;
            value = spec.at(0) == "<u4" ? read_array<std::uint32_t>(data, rows, columns)
                                        : read_array<float>(data, rows, columns);
            return;
        }
        for (auto& item : value) unpack_json(item, binary);
    } else if (value.is_array() && !value.empty() && value.front().is_structured())
        for (auto& item : value) unpack_json(item, binary);
}

std::string read_binary(const std::filesystem::path& path) {
    std::error_code error;
    const auto bytes = std::filesystem::file_size(path, error);
    if (error) return {};
    if (bytes > max_scene_bytes) throw Error("ReadError", "The worker result exceeds the size limit");
    std::string data(static_cast<std::size_t>(bytes), '\0');
    std::ifstream file(path, std::ios::binary);
    if (!file.read(data.data(), static_cast<std::streamsize>(data.size())))
        throw Error("ReadError", "The worker result could not be read");
    return data;
}

// A process kept between calls, and released after a short pause.
struct WarmProcess {
    std::timed_mutex mutex;
    std::condition_variable_any wake;
    std::unique_ptr<cymcp::Process> process;
    cymcp::Clock::time_point expires{};
    Json key; // What the process has loaded.
    std::jthread idle;

    void keep_warm(std::chrono::seconds pause) {
        expires = cymcp::Clock::now() + pause;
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

constexpr std::string_view result_prefix = "MeshShadeResult ";

bool warm_blender_enabled() {
#ifdef _WIN32
    const auto* value = _wgetenv(L"MESHSHADE_WARM_BLENDER");
    return !value || std::wstring_view(value) != L"0";
#else
    const auto* value = std::getenv("MESHSHADE_WARM_BLENDER");
    return !value || std::string_view(value) != "0";
#endif
}

// Blender takes longer to start than most edits take to run. The script reloads the factory
// scene after each job, so a warm process sees the same state as a new one. Returns false when
// no warm process could finish the job: the caller then runs it in a process of its own.
bool run_warm_blender(cymcp::ProcessOptions options, const Json& job, const cymcp::Cancellation& cancellation) {
    static WarmProcess worker;
    const std::unique_lock lock(worker.mutex, std::try_to_lock);
    if (!lock.owns_lock()) return false; // Concurrent calls keep running side by side.
    try {
        const Json key{cymcp::path_utf8(options.executable), options.arguments.back()};
        if (!worker.process || !worker.process->running() || worker.key != key) {
            worker.process.reset();
            options.arguments.insert(options.arguments.end(), {"--", "--serve"});
            worker.process = std::make_unique<cymcp::Process>(options);
            worker.key = key;
        }
        worker.process->write(job.dump() + "\n", cancellation);
        cymcp::ProcessLine line;
        while (worker.process->next(line, cancellation)) {
            if (line.stderr_stream || !line.text.starts_with(result_prefix)) continue;
            // The script leaves after an exceptionally large job, to return its memory.
            if (line.text.ends_with("exit")) worker.process.reset();
            else worker.keep_warm(std::chrono::seconds(60));
            return true;
        }
    } catch (const Error&) {
        worker.process.reset();
        cancellation.check();
        return false;
    } catch (...) {
        worker.process.reset();
        throw;
    }
    worker.process.reset();
    return false;
}
}

static Json run_request(cymcp::ProcessOptions options, const Json& request, const cymcp::CallContext& context,
                        int minutes = 4, bool blender_tools = false, const std::filesystem::path& staging = {}) {
    constexpr auto limit = max_scene_bytes;
    std::string serialized, arrays;
    if (blender_tools) pack_json(request, serialized, arrays);
    else serialized = request.dump();
    if (serialized.size() > limit || arrays.size() > limit) throw Error("WorkerLimit", "Worker request is too large");
    cymcp::PrivateFile input("request.json", serialized);
    if (!arrays.empty()) write_bytes(input.path().parent_path() / "request.bin", arrays, limit);
    serialized = {};
    arrays = {};
    cymcp::PrivateFile result("result.json", "");
    auto cancellation = context.cancellation.child();
    cancellation.deadline = std::min(cancellation.deadline, cymcp::Clock::now() + std::chrono::minutes(minutes));
    options.max_line_bytes = 1024 * 1024;
    const auto read_reply = [&] {
        auto reply = read_json(result.path(), limit);
        if (reply.contains("error")) throw Error("WorkerError", reply.at("error").get<std::string>());
        if (blender_tools) unpack_json(reply.at("result"), read_binary(result.path().parent_path() / "result.bin"));
        return std::move(reply.at("result"));
    };
    if (blender_tools && warm_blender_enabled() &&
        run_warm_blender(options, {{"request", cymcp::path_utf8(input.path())}, {"result", cymcp::path_utf8(result.path())},
                                   {"staging", cymcp::path_utf8(staging)}}, cancellation))
        return read_reply();
    if (blender_tools) options.arguments.push_back("--");
    options.arguments.push_back(cymcp::path_utf8(input.path()));
    options.arguments.push_back(cymcp::path_utf8(result.path()));
    if (!staging.empty()) options.arguments.push_back(cymcp::path_utf8(staging));
    cymcp::Process process(options);
    process.close_input();
    std::string diagnostic;
    cymcp::ProcessLine line;
    while (process.next(line, cancellation)) {
        if (!line.text.empty()) diagnostic = line.text.substr(0, 512);
    }
    if (process.wait(cancellation) != 0)
        throw Error("WorkerFailed", "Worker exited before producing a result. " +
                                   cymcp::redact_error_message(diagnostic));
    return read_reply();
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
    const bool tools = script == "blender_tools.py";
    if (!blender.empty() && !tools) options.arguments.push_back("--");
    const auto action = request.value("action", std::string{});
    std::optional<Staging> staging;
    if (request.contains("path") && (action == "export" || action.find(".export_") != std::string::npos))
        staging.emplace(path_of(request.at("path")));
    return run_request(std::move(options), request, context, script == "reconstruction.py" ? 180 : 4, tools,
                       staging ? staging->path : std::filesystem::path{});
}

#ifdef MESHSHADE_HAS_CYVEYL
// One serialized renderer per MeshShade session. Keep GPU pipelines warm during a
// sequence of exports, but return the device and its VRAM after a short pause.
CyveylRender make_cyveyl_render(const std::filesystem::path& executable) {
    auto worker = std::make_shared<WarmProcess>();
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
                worker->key = nullptr;
                cymcp::ProcessOptions start;
                start.executable = executable;
                start.arguments = {"--render-stream"};
                start.max_line_bytes = 1024 * 1024;
                process = std::make_unique<cymcp::Process>(start);
            }
            if (key.is_null() || key != worker->key) {
                const auto data = describe().dump();
                if (data.size() > max_scene_bytes) throw Error("WorkerLimit", "Render request is too large");
                input = std::make_unique<cymcp::PrivateFile>("scene.json", data);
                options["document"] = cymcp::path_utf8(input->path());
            }
            process->write(options.dump() + "\n", cancel);
            cymcp::ProcessLine line;
            std::string diagnostic;
            while (process->next(line, cancel)) {
                if (!line.stderr_stream && line.text.starts_with(result_prefix)) {
                    const auto reply = cymcp::parse_json(line.text.substr(result_prefix.size()));
                    if (reply.contains("error")) throw Error("WorkerError", reply.at("error").get<std::string>());
                    worker->key = key;
                    worker->keep_warm(std::chrono::seconds(30));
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
