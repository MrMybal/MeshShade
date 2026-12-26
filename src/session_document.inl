// SPDX-License-Identifier: GPL-3.0-or-later
// A project is one JSON document. Past a size, its arrays go to a binary file in the .assets folder beside it.
constexpr std::uint64_t binary_threshold = 16ull << 20;
constexpr std::array<char, 8> array_magic{'M', 'S', 'A', 'R', 'R', 'A', 'Y', '1'};

// Rough size of what the binary file would hold.
std::uint64_t array_bytes(const Scene& scene) {
    std::uint64_t total = 0;
    const auto count = [&](const Mesh& mesh) { total += mesh.vertices.size() * 24 + mesh.indices.size() * 4; };
    for (const auto& object : scene.objects) {
        if (object.instance_of) continue;
        if (!object.sculpt_levels.empty()) for (const auto& mesh : object.sculpt_levels) count(*mesh);
        else if (object.source == "mesh" || object.source == "cad" || object.source == "bim") count(*object.mesh);
        for (const auto& morph : object.morphs) total += morph.deltas->size() * sizeof(MorphDelta);
        for (const auto& zone : object.zones) total += zone.values->size() * sizeof(ZoneValue);
        if (object.rig && object.rig->skin) total += object.rig->skin->size() * 4 * sizeof(Influence);
    }
    return total;
}

bool is_array_file(const std::filesystem::path& path) {
    if (!cymcp::path_utf8(path.filename()).starts_with("geometry-") || path.extension() != ".bin") return false;
    std::array<char, 8> magic{};
    std::ifstream file(path, std::ios::binary);
    return file.read(magic.data(), magic.size()) && magic == array_magic;
}

class ProjectArrays {
public:
    ProjectArrays(std::filesystem::path document, bool binary) : document_(std::move(document)), folder_(document_) {
        folder_.replace_extension(".assets");
        if (!binary) return;
        std::filesystem::create_directories(folder_);
        // A new name each time, so that the saved project stays readable until its document is replaced.
        path_ = folder_ / ("geometry-" + cymcp::random_token(16) + ".bin");
        file_.emplace(path_);
        file_->value(array_magic);
    }
    BinaryWriter* file() { return file_ ? &*file_ : nullptr; }

    void save(Json& document) {
        if (!file_) write_json(document_, document, max_scene_bytes);
        else {
            // Sorted keys keep this entry near the start of the document, where discard_unused looks for it.
            document["arrays"] = {{"file", cymcp::path_utf8(folder_.filename()) + "/" + cymcp::path_utf8(path_.filename())},
                                  {"bytes", file_->position()}};
            file_->commit();
            try { write_json(document_, document, max_scene_bytes); }
            catch (...) {
                std::error_code ignored;
                std::filesystem::remove(path_, ignored);
                throw;
            }
        }
        discard_unused();
    }

private:
    // The start of a document, where its array file is named.
    static std::string head(const std::filesystem::path& path) {
        std::string text(4096, '\0');
        std::ifstream file(path, std::ios::binary);
        file.read(text.data(), static_cast<std::streamsize>(text.size()));
        text.resize(static_cast<std::size_t>(file.gcount()));
        return text;
    }

    // Scene.json, Scene.meshshade and their copies share one .assets folder, so a file one of them names must stay.
    // A project may have any extension.
    void discard_unused() const {
        std::error_code error;
        std::vector<std::filesystem::path> old;
        for (const auto& entry : std::filesystem::directory_iterator(folder_, error))
            if (entry.path() != path_ && is_array_file(entry.path())) old.push_back(entry.path());
        if (old.empty()) return;
        for (const auto& entry : std::filesystem::directory_iterator(document_.parent_path(), error)) {
            if (entry.path() == document_ || !entry.is_regular_file(error)) continue;
            const auto text = head(entry.path());
            if (text.empty() && entry.file_size(error)) return;
            std::erase_if(old, [&](const auto& path) { return text.find(cymcp::path_utf8(path.filename())) != std::string::npos; });
        }
        if (error) return;
        for (const auto& path : old) std::filesystem::remove(path, error);
    }

    std::filesystem::path document_, folder_, path_;
    std::optional<BinaryWriter> file_;
};

std::unique_ptr<BinaryReader> open_arrays(const Json& document, const std::filesystem::path& path) {
    if (!document.contains("arrays")) return {};
    const auto& arrays = document.at("arrays");
    const auto source = path.parent_path() / path_of(arrays.at("file"));
    if (!std::filesystem::is_regular_file(source))
        throw Error("ReadError", "This project needs " + cymcp::path_utf8(source) + ". Keep its .assets folder beside it");
    auto file = std::make_unique<BinaryReader>(source);
    if (file->size() != arrays.at("bytes") || file->value<std::array<char, 8>>() != array_magic) file->fail();
    return file;
}
