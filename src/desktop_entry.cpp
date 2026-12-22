// SPDX-License-Identifier: GPL-3.0-or-later
#include "desktop_entry.hpp"

#include <cymcp/process.hpp>
#include <iostream>
#ifdef _WIN32
#include <windows.h>
#include <shellapi.h>
#endif

namespace {

int start(const std::vector<std::string>& arguments, const std::filesystem::path& executable) {
    try {
        const auto directory = std::filesystem::absolute(executable).parent_path();
#ifdef MESHSHADE_APPLICATION
        return meshshade::run_desktop(arguments, directory / "bin" / "resources", true);
#else
        return meshshade::run_desktop(arguments, directory / "resources", false);
#endif
    } catch (const std::exception& error) {
#if defined(_WIN32) && defined(MESHSHADE_APPLICATION)
        const int size = MultiByteToWideChar(CP_UTF8, 0, error.what(), -1, nullptr, 0);
        std::wstring message(static_cast<std::size_t>(size), L'\0');
        if (size > 0) MultiByteToWideChar(CP_UTF8, 0, error.what(), -1, message.data(), size);
        MessageBoxW(nullptr, message.empty() ? L"MeshShade could not start." : message.c_str(),
                    L"MeshShade", MB_OK | MB_ICONERROR);
#else
        std::cerr << error.what() << '\n';
#endif
        return 1;
    }
}

#ifdef _WIN32
int start_windows(int count, wchar_t** values) {
    std::vector<std::string> arguments;
    arguments.reserve(static_cast<std::size_t>(count - 1));
    for (int i = 1; i < count; ++i) arguments.push_back(cymcp::path_utf8(values[i]));
    // The first argument has no folder when the editor is found through PATH.
    std::wstring executable(32768, L'\0');
    executable.resize(GetModuleFileNameW(nullptr, executable.data(), static_cast<DWORD>(executable.size())));
    return start(arguments, executable.empty() ? std::filesystem::path(values[0]) : std::filesystem::path(executable));
}
#endif

} // namespace

#if defined(_WIN32) && defined(MESHSHADE_APPLICATION)
int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR, int) {
    int count{};
    auto** values = CommandLineToArgvW(GetCommandLineW(), &count);
    if (!values || count < 1) {
        if (values) LocalFree(values);
        return 1;
    }
    const int result = start_windows(count, values);
    LocalFree(values);
    return result;
}
#elif defined(_WIN32)
int wmain(int argc, wchar_t** argv) { return start_windows(argc, argv); }
#else
int main(int argc, char** argv) {
    const std::filesystem::path invoked(argv[0]);
    const auto found = invoked.has_parent_path() ? invoked : cymcp::find_executable(invoked.string());
    const std::vector<std::string> arguments(argv + 1, argv + argc);
    return start(arguments, found);
}
#endif
