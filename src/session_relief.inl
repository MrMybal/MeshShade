// SPDX-License-Identifier: GPL-3.0-or-later
// Included from session.cpp. Shaderixel describes a material in .sxmat.json and a decal in .sxdecal.json.
// Its parallax scale and the MeshShade depth are the same amplitude in UV units. Shaderixel centres the relief
// on middle grey, MeshShade starts at white, so the relief keeps its size and sits lower by half of it.
const Json pom_steps{{"type","integer"},{"minimum",1},{"maximum",128}};
const Json pom_fields{{"depth",numeric(0,.25f)},{"min_steps",pom_steps},{"max_steps",pom_steps}};
void set_parallax(Material& mat,const Json& data) {
    auto& p=mat.parallax;
    p.depth=data.value("depth",p.depth);
    p.min_steps=data.value("min_steps",p.min_steps);
    p.max_steps=data.value("max_steps",p.max_steps);
    if (p.min_steps>p.max_steps) throw Error("Parallax","Minimum steps exceed maximum steps");
    if (p.depth>0 && (!mat.texture_files || !mat.texture_files->contains("height")))
        throw Error("Parallax","Load a linear height PNG for this material slot");
}

// Primitives carry a layout without claiming one that was authored.
bool has_uv(const Mesh& mesh) {
    return mesh.uv_present || std::ranges::any_of(mesh.vertices, [](const Vertex& v) { return v.uv != glm::vec2(0); });
}

struct SurfaceProfile {
    std::filesystem::path file;
    Json maps = Json::object();
    Json parallax;      // Null when the profile has no active relief.
    Json warnings = Json::array();
};

bool profile_name_matches(const std::filesystem::path& path) {
    const auto name = cymcp::path_utf8(path.filename());
    return name.ends_with(".sxmat.json") || name.ends_with(".sxdecal.json");
}

// Relief settings of a Shaderixel profile, limited to the range of MeshShade.
Json profile_relief(const Json& profile, bool height, Json& warnings) {
    if (!profile.contains("pom") || !profile.at("pom").is_object()) return nullptr;
    const auto& pom = profile.at("pom");
    if (!pom.value("enabled", false)) return nullptr;
    if (!height) {
        warnings.push_back("The profile enables parallax without a height map. Shaderixel reads the relief from a channel. "
                           "Bake a linear height map, then use material.parallax");
        return nullptr;
    }
    const float scale = number(pom.value("scale", Json(0)), 0, 1000);
    const float depth = std::min(scale, .25f);
    if (depth < scale) warnings.push_back("Parallax scale " + std::to_string(scale) + " is above the limit of 0.25 and was reduced");
    const int low = std::clamp(static_cast<int>(number(pom.value("minSteps", Json(8)), 0, 100000)), 1, 128);
    const int high = std::clamp(static_cast<int>(number(pom.value("maxSteps", Json(32)), 0, 100000)), low, 128);
    if (depth <= 0) return nullptr;
    return {{"depth", depth}, {"min_steps", low}, {"max_steps", high}};
}

std::optional<SurfaceProfile> read_surface_profile(const std::filesystem::path& path, const Json& profile) {
    const auto format = profile.value("format", "");
    SurfaceProfile result;
    result.file = path;
    const auto locate = [&](const Json& file) {
        return cymcp::path_utf8((path.parent_path() / path_of(file)).lexically_normal());
    };
    if (format == "shaderixel-material") {
        static const std::map<std::string, const char*> roles{{"BaseColor", "base_color"}, {"Normal", "normal"}, {"ORM", "orm"},
            {"OcclusionRoughnessMetallic", "orm"}, {"Emissive", "emissive"}, {"Height", "height"}, {"MeshMaps", "mesh_maps"}};
        for (const auto& texture : profile.value("textures", Json::array())) {
            const auto role = texture.value("role", texture.value("parameter", ""));
            if (const auto known = roles.find(role); known != roles.end()) result.maps[known->second] = locate(texture.at("file"));
            else result.warnings.push_back("The " + (role.empty() ? std::string("unnamed") : role) + " map has no MeshShade channel and was left out");
        }
        const Json material = profile.value("material", Json::object());
        if (result.maps.contains("normal"))
            result.maps["directx_normal"] = profile.value("normalConvention", material.value("normalConvention", "DirectX")) == "DirectX";
    } else if (format == "Shaderixel.Decal.1" || format == "MeshShade.Decal.1") {
        for (const auto& [channel, value] : profile.at("maps").items()) {
            if (channel == "directx_normal") result.maps[channel] = value;
            else if (std::ranges::find(TextureSet::names, channel) != TextureSet::names.end() && value.is_string()) result.maps[channel] = locate(value);
            else result.warnings.push_back("The " + channel + " map has no MeshShade channel and was left out");
        }
    } else return {};
    const bool height = result.maps.contains("height");
    if (profile.contains("parallax") && height) result.parallax = profile.at("parallax");
    else result.parallax = profile_relief(profile, height, result.warnings);
    return result;
}

// Profiles written next to a texture, or under a chosen folder. Unreadable files are not profiles.
class SurfaceProfiles {
    std::map<std::filesystem::path, std::vector<SurfaceProfile>> folders_;
    std::map<std::string, std::string> digests_;
    std::vector<SurfaceProfile> library_;

    static void load(const std::filesystem::path& file, std::vector<SurfaceProfile>& list) {
        if (!profile_name_matches(file)) return;
        try {
            if (auto profile = read_surface_profile(file, read_json(file, 1024 * 1024))) list.push_back(std::move(*profile));
        } catch (const std::exception&) {}
    }
    const std::string& digest(const std::string& file) {
        const auto [entry, added] = digests_.try_emplace(file);
        if (added) try { entry->second = cymcp::sha256_file(path_of(file)); } catch (const std::exception&) {}
        return entry->second;
    }
    static const SurfaceProfile* match(const std::vector<SurfaceProfile>& list, const Json& files, const auto& same) {
        for (const auto* channel : {"base_color", "normal"}) {
            if (!files.contains(channel) || !files.at(channel).is_string()) continue;
            for (const auto& profile : list)
                if (profile.maps.contains(channel) && same(profile.maps.at(channel).template get<std::string>(), files.at(channel).template get<std::string>()))
                    return &profile;
        }
        return nullptr;
    }

public:
    void add_folder(const std::filesystem::path& folder, const cymcp::Cancellation& cancellation) {
        if (!std::filesystem::is_directory(folder)) throw Error("ReadError", "Folder not found: " + cymcp::path_utf8(folder));
        std::size_t visited = 0;
        for (const auto& entry : std::filesystem::recursive_directory_iterator(folder, std::filesystem::directory_options::skip_permission_denied)) {
            if (++visited % 256 == 0) cancellation.check();
            if (visited > 1000000) throw Error("TooManyFiles", "Choose a folder closer to the Shaderixel profiles");
            if (entry.is_regular_file()) load(entry.path(), library_);
        }
    }
    std::size_t library_size() const { return library_.size(); }

    const SurfaceProfile* find(const Json& files) {
        const auto* reference = files.contains("base_color") ? "base_color" : files.contains("normal") ? "normal" : nullptr;
        if (!reference || !files.at(reference).is_string()) return nullptr;
        const auto folder = path_of(files.at(reference)).parent_path();
        const auto [entry, added] = folders_.try_emplace(folder);
        std::error_code ignored;
        if (added) for (const auto& file : std::filesystem::directory_iterator(folder, ignored))
            if (file.is_regular_file()) load(file.path(), entry->second);
        const auto same_name = [](const std::string& a, const std::string& b) { return path_of(a).filename() == path_of(b).filename(); };
        if (const auto* found = match(entry->second, files, same_name)) return found;
        // A project can store its images under their digest.
        const auto same_content = [this](const std::string& a, const std::string& b) {
            const auto& first = digest(a);
            return !first.empty() && first == digest(b);
        };
        return match(library_, files, same_content);
    }
};
