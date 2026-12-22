// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cymcp/core.hpp>
#include <filesystem>
#include <memory>
#include <ostream>
#include <span>
#include <streambuf>
#include <string>
#include <string_view>
#include <vector>

namespace meshshade {

// Tool subsets for clients that pay for every advertised schema. "full" advertises every tool.
std::span<const std::string_view> tool_profile_names();
// The result forwards to source, which must outlive it. tools.find and tools.invoke still reach every tool.
std::unique_ptr<cymcp::Registry> make_tool_profile(const cymcp::Registry& source, std::string_view name);

// Move image.data of a tools/call response from its JSON result into an MCP image block.
cymcp::Json present_images(cymcp::Json response);

// Line filter applying present_images to a newline-delimited MCP stream.
class ImageMessageStream : public std::ostream {
    class Buffer : public std::streambuf {
    public:
        explicit Buffer(std::ostream& target) : out_(target) {}
    protected:
        int_type overflow(int_type value) override;
        std::streamsize xsputn(const char* data, std::streamsize count) override;
        int sync() override;
    private:
        void forward();
        std::ostream& out_;
        std::string line_;
    } buffer_;
public:
    explicit ImageMessageStream(std::ostream& target) : std::ostream(nullptr), buffer_(target) { rdbuf(&buffer_); }
};

// {mime, data, width, height}, reduced to max_side and encoded as PNG, or as JPEG when smaller by far.
cymcp::Json inline_image(const std::filesystem::path& png, int max_side);

struct SheetCell { std::filesystem::path image; std::string label; };
// Tile equally sized PNG files, in reading order, with a label in each corner.
void write_sheet(const std::filesystem::path& path, std::span<const SheetCell> cells, int columns);

} // namespace meshshade
