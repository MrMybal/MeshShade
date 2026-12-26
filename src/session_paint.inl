// SPDX-License-Identifier: GPL-3.0-or-later

namespace {

glm::vec3 surface_normal(const Mesh& mesh, std::uint32_t triangle) {
    const auto first = static_cast<std::size_t>(triangle) * 3;
    const auto& a = mesh.vertices[mesh.indices[first]].position;
    const auto& b = mesh.vertices[mesh.indices[first + 1]].position;
    const auto& c = mesh.vertices[mesh.indices[first + 2]].position;
    return glm::normalize(glm::cross(b - a, c - a));
}

glm::vec3 normalized_direction(const Json& value) {
    const auto direction = vector(value, -1, 1);
    if (glm::dot(direction, direction) < 1e-8f) throw Error("PaintDirection", "A nonzero direction is required");
    return glm::normalize(direction);
}

PaintStroke paint_settings(const Json& params) {
    PaintStroke stroke;
    stroke.channel = paint_channel(params.at("channel").get_ref<const std::string&>());
    stroke.radius = params.at("radius").get<float>();
    stroke.opacity = params.value("opacity", .8f);
    stroke.hardness = params.value("hardness", .4f);
    const auto brush = params.value("brush", std::string("deposit"));
    if (brush == "erase") stroke.brush = PaintBrush::erase;
    else if (brush == "raised") stroke.brush = PaintBrush::raised;
    else if (brush == "recessed") stroke.brush = PaintBrush::recessed;
    if ((stroke.brush == PaintBrush::raised || stroke.brush == PaintBrush::recessed) &&
        stroke.channel != PaintChannel::normal)
        throw Error("PaintChannel", "Relief brushes require the normal channel");
    if (params.contains("value")) stroke.value = vector(params.at("value"), 0, 1);
    else if (stroke.channel == PaintChannel::normal && stroke.brush == PaintBrush::deposit)
        stroke.value = {.5f, .5f, 1.f};
    return stroke;
}

WetPaint wet_settings(const Json& params) {
    WetPaint settings;
    settings.steps = params.at("steps").get<int>();
    settings.diffusion = params.value("flow", .65f);
    settings.drying = params.value("drying", .08f);
    settings.runoff = params.value("runoff", 0.f);
    if (params.contains("flow_direction")) settings.downhill = normalized_direction(params.at("flow_direction"));
    return settings;
}

std::vector<PaintDab> project_contacts(const Object& source, std::span<const glm::vec3> trail,
    glm::vec3 direction, float reach, float spacing, const cymcp::Cancellation& cancellation) {
    // Paint belongs to the base triangles, so modifiers stay out of the way as in the editor.
    auto painted = source;
    if (painted.modifier_mesh) {
        painted.modifier_mesh.reset();
        painted.deformed_mesh.reset();
        update_pose_mesh(painted);
    }
    const MeshSurface surface(effective_mesh(painted));
    std::vector<PaintDab> contacts;
    std::size_t queries{};
    const auto project = [&](glm::vec3 point) {
        if (++queries > 512) throw Error("PaintContact", "Use a shorter trail or a larger brush radius");
        if (queries % 16 == 1) cancellation.check();
        const auto hit = surface.ray(point - source.position, direction);
        if (!hit || hit->distance > reach) return;
        const auto normal = surface_normal(*source.mesh, hit->triangle);
        const auto posed_normal = object_orientation(source.rotation) * (normal / source.scale);
        if (glm::dot(glm::normalize(posed_normal), -direction) < .12f) return;
        const auto pressure = std::max(.08f, 1 - hit->distance / reach);
        glm::vec3 center{};
        for (int i = 0; i < 3; ++i)
            center += source.mesh->vertices[source.mesh->indices[std::size_t(hit->triangle) * 3 + i]].position * hit->weights[i];
        contacts.push_back({center, normal, pressure});
    };
    project(trail.front());
    for (std::size_t i = 1; i < trail.size(); ++i) {
        const auto distance = glm::distance(trail[i - 1], trail[i]);
        if (distance <= 1e-6f) continue;
        const auto count = std::max(1.f, std::ceil(distance / spacing));
        if (count > 512 - queries) throw Error("PaintContact", "Use a shorter trail or a larger brush radius");
        for (int step = 1; step <= static_cast<int>(count); ++step)
            project(glm::mix(trail[i - 1], trail[i], static_cast<float>(step) / count));
    }
    if (contacts.empty()) throw Error("PaintContact", "The emitter did not touch this surface");
    return contacts;
}

std::uint64_t paint_layer_id(const Json& params) {
    return params.value("layer_id", std::uint64_t{});
}

const PaintLayer* target_paint_layer(const Material& material, const Json& params) {
    const auto id = paint_layer_id(params);
    const auto* layer = material.paint ? material.paint->find(id) : nullptr;
    if (id && !layer) throw Error("PaintLayer", "The requested paint layer does not exist");
    if (layer && layer->locked) throw Error("PaintLayerLocked", "Unlock the paint layer before editing its pixels");
    return layer;
}

const PaintLayers* target_paint_pixels(const Material& material, const Json& params) {
    const auto* layer = target_paint_layer(material, params);
    return layer ? layer->pixels.get() : nullptr;
}

PaintLayer& add_paint_layer(PaintStack& stack, std::string name) {
    if (stack.layers.size() == max_paint_layers || stack.next_id >= 9007199254740991ULL)
        throw Error("PaintLayers", "This material reached its paint layer limit");
    auto& layer = stack.layers.emplace_back();
    layer.id = stack.next_id++;
    layer.name = name.empty() ? "Paint " + std::to_string(layer.id) : std::move(name);
    return layer;
}

void mirror_paint_dab(std::vector<PaintDab>& dabs, PaintDab point, unsigned symmetry) {
    for (unsigned mirror = 0; mirror < 8; ++mirror) {
        if (mirror & ~symmetry) continue;
        if (dabs.size() >= 16384) throw Error("PaintStroke", "Too many mirrored brush samples");
        const glm::vec3 sign(mirror & 1 ? -1.f : 1.f, mirror & 2 ? -1.f : 1.f, mirror & 4 ? -1.f : 1.f);
        dabs.push_back({point.center * sign, point.normal * sign, point.pressure});
    }
}

PaintTarget paint_target(const Object& source, const Json& params) {
    const auto& stack = target_material(source, params).paint;
    return {stack ? stack->resolution : default_paint_side, params.value("slot", std::size_t{})};
}

std::shared_ptr<const PaintLayers> apply_paint_dabs(const Object& source, const Json& params,
    std::span<const PaintDab> dabs, const cymcp::Cancellation& cancel) {
    auto stroke = paint_settings(params);
    const auto* target = target_paint_pixels(target_material(source, params), params);
    if (!params.contains("channels")) return paint_surface(source.mesh, target, dabs, stroke, cancel, paint_target(source, params));
    if (stroke.brush != PaintBrush::deposit || params.at("channels").empty())
        throw Error("PaintChannels", "Choose at least one PBR channel for a material deposit");
    std::shared_ptr<const PaintLayers> result;
    for (const auto& [name, value] : params.at("channels").items()) {
        stroke.channel = paint_channel(name);
        stroke.value = vector(value, 0, 1);
        result = paint_surface(source.mesh, result ? result.get() : target, dabs, stroke, cancel, paint_target(source, params));
    }
    return result;
}

} // namespace

void Session::register_paint() {
    const Json channel{{"enum", paint_names}};
    const Json revision{{"type", "integer"}, {"minimum", 0}};
    tools_.add({"paint.brush_presets", "List the Shaderixel brush presets and their PBR channel values.",
        arguments(Json::object(), {}), {{"type", "object"}}, true,
        [](const Json&, const cymcp::CallContext&) {
            auto presets = Json::array();
            for (const auto& preset : brush_material_presets())
                presets.push_back({{"key", preset.key}, {"name", preset.name}, {"base_color", array(preset.color)},
                    {"roughness", preset.roughness}, {"metallic", preset.metallic}});
            return Json{{"presets", std::move(presets)}};
        }, {}});
    auto stroke_fields = Json{{"id", id_schema}, {"slot", slot_schema}, {"layer_id", id_schema}, {"channel", channel}, {"radius", numeric(.001f, 100)},
        {"opacity", numeric(0, 1)}, {"hardness", numeric(0, 1)}, {"value", vec_schema(0, 1)},
        {"expected_content_revision", revision}};
    const auto transaction = [this](const Scene& before, const Json& params,
        std::shared_ptr<const PaintLayers> layers, const cymcp::Cancellation& cancel) {
        std::lock_guard lock(mutex_);
        cancel.check();
        auto next = scene_;
        const auto& original = find_object(before, params);
        auto& object = find_object(next, params);
        auto& mat = target_material(object, params);
        if (object.mesh != original.mesh || object.position != original.position ||
            mat.paint != target_material(original, params).paint ||
            (params.contains("emitter_id") && before.physics != next.physics))
            throw Error("SceneChanged", "The canvas or its paint changed during the operation");
        auto stack = mat.paint ? std::make_shared<PaintStack>(*mat.paint) : std::make_shared<PaintStack>();
        if (const auto* target = target_paint_layer(mat, params)) {
            const auto entry = std::ranges::find(stack->layers, target->id, &PaintLayer::id);
            entry->pixels = std::move(layers);
        } else if (layers) add_paint_layer(*stack, {}).pixels = std::move(layers);
        mat.paint = std::move(stack);
        compose_paint(mat);
        auto result = describe(object);
        commit(std::move(next));
        return result;
    };
    const auto check_revision = [](const Scene& scene, const Json& params) {
        if (params.value("expected_content_revision", scene.content_revision) != scene.content_revision)
            throw Error("SceneChanged", "The scene changed before the paint stroke");
    };
    const Json dab = arguments({{"center", vec_schema()}, {"normal", vec_schema(-1, 1)},
                                {"pressure", numeric(0, 1)}}, {"center", "normal"});
    auto brush_fields = stroke_fields;
    brush_fields["symmetry"] = {{"type", "integer"}, {"minimum", 0}, {"maximum", 7}};
    brush_fields["brush"] = {{"enum", {"deposit", "erase", "raised", "recessed"}}};
    auto values = Json::object();
    for (const auto* name : paint_names)
        if (std::string_view(name) != "mask") values[name] = vec_schema(0, 1);
    brush_fields["channels"] = arguments(std::move(values), {});
    auto uv_fields = brush_fields;
    const auto material_channels = brush_fields.at("channels");
    brush_fields["dabs"] = {{"type", "array"}, {"items", dab}, {"minItems", 1}, {"maxItems", 4096}};
    tools_.add({"paint.stroke", "Project one pressure-sensitive PBR stroke onto a mesh in local metres.",
        arguments(std::move(brush_fields), {"id", "channel", "radius", "dabs"}), {{"type", "object"}}, false,
        [this, transaction, check_revision](const Json& params, const cymcp::CallContext& context) {
            const auto before = snapshot();
            check_revision(before, params);
            const auto& source = find_object(before, params);
            std::vector<PaintDab> dabs;
            const auto symmetry = params.value("symmetry", 0u);
            for (const auto& dab : params.at("dabs")) {
                mirror_paint_dab(dabs, {vector(dab.at("center")), normalized_direction(dab.at("normal")),
                                       dab.value("pressure", 1.f)}, symmetry);
            }
            auto layers = apply_paint_dabs(source, params, dabs, context.cancellation);
            return transaction(before, params, std::move(layers), context.cancellation);
        }, {}});
    const Json uv_coords{{"type", "array"}, {"items", numeric(0, 1)}, {"minItems", 2}, {"maxItems", 2}};
    uv_fields["dabs"] = {{"type", "array"},
        {"items", arguments({{"uv", uv_coords}, {"pressure", numeric(0, 1)}}, {"uv"})},
        {"minItems", 1}, {"maxItems", 4096}};
    tools_.add({"paint.uv_stroke", "Paint through normalized UV coordinates with the same PBR brush as the 3D viewport.",
        arguments(std::move(uv_fields), {"id", "channel", "radius", "dabs"}), {{"type", "object"}}, false,
        [this, transaction, check_revision](const Json& params, const cymcp::CallContext& context) {
            const auto before = snapshot();
            check_revision(before, params);
            const auto& source = find_object(before, params);
            const auto index = index_paint_uv(source.mesh, context.cancellation, paint_target(source, params));
            std::vector<PaintDab> dabs;
            const auto symmetry = params.value("symmetry", 0u);
            for (const auto& dab : params.at("dabs")) {
                const auto& uv = dab.at("uv");
                auto hit = pick_paint_uv(*source.mesh, index, {uv[0].get<float>(), uv[1].get<float>()});
                if (!hit) continue;
                hit->dab.pressure = dab.value("pressure", 1.f);
                mirror_paint_dab(dabs, hit->dab, symmetry);
            }
            if (dabs.empty()) throw Error("PaintUV", "The stroke did not touch a UV island");
            auto layers = apply_paint_dabs(source, params, dabs, context.cancellation);
            return transaction(before, params, std::move(layers), context.cancellation);
        }, {}});

    tools_.add({"paint.fill", "Fill every UV island in a material channel with one undoable edit.",
        arguments({{"id", id_schema}, {"slot", slot_schema}, {"layer_id", id_schema}, {"channel", channel}, {"value", vec_schema(0, 1)},
                   {"channels", material_channels}, {"opacity", numeric(.001f, 1)}},
                   {"id", "channel", "value"}), {{"type", "object"}}, false,
        [this, transaction](const Json& params, const cymcp::CallContext& context) {
            const auto before = snapshot();
            const auto& source = find_object(before, params);
            const auto channel = paint_channel(params.at("channel").get_ref<const std::string&>());
            const auto* layer = target_paint_pixels(target_material(source, params), params);
            const auto opacity = params.value("opacity", 1.f);
            std::shared_ptr<const PaintLayers> layers;
            if (params.contains("channels")) {
                for (const auto& [name, value] : params.at("channels").items())
                    layers = fill_paint(source.mesh, layers ? layers.get() : layer, paint_channel(name),
                        vector(value, 0, 1), opacity, context.cancellation, paint_target(source, params));
                if (!layers) throw Error("PaintChannels", "Choose at least one PBR channel for a material fill");
            } else layers = fill_paint(source.mesh, layer, channel, vector(params.at("value"), 0, 1),
                                        opacity, context.cancellation, paint_target(source, params));
            return transaction(before, params, std::move(layers), context.cancellation);
        }, {}});

    const Json spread_steps{{"type", "integer"}, {"minimum", 1}, {"maximum", 120}};
    const Json flow = numeric(0, 1), drying = numeric(0, 1);
    tools_.add({"paint.diffuse", "Simulate wet spread, directional runoff and drying within the surface.",
        arguments({{"id", id_schema}, {"slot", slot_schema}, {"layer_id", id_schema}, {"channel", channel}, {"steps", spread_steps}, {"flow", flow},
                   {"drying", drying}, {"runoff", flow}, {"flow_direction", vec_schema(-1, 1)}},
                   {"id", "channel", "steps"}), {{"type", "object"}}, false,
        [this, transaction](const Json& params, const cymcp::CallContext& context) {
            const auto before = snapshot();
            const auto& source = find_object(before, params);
            const auto* pixels = target_paint_pixels(target_material(source, params), params);
            if (!pixels) throw Error("PaintFlow", "The selected layer has no paint");
            const auto channel = paint_channel(params.at("channel").get_ref<const std::string&>());
            auto layers = spread_paint(source.mesh, *pixels, channel, wet_settings(params),
                                       context.cancellation, paint_target(source, params));
            return transaction(before, params, std::move(layers), context.cancellation);
        }, {}});

    stroke_fields["path"] = {{"type", "array"}, {"items", vec_schema()}, {"minItems", 1}, {"maxItems", 4096}};
    stroke_fields["emitter_id"] = id_schema;
    stroke_fields["first_frame"] = {{"type", "integer"}, {"minimum", 1}, {"maximum", physics_max_frames}};
    stroke_fields["last_frame"] = stroke_fields["first_frame"];
    stroke_fields["direction"] = vec_schema(-1, 1);
    stroke_fields["reach"] = numeric(.001f, 100);
    stroke_fields["steps"] = spread_steps;
    stroke_fields["flow"] = flow;
    stroke_fields["drying"] = drying;
    stroke_fields["runoff"] = flow;
    stroke_fields["flow_direction"] = vec_schema(-1, 1);
    tools_.add({"paint.contact", "Deposit paint from a moving emitter along a world-space path, with optional wet spread.",
        arguments(std::move(stroke_fields), {"id", "channel", "radius", "reach"}),
        {{"type", "object"}}, false,
        [this, transaction, check_revision](const Json& params, const cymcp::CallContext& context) {
            const auto before = snapshot();
            check_revision(before, params);
            const auto& source = find_object(before, params);
            const auto stroke = paint_settings(params);
            std::vector<glm::vec3> trail;
            if (params.contains("path") == params.contains("emitter_id"))
                throw Error("PaintContact", "Provide a world-space path or a baked rigid emitter");
            if (params.contains("path")) {
                for (const auto& point : params.at("path")) trail.push_back(vector(point));
            } else {
                const auto id = params.at("emitter_id").get<std::uint64_t>();
                if (!before.physics || source.id == id)
                    throw Error("PaintContact", "Choose a separate rigid emitter with a simulation cache");
                if (std::ranges::find(before.physics->tracks, source.id, &PhysicsTrack::id) != before.physics->tracks.end())
                    throw Error("PaintContact", "The receiving canvas must be static during contact baking");
                const auto track = std::ranges::find(before.physics->tracks, id, &PhysicsTrack::id);
                if (track == before.physics->tracks.end() || track->kind != "rigid")
                    throw Error("PaintContact", "The emitter needs a baked rigid body track");
                const auto first = params.value("first_frame", 1);
                const auto last = params.value("last_frame", before.physics->frames);
                if (first > last || last > before.physics->frames)
                    throw Error("PhysicsFrame", "Choose a range inside the simulation cache");
                const auto& emitter = find_object(before, Json{{"id", id}});
                const auto& mesh = *effective_mesh(emitter);
                auto low = mesh.vertices.front().position, high = low;
                for (const auto& vertex : mesh.vertices) {
                    low = glm::min(low, vertex.position);
                    high = glm::max(high, vertex.position);
                }
                const auto pivot = (low + high) * .5f;
                for (int i = first - 1; i < last; ++i) {
                    const auto& pose = track->samples[static_cast<std::size_t>(i)];
                    trail.push_back(pose.position + pose.rotation * pivot);
                }
            }
            const auto direction = params.contains("direction") ? normalized_direction(params.at("direction")) :
                                                                  glm::vec3(0, 0, -1);
            const auto contacts = project_contacts(source, trail, direction, params.at("reach").get<float>(),
                                                    stroke.radius * .4f, context.cancellation);
            auto layers = paint_surface(source.mesh, target_paint_pixels(target_material(source, params), params), contacts, stroke, context.cancellation, paint_target(source, params));
            if (params.contains("steps"))
                layers = spread_paint(source.mesh, *layers, stroke.channel, wet_settings(params), context.cancellation, paint_target(source, params));
            auto result = transaction(before, params, std::move(layers), context.cancellation);
            result["contacts"] = contacts.size();
            return result;
        }, {}});

    tools_.add({"paint.clear", "Clear a channel or the editable pixels of a paint layer.",
        arguments({{"id", id_schema}, {"slot", slot_schema}, {"layer_id", id_schema}, {"channel", channel}}, {"id"}), {{"type", "object"}}, false,
        [this, transaction](const Json& params, const cymcp::CallContext& context) {
            const auto before = snapshot();
            const auto& source = find_object(before, params);
            const auto* pixels = target_paint_pixels(target_material(source, params), params);
            if (!pixels) return describe(source);
            if (!params.contains("channel")) return transaction(before, params, {}, context.cancellation);
            const auto slot = static_cast<std::size_t>(paint_channel(params.at("channel").get_ref<const std::string&>()));
            if (!pixels->planes[slot]) return describe(source);
            auto layers = std::make_shared<PaintLayers>(*pixels);
            layers->planes[slot].reset();
            return transaction(before, params, std::ranges::any_of(layers->planes, [](const auto& p) { return bool(p); })
                ? layers : nullptr, context.cancellation);
        }, {}});

    const Json layer_name{{"type", "string"}, {"minLength", 1}, {"maxLength", 96}};
    tools_.add({"paint.layers", "List paint layers from bottom to top with their editable properties.",
        arguments({{"id", id_schema}, {"slot", slot_schema}}, {"id"}), {{"type", "object"}}, true,
        [this](const Json& params, const cymcp::CallContext&) {
            const auto before = snapshot();
            const auto& paint = target_material(find_object(before, params), params).paint;
            return describe_paint_stack(paint ? *paint : PaintStack{});
        }, {}});
    const auto edit_stack = [this](const Json& params, const cymcp::Cancellation& cancel, auto change) {
        std::lock_guard lock(mutex_);
        cancel.check();
        auto next = scene_;
        auto& object = find_object(next, params);
        auto& mat = target_material(object, params);
        auto stack = mat.paint ? std::make_shared<PaintStack>(*mat.paint) : std::make_shared<PaintStack>();
        const auto selected = change(*stack);
        mat.paint = std::move(stack);
        compose_paint(mat);
        auto result = describe_paint_stack(*mat.paint);
        if (selected) result["layer_id"] = selected;
        commit(std::move(next));
        return result;
    };
    tools_.add({"paint.resolution", "Set the square paint canvas size for a material before painting.",
        arguments({{"id", id_schema}, {"slot", slot_schema},
            {"resolution", {{"type", "integer"}, {"minimum", 1}, {"maximum", max_paint_side}}}},
            {"id", "resolution"}), {{"type", "object"}}, false,
        [edit_stack](const Json& params, const cymcp::CallContext& context) {
            return edit_stack(params, context.cancellation, [&](PaintStack& stack) {
                if (!stack.empty_pixels()) throw Error("PaintStack", "Clear the paint layers before resizing the canvas");
                stack.resolution = params.at("resolution").get<int>();
                return std::uint64_t{};
            });
        }, {}});
    tools_.add({"paint.layer_add", "Add an empty editable PBR paint layer above the current stack.",
        arguments({{"id", id_schema}, {"slot", slot_schema}, {"name", layer_name}}, {"id"}), {{"type", "object"}}, false,
        [edit_stack](const Json& params, const cymcp::CallContext& context) {
            return edit_stack(params, context.cancellation, [&](PaintStack& stack) {
                return add_paint_layer(stack, params.value("name", std::string{})).id;
            });
        }, {}});
    const auto edit_layer = [edit_stack](const Json& params, const cymcp::Cancellation& cancel, auto change) {
        return edit_stack(params, cancel, [&](PaintStack& stack) {
            const auto entry = std::ranges::find(stack.layers, paint_layer_id(params), &PaintLayer::id);
            if (entry == stack.layers.end()) throw Error("PaintLayer", "The requested paint layer does not exist");
            return change(stack, entry);
        });
    };
    tools_.add({"paint.layer_set", "Rename, show, hide, lock or change blending and opacity on a paint layer.",
        arguments({{"id", id_schema}, {"slot", slot_schema}, {"layer_id", id_schema}, {"name", layer_name}, {"opacity", numeric(0, 1)},
                   {"visible", {{"type", "boolean"}}}, {"locked", {{"type", "boolean"}}},
                   {"blend", {{"enum", paint_blends}}}}, {"id", "layer_id"}), {{"type", "object"}}, false,
        [edit_layer](const Json& params, const cymcp::CallContext& context) {
            return edit_layer(params, context.cancellation, [&](PaintStack&, auto entry) {
                entry->name = params.value("name", entry->name);
                entry->visible = params.value("visible", entry->visible);
                entry->locked = params.value("locked", entry->locked);
                entry->opacity = params.value("opacity", entry->opacity);
                if (params.contains("blend")) entry->blend = paint_blend(params.at("blend").get_ref<const std::string&>());
                return entry->id;
            });
        }, {}});
    tools_.add({"paint.layer_move", "Move a layer to a zero-based position counted from the bottom.",
        arguments({{"id", id_schema}, {"slot", slot_schema}, {"layer_id", id_schema},
                   {"index", {{"type", "integer"}, {"minimum", 0}, {"maximum", max_paint_layers - 1}}}},
                   {"id", "layer_id", "index"}), {{"type", "object"}}, false,
        [edit_layer](const Json& params, const cymcp::CallContext& context) {
            return edit_layer(params, context.cancellation, [&](PaintStack& stack, auto entry) {
                const auto index = params.at("index").get<std::size_t>();
                if (index >= stack.layers.size()) throw Error("PaintLayer", "Layer position is out of range");
                const auto id = entry->id;
                auto layer = std::move(*entry);
                stack.layers.erase(entry);
                stack.layers.insert(stack.layers.begin() + static_cast<std::ptrdiff_t>(index), std::move(layer));
                return id;
            });
        }, {}});
    tools_.add({"paint.layer_duplicate", "Duplicate a layer with its PBR pixels and mask.",
        arguments({{"id", id_schema}, {"slot", slot_schema}, {"layer_id", id_schema}, {"name", layer_name}}, {"id", "layer_id"}),
        {{"type", "object"}}, false,
        [edit_layer](const Json& params, const cymcp::CallContext& context) {
            return edit_layer(params, context.cancellation, [&](PaintStack& stack, auto entry) {
                auto copy = *entry;
                auto& added = add_paint_layer(stack, params.value("name",
                    copy.name.size() <= 91 ? copy.name + " copy" : copy.name));
                copy.id = added.id;
                copy.name = std::move(added.name);
                added = std::move(copy);
                return added.id;
            });
        }, {}});
    tools_.add({"paint.layer_remove", "Remove a paint layer as one undoable document edit.",
        arguments({{"id", id_schema}, {"slot", slot_schema}, {"layer_id", id_schema}}, {"id", "layer_id"}), {{"type", "object"}}, false,
        [edit_layer](const Json& params, const cymcp::CallContext& context) {
            return edit_layer(params, context.cancellation, [](PaintStack& stack, auto entry) {
                if (entry->locked) throw Error("PaintLayerLocked", "Unlock the layer before removing it");
                const auto next = stack.layers.erase(entry);
                if (next != stack.layers.end()) return next->id;
                return stack.layers.empty() ? std::uint64_t{} : stack.layers.back().id;
            });
        }, {}});

    tools_.add({"paint.export", "Write compatible Shaderixel PBR PNG maps, with OpenGL tangent-space normals.",
        arguments({{"id", id_schema}, {"slot", slot_schema}, {"directory", path_schema}, {"prefix", {{"type", "string"},
                   {"minLength", 1}, {"maxLength", 80}}}}, {"id", "directory", "prefix"}), {{"type", "object"}}, false,
        [this](const Json& params, const cymcp::CallContext& context) {
            const auto before = snapshot();
            context.cancellation.check();
            return export_pbr(target_material(find_object(before, params), params), path_of(params.at("directory")),
                params.at("prefix").get_ref<const std::string&>(), context.cancellation);
        }, {}});
}
