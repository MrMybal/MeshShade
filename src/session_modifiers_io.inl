// SPDX-License-Identifier: GPL-3.0-or-later

const Json modifier_id_schema{{"type", "integer"}, {"minimum", 1}, {"maximum", 2147483647}};
const Json modifiers_object_schema{{"type", "object"}};

Json describe_modifier(const Modifier& modifier) {
    return {{"modifier", modifier.id}, {"type", modifier.type}, {"enabled", modifier.enabled},
            {"parameters", modifier.parameters}};
}

Json describe_modifier_stack(const Object& object) {
    auto entries = Json::array();
    if (object.modifiers) for (const auto& modifier : *object.modifiers)
        entries.push_back(describe_modifier(modifier));
    return entries;
}

std::shared_ptr<const std::vector<Modifier>> read_modifier_stack(const Json& data) {
    if (!data.is_array() || data.size() > modifier_limit)
        throw Error("ModifierLimit", "Invalid modifier stack");
    if (data.empty()) return {};
    auto stack = std::make_shared<std::vector<Modifier>>();
    stack->reserve(data.size());
    for (const auto& entry : data) {
        const auto& id = entry.at("modifier");
        cymcp::validate(id, modifier_id_schema);
        auto& added = stack->emplace_back();
        added.id = id.get<std::uint32_t>();
        added.type = entry.at("type").get<std::string>();
        added.enabled = entry.value("enabled", true);
        added.parameters = modifier_parameters(added.type, entry.value("parameters", empty));
        if (std::ranges::count(*stack, added.id, &Modifier::id) != 1)
            throw Error("ModifierId", "Duplicate modifier ID");
    }
    return stack;
}

void refresh_modifiers(Object& object, const Object* old = nullptr) {
    if (!old || old->mesh != object.mesh || old->morphs != object.morphs || old->morph_edit != object.morph_edit) {
        object.morph_mesh.reset();
        if (!object.morph_edit.empty() || std::ranges::any_of(object.morphs, [](const auto& m) { return m.weight != 0; }))
            object.morph_mesh = std::make_shared<Mesh>(apply_morphs(*object.mesh, object.morphs, object.morph_edit));
    }
    const auto& input = morphed_mesh(object);
    if (old && morphed_mesh(*old) == input && old->modifiers == object.modifiers) {
        object.modifier_mesh = old->modifier_mesh;
    } else if (object.modifiers) {
        auto mesh = evaluate_modifiers(input, *object.modifiers);
        object.modifier_mesh = mesh != input ? std::move(mesh) : nullptr;
    } else object.modifier_mesh.reset();
    if (old && old->modifier_mesh == object.modifier_mesh && old->rig == object.rig) {
        object.modifier_rig = old->modifier_rig;
        return;
    }
    object.modifier_rig.reset();
    if (!object.modifier_mesh || !object.rig || !object.rig->skin) return;
    if (object.mesh->vertices.size() == object.modifier_mesh->vertices.size() &&
        object.mesh->indices == object.modifier_mesh->indices) return;
    auto evaluated = std::make_shared<Rig>(*object.rig);
    const auto same_name = [](const Bone& a, const Bone& b) { return a.id == b.id && a.name == b.name; };
    if (old && old->rig && old->modifier_rig && old->rig->skin == object.rig->skin &&
        old->modifier_mesh == object.modifier_mesh && old->mesh == object.mesh &&
        std::ranges::equal(old->rig->bones, object.rig->bones, same_name))
        evaluated->skin = old->modifier_rig->skin;
    else if (std::ranges::any_of(*object.modifiers, [](const Modifier& m) {
        return m.enabled && (m.type == "mirror" || m.type == "array" || m.type == "radial_array");
    })) {
        // The nearest rest point of a copy belongs to an unrelated body part.
        std::vector<glm::vec4> origins;
        evaluate_modifiers(input, *object.modifiers, &origins);
        evaluated->skin = std::make_shared<std::vector<SkinWeights>>(transfer_skin_copies(*input, origins, *object.rig));
    }
    else evaluated->skin = std::make_shared<std::vector<SkinWeights>>(
        transfer_skin(*input, *object.modifier_mesh, *object.rig->skin, {object.rig->max_influences}));
    object.modifier_rig = std::move(evaluated);
}
