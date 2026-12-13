// SPDX-License-Identifier: GPL-3.0-or-later
#include "cyinstaller_update.hpp"
#include "meshshade/workers.hpp"
#include <cymcp/process.hpp>
#include <stdexcept>

#ifdef _WIN32
#include <windows.h>
#include <shellapi.h>
#include <tlhelp32.h>
#elif defined(__linux__)
#include <spawn.h>
#include <sys/wait.h>
#include <unistd.h>
extern char** environ;
#endif

namespace meshshade {
namespace {
constexpr auto app_id = "mrmybal.meshshade";
#ifdef _WIN32
constexpr auto engine_cli = "cyinstall.exe";
constexpr auto engine_ui = "cyinstall-ui.exe";
// CyInstaller relocates its UI before replacing the installation.
HANDLE relocated_window(DWORD launcher_pid) {
    const auto snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snapshot == INVALID_HANDLE_VALUE) return nullptr;
    PROCESSENTRY32W entry{};
    entry.dwSize = sizeof(entry);
    HANDLE process = nullptr;
    for (BOOL found = Process32FirstW(snapshot, &entry); found; found = Process32NextW(snapshot, &entry)) {
        if (entry.th32ParentProcessID == launcher_pid && _wcsicmp(entry.szExeFile, L"cyinstall-ui.exe") == 0) {
            process = OpenProcess(SYNCHRONIZE | PROCESS_QUERY_LIMITED_INFORMATION, FALSE, entry.th32ProcessID);
            if (process) break;
        }
    }
    CloseHandle(snapshot);
    return process;
}
#else
constexpr auto engine_cli = "cyinstall";
constexpr auto engine_ui = "cyinstall-ui";
#endif

std::filesystem::path local_path(const std::filesystem::path& root, const std::filesystem::path& relative) {
    if (relative.empty() || relative.has_root_path())
        throw std::runtime_error("Invalid relative MeshShade path");
    for (const auto& component : relative)
        if (component == ".." || component == ".")
            throw std::runtime_error("Invalid relative MeshShade path");
    const auto resolved = std::filesystem::weakly_canonical(root / relative);
    const auto inside = resolved.lexically_relative(root);
    if (inside.empty() || inside == "." || inside.has_root_path() || *inside.begin() == "..")
        throw std::runtime_error("A local MeshShade path escapes its folder");
    return resolved;
}
}

CyInstallerUpdate::CyInstallerUpdate(const std::filesystem::path& install_root) {
#if defined(_WIN32) || defined(__linux__)
    if (install_root.empty()) return;
    try {
        const auto root = std::filesystem::weakly_canonical(install_root);
        if (!std::filesystem::exists(root / "_cyinstall")) return;
        engine_ = local_path(root, "_cyinstall");
        const auto receipt = read_json(local_path(root, "_cyinstall/app-install.json"), 64 * 1024);
        if (receipt.value("app_id", "") != app_id)
            throw std::runtime_error("The local CyInstaller receipt belongs to another application");
        if (receipt.value("portable", false)) {
            const auto marker = read_json(local_path(root, "_cyinstall/portable.json"), 4096);
            if (marker.value("portable_format", 0) != 1 || marker.value("app_id", "") != app_id ||
                receipt.value("install_dir", "") != ".")
                throw std::runtime_error("Invalid portable MeshShade receipt");
            const auto config = path_of(receipt.at("paths").at("config"));
            if (config.empty()) throw std::runtime_error("Missing portable configuration directory");
            portable_profile_ = local_path(root, config / "editor.json");
            portable_root_ = root;
        } else {
            const auto installed_at = path_of(receipt.at("install_dir"));
            scope_ = receipt.value("scope", "");
            if (!installed_at.is_absolute() || !std::filesystem::equivalent(installed_at, root) ||
                (scope_ != "user" && scope_ != "machine"))
                throw std::runtime_error("The local CyInstaller receipt does not match this installation");
        }
        if (!std::filesystem::is_regular_file(local_path(root, std::filesystem::path("_cyinstall") / engine_cli)) ||
            !std::filesystem::is_regular_file(local_path(root, std::filesystem::path("_cyinstall") / engine_ui)))
            throw std::runtime_error("The local CyInstaller engine or update window is missing");
        installed_ = true;
    } catch (const std::exception& failure) {
        error_ = std::string(failure.what()) + ". Use the offline setup or extract the complete portable archive.";
    }
#else
    (void)install_root;
#endif
}

CyInstallerUpdate::~CyInstallerUpdate() {
    cancellation_.cancel();
    if (check_.valid()) check_.wait();
#ifdef _WIN32
    if (window_process_) CloseHandle(window_process_);
#endif
}

CyInstallerUpdate::Result CyInstallerUpdate::run(const char* command, bool automatic) const {
    cymcp::ProcessOptions options;
    options.executable = engine_ / engine_cli;
    options.cwd = engine_;
    options.arguments = {"--json", "--non-interactive", "--scope", scope_, command, "--app", app_id};
    if (automatic) options.arguments.push_back("--auto");
    options.max_line_bytes = 2 * 1024 * 1024;
    options.max_queue_bytes = 4 * 1024 * 1024;
    auto budget = cancellation_.child();
    budget.deadline = cymcp::Clock::now() + std::chrono::seconds(std::string_view(command) == "check" ? 60 : 8);
    cymcp::Process process(options);
    process.close_input();
    cymcp::ProcessLine line;
    cymcp::Json result;
    std::string detail;
    while (process.next(line, budget)) {
        const auto event = cymcp::Json::parse(line.text, nullptr, false);
        if (event.is_object() && event.value("type", "") == "result") result = event;
        if (line.stderr_stream && !line.text.empty()) detail = line.text;
    }
    const auto code = process.wait(budget);
    if (result.is_null())
        throw std::runtime_error(detail.empty() ? "CyInstaller returned no result (exit " + std::to_string(code) + ")"
                                                  : detail);
    return {code, std::move(result)};
}

bool CyInstallerUpdate::startup() {
    if (!installed_) return false;
    try {
        const auto result = run("startup");
        if (result.code == 103) {
            launch_window(true);
            return true;
        }
        if (result.code != 0) throw std::runtime_error(result.event.value("message", "Startup check failed"));
    } catch (const std::exception& failure) {
        error_ = failure.what();
        // Keep a pending rollback or failed startup check visible if the handoff could not start.
        installed_ = false;
    }
    return false;
}

void CyInstallerUpdate::after_startup() {
    if (installed_ && !busy()) start_check(true);
}

bool CyInstallerUpdate::busy() const {
    if (check_.valid()) return true;
#ifdef _WIN32
    return window_process_ != nullptr;
#elif defined(__linux__)
    return window_pid_ != 0;
#else
    return false;
#endif
}

void CyInstallerUpdate::start_check(bool automatic) {
    error_.clear();
    message_ = "Checking for updates…";
    check_ = std::async(std::launch::async, [this, automatic] {
        if (automatic) {
            const auto confirmation = run("confirm");
            if (confirmation.code != 0)
                throw std::runtime_error(confirmation.event.value("message", "Startup confirmation failed"));
        }
        return run("check", automatic);
    });
}

void CyInstallerUpdate::check() {
    if (busy()) return;
    if (!installed_) {
        if (error_.empty())
            error_ = "Use the offline CyInstaller setup or the complete portable archive to enable updates.";
        return;
    }
    start_check(false);
}

void CyInstallerUpdate::poll() {
    if (check_.valid() && check_.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
        message_.clear();
        available_ = false;
        try {
            const auto result = check_.get();
            available_ = result.code == 100 || result.code == 102;
            if (result.code != 0 && !available_)
                throw std::runtime_error(result.event.value("message", "Update check failed"));
            message_ = result.event.value("message", "Update check complete");
            if (result.event.value("offline", false)) message_ = "Offline · " + message_;
        } catch (const std::exception& failure) {
            error_ = failure.what();
        }
    }
#ifdef _WIN32
    if (window_process_ && WaitForSingleObject(window_process_, 0) == WAIT_OBJECT_0) {
        DWORD code = 0;
        GetExitCodeProcess(window_process_, &code);
        const auto relocated = code == 0 ? relocated_window(GetProcessId(window_process_)) : nullptr;
        if (code != 0)
            error_ = "CyInstaller stopped (exit " + std::to_string(code) + "). You can check again.";
        CloseHandle(window_process_);
        window_process_ = relocated;
    }
#elif defined(__linux__)
    if (window_pid_) {
        int status = 0;
        if (waitpid(window_pid_, &status, WNOHANG) == window_pid_) {
            window_pid_ = 0;
            if (!WIFEXITED(status) || WEXITSTATUS(status) != 0)
                error_ = "CyInstaller stopped. You can check again.";
        }
    }
#endif
}

void CyInstallerUpdate::show_update() {
    if (!available_ || busy()) return;
    error_.clear();
    try {
        launch_window(false);
    } catch (const std::exception& failure) {
        error_ = failure.what();
    }
}

void CyInstallerUpdate::launch_window(bool rollback) {
#ifdef _WIN32
    const auto exe = engine_ / engine_ui;
    std::wstring parameters = rollback ? L"startup" : L"update ui";
    // Only literal options and the numeric PID are passed to the installed updater.
    parameters += L" --app mrmybal.meshshade --scope " + std::wstring(scope_.begin(), scope_.end()) + L" --wait-pid " +
                  std::to_wstring(GetCurrentProcessId()) + L" --relaunch";
    SHELLEXECUTEINFOW launch{};
    launch.cbSize = sizeof(launch);
    launch.fMask = SEE_MASK_NOCLOSEPROCESS | SEE_MASK_FLAG_NO_UI;
    launch.lpVerb = L"open";
    launch.lpFile = exe.c_str();
    launch.lpParameters = parameters.c_str();
    launch.lpDirectory = engine_.c_str();
    launch.nShow = SW_SHOWNORMAL;
    if (!ShellExecuteExW(&launch) || !launch.hProcess)
        throw std::runtime_error("Could not open CyInstaller. Run the MeshShade setup to repair the installation.");
    window_process_ = launch.hProcess;
#elif defined(__linux__)
    auto executable = (engine_ / engine_ui).string();
    std::vector<std::string> arguments{executable, rollback ? "startup" : "update"};
    if (!rollback) arguments.emplace_back("ui");
    arguments.insert(arguments.end(), {"--app", app_id, "--scope", scope_, "--wait-pid",
                                       std::to_string(getpid()), "--relaunch"});
    std::vector<char*> argv;
    for (auto& argument : arguments) argv.push_back(argument.data());
    argv.push_back(nullptr);
    pid_t child = 0;
    if (posix_spawn(&child, executable.c_str(), nullptr, nullptr, argv.data(), environ) != 0)
        throw std::runtime_error("Could not open the local CyInstaller update window");
    window_pid_ = child;
#else
    (void)rollback;
#endif
}

} // namespace meshshade
