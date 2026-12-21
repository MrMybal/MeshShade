// SPDX-License-Identifier: GPL-3.0-or-later
const Json morph_name_schema{{"type", "string"}, {"minLength", 1}, {"maxLength", 128}};

const Json morph_category_schema{{"enum", morph_categories}};

Json describe_morphs(const Object& object, bool full) {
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

void read_morphs(Object& object, const Json& entry) {
    if (!entry.contains("morphs")) return;
    const auto& targets = entry.at("morphs");
    if (!targets.is_array() || object.instance_of || object.design || object.decal)
        throw Error("Morph", "Expected an independent mesh with a list of targets");
    for (const auto& item : targets) {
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
