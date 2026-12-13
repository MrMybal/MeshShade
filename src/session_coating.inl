// SPDX-License-Identifier: GPL-3.0-or-later
// Included in session.cpp. This adapter reads data, never shader source or executable effects.
constexpr std::array coating_maps{"Patina", "Deposit", "DetailNormal"};

Json coating_parameters(const Material& mat) {
    const auto& c = *mat.coating;
    Json values{{"Paint", array(mat.color)}, {"Alloy", array(c.alloy)}, {"Oxide", array(c.oxide)},
                {"Metallic", mat.metallic}, {"Roughness", mat.roughness}};
    values["VertexWear"] = c.vertex_wear;
    for (std::size_t i = 0; i < c.values.size(); ++i) values[Coating::controls[i].name] = c.values[i];
    return values;
}

void apply_coating(Material& mat, const Json& spec) {
    auto c = mat.coating ? std::make_shared<Coating>(*mat.coating) : std::make_shared<Coating>();
    c->parent = spec.value("parent", c->parent);
    if (!c->parent.starts_with("/Game/") || c->parent.size() > 255 || c->parent.ends_with('/') ||
        c->parent.find_first_not_of("/_abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789") != std::string::npos)
        throw Error("InvalidMaterial", "Choose a parent asset path such as /Game/Materials/M_Coating");
    const auto values = spec.value("parameters", Json::object());
    if (!values.is_object()) throw Error("InvalidMaterial", "Expected named coating parameters");
    for (const auto& [key, value] : values.items()) {
        if (key == "VertexWear") c->vertex_wear = number(value, 0, 1);
        else if (key == "Paint") mat.color = vector(value, 0, 1);
        else if (key == "Alloy") c->alloy = vector(value, 0, 1);
        else if (key == "Oxide") c->oxide = vector(value, 0, 1);
        else if (key == "Metallic") mat.metallic = number(value, 0, 1);
        else if (key == "Roughness") mat.roughness = number(value, 0, 1);
        else {
            const auto it = std::ranges::find_if(Coating::controls, [&](auto field) { return key == field.name; });
            if (it == std::end(Coating::controls)) throw Error("InvalidMaterial", "Unknown coating parameter " + key);
            c->values[it - std::begin(Coating::controls)] = number(value, 0, it->maximum);
        }
    }
    mat.coating = std::move(c);
}

void refresh_wear(Object& object) {
    const auto enabled = [](const Material& mat) { return mat.coating && mat.coating->vertex_wear > 0; };
    if (!enabled(object.material) && !std::ranges::any_of(object.extra_materials, enabled)) {
        object.wear_mesh.reset();
        object.wear_source.reset();
        return;
    }
    const auto& mesh = effective_mesh(object);
    if (object.wear_mesh && object.wear_source.lock() == mesh) return;
    object.wear_mesh = std::make_shared<Mesh>(edge_wear_mesh(*mesh, !object.rig));
    object.wear_source = mesh;
}

Json sxl_parameters(const std::filesystem::path& path) {
    std::ifstream input(path, std::ios::binary);
    std::array<unsigned char, 16> header{};
    if (!input.read(reinterpret_cast<char*>(header.data()), header.size()) ||
        std::string_view(reinterpret_cast<char*>(header.data()), 8) != std::string_view("SXL1\x02\0\0\0", 8))
        throw Error("InvalidMaterial", "Expected a Shaderixel SXL1 version 2 file");
    std::uint64_t size = 0;
    for (int i = 15; i >= 8; --i) size = (size << 8) | header[i];
    constexpr std::size_t limit = 16 * 1024 * 1024;
    if (!size || size > limit) throw Error("InvalidMaterial", "Invalid SXL metadata size");
    std::string text(static_cast<std::size_t>(size), '\0');
    if (!input.read(text.data(), static_cast<std::streamsize>(size)))
        throw Error("InvalidMaterial", "Incomplete SXL metadata");
    const auto doc = cymcp::parse_json(text, limit);
    Json values = Json::object();
    for (const auto& node : doc.at("graph").at("nodes")) {
        if (!node.contains("effect") || !node.at("effect").is_object()) continue;
        const auto& effect = node.at("effect");
        if (!effect.value("enabled", false) || effect.value("graph", "").empty()) continue;
        const auto graph = cymcp::parse_json(effect.at("graph").get_ref<const std::string&>(), limit);
        const auto& params = effect.at("params");
        std::size_t index = 0;
        for (const auto& item : graph.at("nodes")) {
            const auto& op = item.at("op");
            if (op != "param" && op != "paramcolor") continue;
            const auto name = item.at("name").get<std::string>();
            const auto& v = params.at(index++);
            if (values.contains(name) || !v.is_array() || v.size() != 4)
                throw Error("InvalidMaterial", "Ambiguous Shaderixel parameter " + name);
            if (op == "param") values[name] = v[0];
            else values[name] = Json::array({v[0], v[1], v[2]});
        }
        if (index != params.size()) throw Error("InvalidMaterial", "SXL parameter count does not match the graph");
    }
    for (const auto key : {"Tile", "MacroScale", "Wear", "Scuffs", "Dust", "Runoff", "Paint", "Alloy", "Oxide"})
        if (!values.contains(key)) throw Error("InvalidMaterial", std::string("Expected a coating SXL with ") + key);
    return values;
}

Json coating_files(const std::filesystem::path& path, const Json& spec) {
    auto maps = spec.value("textures", Json::object());
    if (maps.empty()) {
        auto stem = cymcp::path_utf8(path.stem());
        if (stem.ends_with("_Patina")) stem.resize(stem.size() - 7);
        const auto here = path.parent_path();
        for (const auto& dir : {here, here / "Textures", here.parent_path() / "Textures"}) {
            const auto prefix = "T_" + stem + "_";
            if (!std::filesystem::is_regular_file(dir / path_of(prefix + "Patina.png"))) continue;
            for (const auto key : coating_maps) {
                auto suffix = std::string_view(key) == "DetailNormal" ? "Detail_N" : key;
                maps[key] = cymcp::path_utf8(dir / path_of(prefix + suffix + ".png"));
            }
            break;
        }
    }
    Json files = Json::object();
    for (const auto key : coating_maps) {
        if (!maps.contains(key)) throw Error("TextureRead", std::string("Missing shared PNG map ") + key +
            ". Use T_<name>_Patina.png, T_<name>_Deposit.png and T_<name>_Detail_N.png in Textures.");
        files[key] = cymcp::path_utf8((path.parent_path() / path_of(maps.at(key))).lexically_normal());
    }
    return files;
}

std::string texture_reference(const Json& value, const std::filesystem::path& output) {
    const auto file = path_of(value);
    const auto rel = file.lexically_relative(output.parent_path());
    const auto wire = (rel.empty() ? file : rel).generic_u8string();
    return {wire.begin(), wire.end()};
}

ShaderixelLink::Files source_stamps(const std::filesystem::path& source, const Json& maps) {
    ShaderixelLink::Files files;
    const auto stamp = [](const std::filesystem::path& path) {
        return ShaderixelLink::Stamp{std::filesystem::last_write_time(path), std::filesystem::file_size(path)};
    };
    files[0] = stamp(source);
    for (std::size_t i = 0; i < coating_maps.size(); ++i)
        files[i + 1] = stamp(path_of(maps.at(coating_maps[i])));
    return files;
}

Json export_instances(const Scene& scene, const std::filesystem::path& output, bool live = false) {
    if (output.extension() != ".json") throw Error("InvalidPath", "Choose a JSON file for the instance manifest");
    Json textures = Json::array(), instances = Json::array(), slots = Json::array();
    for (const auto& obj : scene.objects) {
        if (!obj.visible) continue;
        for (std::size_t slot = 0; slot < obj.material_count(); ++slot) {
            const auto& mat = obj.material_at(slot);
            if (!mat.coating) continue;
            if (!mat.unpainted_textures) throw Error("TextureRead", "Relink missing coating textures before export");
            Json refs = Json::object();
            for (const auto key : coating_maps) {
                const auto file = path_of(mat.texture_files->at(key));
                if (!std::filesystem::is_regular_file(file)) throw Error("TextureRead", "Missing coating texture");
                const auto name = texture_reference(mat.texture_files->at(key), output);
                auto it = std::ranges::find(textures, Json(name));
                refs[key] = std::distance(textures.begin(), it);
                if (it == textures.end()) textures.push_back(name);
            }
            Json instance{{"parent", mat.coating->parent}, {"parameters", coating_parameters(mat)}, {"textures", refs}};
            // A live edit must never renumber another slot when two finishes stop matching.
            if (live) instance["binding"] = std::to_string(obj.id) + "_" + std::to_string(slot);
            const auto found = live ? instances.end() : std::ranges::find(instances, instance);
            slots.push_back({{"object", obj.name}, {"id", obj.id}, {"slot", slot}, {"name", mat.name},
                             {"copies", obj.array_count}, {"instance", std::distance(instances.begin(), found)}});
            if (found == instances.end()) instances.push_back(std::move(instance));
        }
    }
    if (slots.empty()) throw Error("InvalidMaterial", "No visible Shaderixel coating instances");
    const Json manifest{{"format", "MeshShade.Coatings.1"}, {"textures", textures},
                        {"instances", instances}, {"slots", slots}, {"live", live}};
    if (live && std::filesystem::exists(output)) {
        const auto old = read_json(output, max_scene_bytes);
        if (!old.value("live", false) || old.value("format", "") != "MeshShade.Coatings.1")
            throw Error("InvalidPath", "Choose a separate JSON file for the live Unreal link");
        if (old == manifest) return {{"unchanged", true}};
    }
    write_json(output, manifest, max_scene_bytes);
    return {{"instances", instances.size()}, {"textures", textures.size()}, {"slots", slots.size()}};
}
