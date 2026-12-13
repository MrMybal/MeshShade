// SPDX-License-Identifier: GPL-3.0-or-later
#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>

namespace {
int run(const std::vector<std::filesystem::path>& args, const std::filesystem::path& expected_model) {
    const auto argument = [&](const char* flag) -> std::filesystem::path {
        const auto found = std::find(args.begin(), args.end(), std::filesystem::path(flag));
        return found != args.end() && found + 1 != args.end() ? *(found + 1) : std::filesystem::path{};
    };
    const auto model = argument("--model");
    if (model.empty() || !std::filesystem::equivalent(model, expected_model) ||
        model.lexically_normal() != expected_model.lexically_normal()) return 2;
    std::ifstream weights(model, std::ios::binary);
    char magic[4]{};
    if (!weights.read(magic, sizeof(magic)) || std::string(magic, sizeof(magic)) != "GGUF") return 3;
    std::ifstream prompt(argument("--file"));
    std::string line, text;
    while (std::getline(prompt, line)) text += line;
    if (text.find("Design a pedestal.") == std::string::npos) return 4;
    std::ifstream schema(argument("--json-schema-file"));
    if (!std::getline(schema, line) || line.find("\"objects\"") == std::string::npos) return 5;
    std::cout << R"({"objects":[{"type":"box","name":"Pedestal","dimensions":[2,2,1],"position":[0,0,0.5]}]})"
              << " [end of text]\n";
    return 0;
}
}

#ifdef _WIN32
int wmain(int argc, wchar_t** argv) {
    const auto* expected = _wgetenv(L"MESHSHADE_TEST_SHARED_MODEL");
#else
int main(int argc, char** argv) {
    const auto* expected = std::getenv("MESHSHADE_TEST_SHARED_MODEL");
#endif
    return expected ? run(std::vector<std::filesystem::path>(argv + 1, argv + argc), expected) : 1;
}
