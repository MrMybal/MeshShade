// SPDX-License-Identifier: GPL-3.0-or-later
const Json morph_name_schema{{"type", "string"}, {"minLength", 1}, {"maxLength", 128}};

const Json morph_category_schema{{"enum", morph_categories}};

Json describe_morphs(const Object& object, bool full, BinaryWriter* file) {
    if (file) return pack(*file, [&] { write_morphs(*file, *object.mesh, object.morphs, MorphNormals::exact, {}); });
    auto targets = Json::array();
    for (const auto& morph : object.morphs) {
        Json info{{"name", morph.name}, {"category", morph.category}, {"weight", morph.weight}, {"count", morph.deltas->size()}};
        if (full) {
            auto& deltas = info["deltas"] = Json::array();
            deltas.get_ref<Json::array_t&>().reserve(morph.deltas->size());
            for (const auto& d : *morph.deltas)
                deltas.push_back({d.vertex, array(d.position), array(d.normal)});
        }
        targets.push_back(std::move(info));
    }
    return targets;
}

void check_zone(const Zone& zone, std::size_t vertices) {
    const auto& values = *zone.values;
    if (std::ranges::adjacent_find(values, [](const auto& a, const auto& b) { return a.vertex >= b.vertex; }) != values.end() ||
        (!values.empty() && values.back().vertex >= vertices) ||
        !std::ranges::all_of(values, [](const auto& v) { return v.value > 0 && v.value <= 1; }))
        throw Error("Zone", "Expected sorted vertices of this mesh with values up to one");
}

// Put targets on an object. One of the same name is replaced and keeps its place.
void store_morph(Object& object, MorphTarget morph) {
    cymcp::validate(morph.name, morph_name_schema);
    cymcp::validate(morph.category, morph_category_schema);
    const auto it = std::ranges::find(object.morphs, morph.name, &MorphTarget::name);
    if (it == object.morphs.end()) object.morphs.push_back(std::move(morph));
    else *it = std::move(morph);
}

void read_morphs(Object& object, const Json& entry, BinaryReader* file) {
    if (!entry.contains("morphs")) return;
    const auto& targets = entry.at("morphs");
    const bool packed = is_packed(targets);
    if ((!packed && !targets.is_array()) || object.instance_of || object.design || object.decal)
        throw Error("Morph", "Expected an independent mesh with a list of targets");
    if (packed) for (auto& morph : read_morphs(unpack(targets, file), *object.mesh, {})) {
        if (std::ranges::find(object.morphs, morph.name, &MorphTarget::name) != object.morphs.end())
            throw Error("Morph", "Duplicate target name");
        store_morph(object, std::move(morph));
    } else for (const auto& item : targets) {
        cymcp::validate(item.at("name"), morph_name_schema);
        auto name = item.at("name").get<std::string>();
        if (std::ranges::find(object.morphs, name, &MorphTarget::name) != object.morphs.end())
            throw Error("Morph", "Duplicate target name");
        const auto& rows = item.at("deltas");
        if (!rows.is_array() || rows.size() > object.mesh->vertices.size())
            throw Error("Morph", "Invalid delta count");
        auto data = std::make_shared<std::vector<MorphDelta>>();
        data->reserve(rows.size());
        for (const auto& row : rows) {
            if (!row.is_array() || row.size() != 3 || !row[0].is_number_integer() ||
                row[0].get<std::uint64_t>() >= object.mesh->vertices.size())
                throw Error("Morph", "Invalid sparse delta");
            const auto i = row[0].get<std::uint32_t>();
            if (!data->empty() && data->back().vertex >= i) throw Error("Morph", "Expected sorted unique indices");
            data->push_back({i, vector(row[1], -200000, 200000), vector(row[2], -2, 2)});
        }
        auto category = item.value("category", "AnatomicalSlider");
        cymcp::validate(category, morph_category_schema);
        object.morphs.push_back({std::move(name), number(item.at("weight"), -100, 100), std::move(data), std::move(category)});
    }
    object.morph_edit = entry.value("morph_edit", "");
    if (!object.morph_edit.empty() && std::ranges::find(object.morphs, object.morph_edit, &MorphTarget::name) == object.morphs.end())
        throw Error("Morph", "Missing edit target");
}

Json describe_zones(const Object& object, bool full, BinaryWriter* file = nullptr) {
    if (file) return pack(*file, [&] { write_zones(*file, object.zones); });
    auto zones = Json::array();
    for (const auto& zone : object.zones) {
        Json info{{"name", zone.name}};
        if (full) {
            auto &vertices = info["vertices"] = Json::array(), &values = info["values"] = Json::array();
            for (const auto& v : *zone.values) {
                vertices.push_back(v.vertex);
                values.push_back(v.value);
            }
        } else info["count"] = zone.values->size();
        zones.push_back(std::move(info));
    }
    return zones;
}

void read_zones(Object& object, const Json& entry, BinaryReader* file = nullptr) {
    if (!entry.contains("zones")) return;
    const auto& zones = entry.at("zones");
    const bool packed = is_packed(zones);
    if ((!packed && !zones.is_array()) || zones.size() > max_zones || object.instance_of || object.design || object.decal)
        throw Error("Zone", "Expected an independent mesh with a list of zones");
    if (packed) for (auto& zone : read_zones(unpack(zones, file), object.mesh->vertices.size())) {
        cymcp::validate(zone.name, morph_name_schema);
        if (std::ranges::find(object.zones, zone.name, &Zone::name) != object.zones.end())
            throw Error("Zone", "Duplicate zone name");
        object.zones.push_back(std::move(zone));
    } else
    for (const auto& item : zones) {
        cymcp::validate(item.at("name"), morph_name_schema);
        auto name = item.at("name").get<std::string>();
        if (std::ranges::find(object.zones, name, &Zone::name) != object.zones.end())
            throw Error("Zone", "Duplicate zone name");
        const auto &vertices = item.at("vertices"), &weights = item.at("values");
        if (!vertices.is_array() || !weights.is_array() || vertices.size() != weights.size())
            throw Error("Zone", "Expected one value per vertex");
        auto values = std::make_shared<std::vector<ZoneValue>>();
        values->reserve(vertices.size());
        for (std::size_t i = 0; i < vertices.size(); ++i) {
            if (!vertices[i].is_number_integer() || vertices[i].get<std::uint64_t>() >= object.mesh->vertices.size())
                throw Error("Zone", "Vertex out of range");
            values->push_back({vertices[i].get<std::uint32_t>(), number(weights[i], 0, 1)});
        }
        object.zones.push_back({std::move(name), std::move(values)});
        check_zone(object.zones.back(), object.mesh->vertices.size());
    }
}

const Zone& find_zone(const Object& object, const Json& name) {
    const auto it = std::ranges::find(object.zones, name.get_ref<const std::string&>(), &Zone::name);
    if (it == object.zones.end()) throw Error("Zone", "Unknown zone. Use mesh.zone.list");
    return *it;
}

void store_zone(Object& object, Zone zone) {
    if (const auto it = std::ranges::find(object.zones, zone.name, &Zone::name); it != object.zones.end()) {
        *it = std::move(zone);
        return;
    }
    if (object.zones.size() == max_zones) throw Error("Zone", "Too many zones on one object");
    object.zones.push_back(std::move(zone));
}

MeshBounds zone_bounds(const Mesh& mesh, const Zone& zone) {
    MeshBounds box{vec3(std::numeric_limits<float>::max()), vec3(std::numeric_limits<float>::lowest())};
    for (const auto& v : *zone.values) {
        box.low = glm::min(box.low, mesh.vertices[v.vertex].position);
        box.high = glm::max(box.high, mesh.vertices[v.vertex].position);
    }
    return zone.values->empty() ? MeshBounds{vec3(0), vec3(0)} : box;
}

Json describe_zone(const Mesh& mesh, const Zone& zone) {
    const auto box = zone_bounds(mesh, zone);
    return {{"name", zone.name}, {"count", zone.values->size()}, {"min", array(box.low)}, {"max", array(box.high)},
            {"soft_edge", std::ranges::any_of(*zone.values, [](const auto& v) { return v.value < 1; })}};
}

// A project stores a primitive by its dimensions. An edited one must keep its own vertices.
void keep_edited_mesh(Object& object) {
    if (is_primitive(object.source)) object.source = "mesh";
}

const std::shared_ptr<const Mesh>& sculpt_source(const Object& object) {
    return object.morph_edit.empty() ? object.mesh : morphed_mesh(object);
}

void sculpt_target(Object& object, std::shared_ptr<const Mesh> edited) {
    if (object.morph_edit.empty()) {
        apply_sculpt_edit(object, std::move(edited));
        return;
    }
    auto& target = *std::ranges::find(object.morphs, object.morph_edit, &MorphTarget::name);
    if (!same_topology(*object.mesh, *edited)) throw Error("MorphTopology", "A morph cannot change topology");
    target.deltas = extract_delta(*object.mesh, *edited, target.name).deltas;
}
