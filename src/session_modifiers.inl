// SPDX-License-Identifier: GPL-3.0-or-later

void Session::register_modifiers() {
    const auto schema = [](Json fields, std::vector<std::string> required) {
        fields["id"] = id_schema;
        required.push_back("id");
        return arguments(std::move(fields), std::move(required));
    };
    tools_.add({"modifier.types", "List native modifier types, defaults and parameter schemas.",
        arguments(empty, {}), modifiers_object_schema, true,
        [](const Json&, const cymcp::CallContext&) {
            auto types = Json::array();
            for (const auto& kind : modifier_kinds())
                types.push_back({{"type", kind.type}, {"label", kind.label}, {"defaults", kind.defaults},
                                 {"parameters", kind.schema}});
            return Json{{"types", std::move(types)}};
        }, {}});
    tools_.add({"modifier.inspect", "Read an object's ordered modifier stack and evaluated mesh counts.",
        schema(empty, {}), modifiers_object_schema, true, [this](const Json& params, const cymcp::CallContext&) {
            const auto scene = snapshot();
            const auto& object = find_object(scene, params);
            return Json{{"id", object.id}, {"stack", describe_modifier_stack(object)}, {"base_triangles", object.mesh->indices.size() / 3},
                        {"triangles", modified_mesh(object)->indices.size() / 3}, {"vertices", modified_mesh(object)->vertices.size()}};
        }, {}});
    const auto edit = [&](const char* name, const char* description, Json fields, std::vector<std::string> required,
                          auto handler) {
        fields["expected_document_stamp"] = {{"type", "integer"}, {"minimum", 0}};
        tools_.add({name, description, schema(std::move(fields), std::move(required)), modifiers_object_schema, false,
            [this, handler](const Json& params, const cymcp::CallContext& context) {
                context.cancellation.check();
                std::lock_guard lock(mutex_);
                if (params.value("expected_document_stamp", scene_.document_stamp) != scene_.document_stamp)
                    throw Error("SceneChanged", "The document changed before the modifier edit");
                auto next = scene_;
                auto& object = find_object(next, params);
                if (object.design) throw Error("ModifierObject", "Bake the design into a mesh before adding modifiers");
                auto result = handler(object, params);
                if (object.modifiers != find_object(scene_, params).modifiers) commit(std::move(next));
                return result;
            }, {}});
    };
    auto types = Json::array();
    for (const auto& kind : modifier_kinds()) types.push_back(kind.type);
    edit("modifier.add", "Append a modifier without changing the base mesh.",
        {{"type", {{"enum", types}}}, {"parameters", modifiers_object_schema}, {"enabled", {{"type", "boolean"}}}},
        {"type"}, [](Object& object, const Json& params) {
            auto stack = object.modifiers ? std::make_shared<std::vector<Modifier>>(*object.modifiers) :
                                           std::make_shared<std::vector<Modifier>>();
            if (stack->size() >= modifier_limit) throw Error("ModifierLimit", "The modifier stack is full");
            const auto last = std::ranges::max_element(*stack, {}, &Modifier::id);
            if (last != stack->end() && last->id >= 2147483647u)
                throw Error("ModifierLimit", "The stack has exhausted its modifier IDs");
            const auto id = last == stack->end() ? 1u : last->id + 1;
            const auto& type = params.at("type").get_ref<const std::string&>();
            stack->push_back({id, type, params.value("enabled", true), modifier_parameters(type, params.value("parameters", empty))});
            auto result = describe_modifier(stack->back());
            object.modifiers = std::move(stack);
            return result;
        });
    const auto find = [](std::vector<Modifier>& stack, const Json& params) {
        const auto it = std::ranges::find(stack, params.at("modifier").get<std::uint32_t>(), &Modifier::id);
        if (it == stack.end()) throw Error("ModifierNotFound", "The selected modifier does not exist");
        return it;
    };
    const auto copy = [](const Object& object) {
        if (!object.modifiers) throw Error("ModifierNotFound", "The object has no modifiers");
        return std::make_shared<std::vector<Modifier>>(*object.modifiers);
    };
    edit("modifier.update", "Change parameters or bypass a modifier while keeping its place in the stack.",
        {{"modifier", modifier_id_schema}, {"parameters", modifiers_object_schema}, {"enabled", {{"type", "boolean"}}}},
        {"modifier"}, [copy, find](Object& object, const Json& params) {
            auto stack = copy(object);
            auto& item = *find(*stack, params);
            const bool enabled = params.value("enabled", item.enabled);
            auto raw = item.parameters;
            if (params.contains("parameters")) raw.update(params.at("parameters"));
            const auto merged = modifier_parameters(item.type, raw);
            if (item.enabled == enabled && item.parameters == merged) return describe_modifier(item);
            item.enabled = enabled;
            item.parameters = merged;
            auto result = describe_modifier(item);
            object.modifiers = std::move(stack);
            return result;
        });
    edit("modifier.move", "Move a modifier to a zero-based position in the stack.",
        {{"modifier", modifier_id_schema}, {"index", {{"type", "integer"}, {"minimum", 0}, {"maximum", modifier_limit - 1}}}},
        {"modifier", "index"}, [copy, find](Object& object, const Json& params) {
            auto stack = copy(object);
            const auto it = find(*stack, params);
            const auto index = params.at("index").get<std::size_t>();
            if (index >= stack->size()) throw Error("ModifierIndex", "The stack position is out of range");
            auto result = describe_modifier(*it);
            result["index"] = index;
            if (index == static_cast<std::size_t>(it - stack->begin())) return result;
            Modifier moved = std::move(*it);
            stack->erase(it);
            stack->insert(stack->begin() + static_cast<std::ptrdiff_t>(index), std::move(moved));
            object.modifiers = std::move(stack);
            return result;
        });
    edit("modifier.remove", "Remove a modifier while keeping the other stages.",
        {{"modifier", modifier_id_schema}}, {"modifier"}, [copy, find](Object& object, const Json& params) {
            auto stack = copy(object);
            const auto it = find(*stack, params);
            auto result = describe_modifier(*it);
            stack->erase(it);
            object.modifiers = stack->empty() ? nullptr : std::move(stack);
            return result;
        });
    const Json layer = arguments({{"modifier", modifier_id_schema}, {"type", {{"enum", types}}},
        {"parameters", modifiers_object_schema}, {"enabled", {{"type", "boolean"}}}}, {"modifier", "type"});
    edit("modifier.set", "Replace or clear the complete modifier stack in one undoable edit.",
        {{"stack", {{"type", "array"}, {"maxItems", modifier_limit}, {"items", layer}}}}, {"stack"},
        [](Object& object, const Json& params) {
            object.modifiers = read_modifier_stack(params.at("stack"));
            return Json{{"stack", describe_modifier_stack(object)}};
        });
    edit("modifier.bake", "Commit the evaluated result as the base mesh and clear the modifier stack.",
        empty, {}, [](Object& object, const Json&) {
            if (!object.modifiers) throw Error("ModifierNotFound", "The object has no modifiers");
            if (object.modifier_mesh) {
                if (!object.morphs.empty())
                    throw Error("MorphTopology", "Remove morph targets before baking a modifier stack");
                object.mesh = object.modifier_mesh;
                object.source = "mesh";
                object.sculpt_levels.clear();
                object.sculpt_level = 0;
                if (object.modifier_rig) object.rig = object.modifier_rig;
            }
            object.modifiers.reset();
            object.modifier_mesh.reset();
            object.modifier_rig.reset();
            return describe(object);
        });
}
