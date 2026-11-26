// SPDX-License-Identifier: GPL-3.0-or-later
#include <cymcp/mcp.hpp>
#include <iostream>

int main(int argc, char** argv) {
    if (argc != 2) return 2;
    const auto result = cymcp::probe_local_mcp(argv[1], {}, std::chrono::seconds(3));
    const char* status = "unverified";
    if (result.status == cymcp::LocalMcpStatus::active) status = "active";
    if (result.status == cymcp::LocalMcpStatus::authentication_required) status = "authentication_required";
    std::cout << cymcp::Json{{"name", result.name}, {"version", result.version},
        {"status", status}, {"advertised", result.advertised}}.dump() << '\n';
}
