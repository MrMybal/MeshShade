// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cymcp/core.hpp>
#include <filesystem>
#include <future>
#include <string>

namespace meshshade {

class CyInstallerUpdate {
public:
    explicit CyInstallerUpdate(const std::filesystem::path& install_root);
    ~CyInstallerUpdate();
    bool startup();
    void after_startup();
    void check();
    void poll();
    void show_update();
    bool busy() const;
    bool available() const { return available_; }
    const std::string& message() const { return message_; }
    const std::string& error() const { return error_; }

private:
    struct Result {
        int code;
        cymcp::Json event;
    };
    Result run(const char* command, bool automatic = false) const;
    void launch_window(bool rollback);
    void start_check(bool automatic);

    std::filesystem::path engine_;
    cymcp::Cancellation cancellation_;
    std::future<Result> check_;
    std::string message_, error_;
    bool installed_ = false;
    bool available_ = false;
    void* window_process_ = nullptr;
};

} // namespace meshshade
