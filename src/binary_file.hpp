// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <cymcp/core.hpp>
#include <algorithm>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <span>
#include <string>
#include <type_traits>
#include <vector>

namespace meshshade {
// Little-endian records written beside the destination, which is only replaced once they are complete.
class BinaryWriter {
public:
    explicit BinaryWriter(std::filesystem::path path) : path_(std::move(path)), temporary_(path_) {
        temporary_ += "." + cymcp::random_token(16) + ".tmp";
        file_.open(temporary_, std::ios::binary | std::ios::trunc);
        if (!file_) throw cymcp::Error("WriteError", "Could not write " + cymcp::path_utf8(path_));
    }
    ~BinaryWriter() {
        if (temporary_.empty()) return;
        file_.close();
        std::error_code ignored;
        std::filesystem::remove(temporary_, ignored);
    }
    BinaryWriter(const BinaryWriter&) = delete;
    BinaryWriter& operator=(const BinaryWriter&) = delete;

    void bytes(const void* data, std::size_t count) {
        file_.write(static_cast<const char*>(data), static_cast<std::streamsize>(count));
        if (!file_) throw cymcp::Error("WriteError", "Could not write " + cymcp::path_utf8(path_));
        position_ += count;
    }
    template<class Value>
    void value(const Value& data) {
        static_assert(std::is_trivially_copyable_v<Value>);
        bytes(&data, sizeof data);
    }
    void text(std::string_view data) {
        value(static_cast<std::uint32_t>(data.size()));
        bytes(data.data(), data.size());
    }
    // One packed row per item, gathered in blocks so that a mesh is never copied whole.
    template<class Row>
    void rows(std::size_t count, Row row) {
        using Value = std::invoke_result_t<Row, std::size_t>;
        static_assert(std::is_trivially_copyable_v<Value> && sizeof(Value) % 2 == 0);
        std::vector<Value> block(std::min<std::size_t>(count, 65536));
        for (std::size_t begin = 0; begin < count; begin += block.size()) {
            const auto size = std::min(block.size(), count - begin);
            for (std::size_t i = 0; i < size; ++i) block[i] = row(begin + i);
            bytes(block.data(), size * sizeof(Value));
        }
    }
    std::uint64_t position() const { return position_; }
    // Fill a size left at zero, once what follows it is written.
    void close_block(std::uint64_t at) {
        const auto size = position_ - at - sizeof(std::uint64_t);
        file_.seekp(static_cast<std::streamoff>(at));
        file_.write(reinterpret_cast<const char*>(&size), sizeof size);
        file_.seekp(static_cast<std::streamoff>(position_));
    }
    void commit(bool replace = true) {
        file_.close();
        if (!file_) throw cymcp::Error("WriteError", "Could not write " + cymcp::path_utf8(path_));
        if (replace) std::filesystem::rename(temporary_, path_);
        else { // A link fails when another program created the file meanwhile.
            std::filesystem::create_hard_link(temporary_, path_);
            std::filesystem::remove(temporary_);
        }
        temporary_.clear();
    }

private:
    std::filesystem::path path_, temporary_;
    std::ofstream file_;
    std::uint64_t position_{};
};

class BinaryReader {
public:
    explicit BinaryReader(std::filesystem::path path) : path_(std::move(path)), file_(path_, std::ios::binary | std::ios::ate) {
        if (!file_) throw cymcp::Error("ReadError", "Cannot read " + cymcp::path_utf8(path_));
        size_ = static_cast<std::uint64_t>(file_.tellg());
        file_.seekg(0);
    }
    std::uint64_t size() const { return size_; }
    std::uint64_t position() const { return position_; }
    std::uint64_t remaining() const { return size_ - position_; }
    const std::filesystem::path& path() const { return path_; }
    void seek(std::uint64_t position) {
        if (position > size_) fail();
        file_.seekg(static_cast<std::streamoff>(position));
        position_ = position;
    }
    void bytes(void* data, std::uint64_t count) {
        if (count > remaining() || !file_.read(static_cast<char*>(data), static_cast<std::streamsize>(count))) fail();
        position_ += count;
    }
    template<class Value>
    Value value() {
        static_assert(std::is_trivially_copyable_v<Value>);
        Value data;
        bytes(&data, sizeof data);
        return data;
    }
    std::string text(std::size_t limit) {
        const auto count = value<std::uint32_t>();
        if (count > limit) fail();
        std::string data(count, '\0');
        bytes(data.data(), count);
        return data;
    }
    // Check the size before allocating, so that a damaged count cannot exhaust the memory.
    template<class Value>
    std::vector<Value> rows(std::uint64_t count) {
        static_assert(std::is_trivially_copyable_v<Value>);
        if (count > remaining() / sizeof(Value)) fail();
        std::vector<Value> data(static_cast<std::size_t>(count));
        bytes(data.data(), count * sizeof(Value));
        return data;
    }
    [[noreturn]] void fail() const {
        throw cymcp::Error("ReadError", "Damaged or truncated file: " + cymcp::path_utf8(path_));
    }

private:
    std::filesystem::path path_;
    std::ifstream file_;
    std::uint64_t size_{}, position_{};
};
} // namespace meshshade
