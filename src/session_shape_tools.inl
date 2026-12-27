// SPDX-License-Identifier: GPL-3.0-or-later
// Measured solids, groups, batches and native exchange. None of these tools starts another program.

void Session::register_shapes() {
    const auto change = [&](const char* name, const char* description, Json fields, std::vector<std::string> required,
                            auto handler) {
        tools_.add({name, description, arguments(std::move(fields), std::move(required)), {{"type", "object"}}, false,
            [this, handler](const Json& params, const cymcp::CallContext& context) {
                return transact(params, context, handler);
            }, {}});
    };
    const auto read = [&](const char* name, const char* description, Json fields, std::vector<std::string> required,
                          auto handler) {
        tools_.add({name, description, arguments(std::move(fields), std::move(required)), {{"type", "object"}}, true,
            std::move(handler), {}});
    };
    const Json label{{"type", "string"}, {"minLength", 1}, {"maxLength", 128}};
    const Json flag{{"type", "boolean"}};
    const Json id_list{{"type", "array"}, {"minItems", 1}, {"maxItems", max_objects}, {"items", id_schema}};

    read("mesh.measure", "Size, bounds, area, volume, openings and separate parts in world metres, without a triangle limit. "
         "Pass other to also get the gap or overlap between both bounding boxes.",
        {{"id", id_schema}, {"other", id_schema}}, {"id"}, [this](const Json& params, const cymcp::CallContext&) {
            const auto scene = snapshot();
            const auto& object = find_object(scene, params);
            if (effective_mesh(object)->indices.empty()) throw Error("EmptyMesh", "This object has no triangles");
            auto result = measure_object(object, SIZE_MAX);
            result["id"] = object.id;
            result["name"] = object.name;
            result["triangles"] = modified_mesh(object)->indices.size() / 3;
            if (params.contains("other")) {
                const auto& other = find_object(scene, Json{{"id", params.at("other")}});
                const auto a = world_bounds(object), b = world_bounds(other);
                // Positive components are clear distances, negative ones overlap depths.
                const auto gap = glm::max(b.low - a.high, a.low - b.high);
                result["other"] = {{"id", other.id}, {"gap", array(gap)},
                    {"bounds_overlap", gap.x < 0 && gap.y < 0 && gap.z < 0},
                    {"center_offset", array((b.low + b.high - a.low - a.high) * .5f)}};
            }
            return result;
        });

    change("mesh.boolean", "Native union, difference or intersection of closed meshes, without Blender. "
           "Flush, nearly coincident and overlapping parts are accepted. The result replaces the first object at its own pose. "
           "Operands stay hidden by default and arrays are expanded.",
        {{"id", id_schema}, {"operands", id_list}, {"mode", {{"enum", {"union", "difference", "intersection"}}}},
         {"operand_action", {{"enum", {"hide", "keep", "remove"}}}},
         {"keep_materials", {{"type", "boolean"}, {"description", "Append operand materials. Default true for union only."}}},
         {"slot", {{"type", "integer"}, {"minimum", 0}, {"maximum", UINT32_MAX},
                   {"description", "Existing slot given to faces coming from the operands."}}},
         {"tolerance", {{"type", "number"}, {"minimum", 0}, {"maximum", .1},
                        {"description", "Distance in metres below which points and faces count as touching. Default 0: a millionth of the size."}}}},
        {"id", "operands", "mode"},
        [](Scene& next, const Json& params, const cymcp::CallContext& context) {
            const auto name = params.at("mode").get<std::string>();
            const auto mode = name == "union" ? BooleanMode::unite :
                name == "difference" ? BooleanMode::difference : BooleanMode::intersection;
            auto ids = params.at("operands").get<std::vector<std::uint64_t>>();
            auto& object = find_object(next, params);
            if (object.design || object.decal || object.instance_of)
                throw Error("Boolean", "Bake a design or detach a linked instance before editing it");
            const bool materials = params.value("keep_materials", mode == BooleanMode::unite && !params.contains("slot"));
            if (materials && params.contains("slot")) throw Error("Boolean", "Choose keep_materials or one slot");
            const auto slot = params.value("slot", 0u);
            if (slot >= object.material_count()) throw Error("InvalidMaterial", "Material slot does not exist");
            std::set<std::uint64_t> unique;
            const auto check = [&] { context.cancellation.check(); };
            // Meshes are cut in the space of the first object.
            const auto smallest = std::min({object.scale.x, object.scale.y, object.scale.z});
            const double tolerance = params.value("tolerance", 0.) / smallest;
            bool exact = false, overlaps = false;
            const auto combine = [&](const Mesh& a, const Mesh& b, BooleanMode how, std::span<const std::uint32_t> slots, std::uint64_t operand) {
                const auto who = " (object " + std::to_string(object.id) + " with operand " + std::to_string(operand) + ")";
                try {
                    auto result = mesh_boolean(a, b, how, slots, check, tolerance);
                    exact |= result.exact;
                    overlaps |= result.overlaps;
                    return result;
                } catch (const BooleanInputError& e) {
                    std::string places;
                    for (const auto point : e.samples) {
                        const auto world = object.position + object_orientation(object.rotation) * (object.scale * point);
                        char text[96];
                        std::snprintf(text, sizeof text, "%s[%.4f, %.4f, %.4f]", places.empty() ? "" : ", ", world.x, world.y, world.z);
                        places += text;
                    }
                    throw Error("Boolean", std::string(e.what()) + who + (places.empty() ? "" : ". Open edges near " + places + " in world metres") +
                        ". mesh.measure counts them, mesh.blender_edit fill_holes or mesh.reconstruct_volume can close a surface");
                } catch (const std::runtime_error& e) {
                    throw Error("Boolean", std::string(e.what()) + who + ". Try a larger tolerance, or mesh.blender_edit");
                }
            };
            BooleanResult last;
            std::optional<Mesh> tool; // Intersections use the union of every operand.
            std::vector<std::uint32_t> tool_slots;
            auto current = *object.mesh;
            const auto volume = std::max(1e-12, std::abs(mesh_closure(object.mesh).volume));
            for (const auto id : ids) {
                if (id == object.id || !unique.insert(id).second) throw Error("Boolean", "Choose distinct operands");
                const auto& other = find_object(next, Json{{"id", id}});
                const auto& source = *effective_mesh(other);
                if (other.decal || source.indices.empty()) throw Error("Boolean", "Operand " + std::to_string(id) + " has no volume");
                std::vector<std::uint32_t> slots(other.material_count(), slot);
                if (materials) for (std::size_t i = 0; i < slots.size(); ++i) {
                    auto material = other.material_at(i);
                    material.link.reset();
                    std::size_t found = 0;
                    while (found < object.material_count() && !(object.material_at(found) == material)) ++found;
                    if (found == object.material_count()) object.extra_materials.push_back(std::move(material));
                    slots[i] = static_cast<std::uint32_t>(found);
                }
                for (std::uint32_t copy = 0; copy < other.array_count; ++copy) {
                    auto placed = source;
                    const auto offset = other.position + other.array_step * static_cast<float>(copy) - object.position;
                    const auto rotation = glm::conjugate(object_orientation(object.rotation));
                    for (auto& vertex : placed.vertices) {
                        vertex.position = object_to_local(object, vertex.position + offset);
                        const auto normal = (rotation * vertex.normal) * object.scale;
                        if (glm::dot(normal, normal) > 1e-16f) vertex.normal = glm::normalize(normal);
                    }
                    if (mode != BooleanMode::intersection) {
                        last = combine(current, placed, mode, slots, id);
                        current = std::move(last.mesh);
                        if (current.indices.empty()) throw Error("Boolean", "Nothing is left after this cut");
                    } else {
                        // Bake the slots first, since several operands may use different tables.
                        placed.face_materials.resize(placed.face_count());
                        for (auto& value : placed.face_materials) value = slots.at(value);
                        tool = tool ? combine(*tool, placed, BooleanMode::unite, {}, id).mesh : std::move(placed);
                    }
                }
            }
            if (tool) {
                last = combine(current, *tool, mode, {}, ids.front());
                current = std::move(last.mesh);
                if (current.indices.empty()) throw Error("Boolean", "These objects do not overlap");
            }
            const auto report = measure_closed(current);
            const auto scale = double(object.scale.x) * object.scale.y * object.scale.z;
            if (std::ranges::all_of(current.face_materials, [](auto index) { return index == 0; })) current.face_materials.clear();
            object.mesh = std::make_shared<Mesh>(std::move(current));
            object.source = "mesh";
            object.sculpt_levels.clear();
            object.sculpt_level = 0;
            validate_slots(object);
            const auto after = params.value("operand_action", "hide");
            const auto id = object.id;
            if (after == "hide") for (auto& other : next.objects) { if (unique.contains(other.id)) other.visible = false; }
            if (after == "remove") remove_objects(next, unique);
            next.selected = id;
            auto result = describe(find_object(next, params));
            result["boolean"] = {{"mode", name}, {"volume", report.volume * scale}, {"volume_change", (report.volume - volume) * scale},
                {"parts", report.components}, {"cut_edges", last.cut_edges}, {"tolerance", last.tolerance * smallest},
                // Exact: nearly coincident surfaces. Overlaps merged: a mesh whose own parts crossed each other.
                {"solver", exact ? "exact" : "fast"}, {"overlaps_merged", overlaps}, {"changed", last.cut_edges > 0 ||
                    std::abs(report.volume - volume) > volume * 1e-6}};
            return result;
        });

    const Json turned_profile{{"type", "array"}, {"minItems", 2}, {"maxItems", 1024}, {"items",
        {{"type", "array"}, {"minItems", 2}, {"maxItems", 2}, {"items", numeric(-10000, 10000)}}}};
    change("mesh.revolve", "Turn a [radius, height] profile about local Z, for vases, bottles, wheels, columns or rings. "
           "An open profile is capped on the axis unless caps is false. Use closed for a ring section away from the axis.",
        {{"name", label}, {"position", vec_schema()}, {"profile", turned_profile}, {"closed", flag}, {"caps", flag},
         {"angle", numeric(.01f, 360)}, {"segments", {{"type", "integer"}, {"minimum", 1}, {"maximum", 4096}}},
         {"smooth_angle", numeric(0, 180)}}, {"profile"},
        [this](Scene& next, const Json& params) {
            if (next.objects.size() == max_objects) throw Error("SceneLimit", "Object limit reached");
            std::vector<glm::vec2> profile;
            for (const auto& point : params.at("profile")) profile.emplace_back(point[0].get<float>(), point[1].get<float>());
            Object object;
            object.source = "mesh";
            object.name = params.value("name", "Revolve");
            object.position = vector(params.value("position", array(vec3(0))));
            try {
                object.mesh = std::make_shared<Mesh>(make_revolve(std::move(profile), params.value("closed", false),
                    params.value("caps", true), params.value("angle", 360.f), params.value("segments", 64u),
                    params.value("smooth_angle", 30.f)));
            } catch (const std::invalid_argument& e) { throw Error("InvalidProfile", e.what()); }
            object.id = next.selected = next_id_++;
            next.objects.push_back(std::move(object));
            return describe(next.objects.back());
        });

    change("mesh.unwrap", "Create new non-overlapping UVs natively. Shape, normals, colors and slots are kept. "
           "Channel uv1 suits lightmaps and leaves textures untouched.",
        {{"id", id_schema}, {"channel", {{"enum", {"uv", "uv1"}}}},
         {"resolution", {{"type", "integer"}, {"minimum", 64}, {"maximum", 8192}, {"description", "Texture size used for spacing."}}},
         {"padding", {{"type", "integer"}, {"minimum", 0}, {"maximum", 64}, {"description", "Texels between islands."}}},
         {"seam_angle", {{"type", "number"}, {"minimum", 1}, {"maximum", 180},
                         {"description", "Cut islands above this deviation. Omit for automatic islands. Above 90, boxes also unfold over their "
                                         "sharp edges: far fewer islands, but a baked normal map shows a line on those edges."}}},
         {"join", {{"type", "boolean"}, {"description", "Lay islands side by side when their common border has the same shape, which removes seams "
                                                        "without stretch. Hard edges and slots stay cut. Default true."}}}}, {"id"},
        [](Scene& next, const Json& params, const cymcp::CallContext& context) {
            auto& object = find_object(next, params);
            if (object.design || object.decal || object.instance_of || !object.sculpt_levels.empty())
                throw Error("Unwrap", "Use a baked, unlinked mesh without sculpt levels");
            UnwrapOptions options;
            options.second_channel = params.value("channel", "uv") == "uv1";
            options.resolution = params.value("resolution", options.resolution);
            options.padding = params.value("padding", options.padding);
            options.seam_angle = params.value("seam_angle", 0.f);
            options.join = params.value("join", options.join);
            options.scale = object.scale;
            if (!options.second_channel) for (std::size_t i = 0; i < object.material_count(); ++i) {
                const auto& material = object.material_at(i);
                if (material.paint && !material.paint->empty_pixels())
                    throw Error("PaintUV", "Clear the paint layers before changing the UV layout");
            }
            auto mesh = std::make_shared<Mesh>(*object.mesh);
            auto report = unwrap_mesh(*mesh, options, context.cancellation);
            object.mesh = std::move(mesh);
            object.source = "mesh";
            auto result = describe(object);
            result["unwrap"] = std::move(report);
            return result;
        });

    read("mesh.export", "Write GLB, OBJ with MTL, STL or PLY natively in one step, with materials, embedded GLB textures, "
         "shared instances and groups. Static rest pose. Use scene.export_file for skins, animation, FBX or BLEND.",
        {{"path", path_schema}, {"ids", id_list}, {"group", group_schema}, {"include_hidden", flag},
         {"tangents", {{"type", "boolean"}, {"description", "Write tangents in a GLB, for programs that do not compute them. Default false."}}},
         {"up", {{"enum", {"y", "z"}}, {"description", "OBJ, STL and PLY only. Default z for STL, y otherwise."}}}}, {"path"},
        [this](const Json& params, const cymcp::CallContext& context) {
            const auto scene = snapshot();
            const auto path = std::filesystem::absolute(path_of(params.at("path")));
            NativeExport options;
            options.ids = params.value("ids", std::vector<std::uint64_t>{});
            options.include_hidden = params.value("include_hidden", false);
            options.tangents = params.value("tangents", false);
            for (const auto id : options.ids) find_object(scene, Json{{"id", id}});
            if (params.contains("group")) {
                const auto group = read_group(params.at("group"));
                const auto before = options.ids.size();
                for (const auto& object : scene.objects)
                    if (in_group(object, group) && (object.visible || options.include_hidden)) options.ids.push_back(object.id);
                if (options.ids.size() == before) throw Error("EmptyScene", "No matching geometry to export");
            }
            auto extension = path.extension().string();
            std::ranges::transform(extension, extension.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
            options.y_up = params.value("up", extension == ".stl" ? "z" : "y") == "y";
            return export_native(scene, path, options, context.cancellation);
        });

    // Groups are paths stored on objects, so every existing tool keeps working on their members.
    const auto members = [](const Scene& scene, const Json& params) {
        const auto path = read_group(params.at("group"));
        std::vector<std::uint64_t> ids;
        for (const auto& object : scene.objects) if (in_group(object, path)) ids.push_back(object.id);
        if (ids.empty()) throw Error("GroupNotFound", "No object in this group");
        return ids;
    };
    change("group.set", "Put objects in a group, creating it when needed. Omit group to move them back to the scene root.",
        {{"ids", id_list}, {"group", group_schema}}, {"ids"}, [](Scene& next, const Json& params) {
            const auto path = params.contains("group") ? read_group(params.at("group")) : std::string{};
            for (const auto& id : params.at("ids")) find_object(next, Json{{"id", id}}).group = path;
            return Json{{"group", path}, {"ids", params.at("ids")}};
        });
    read("group.list", "List groups with their members and world bounds.", empty, {},
        [this](const Json&, const cymcp::CallContext&) {
            const auto scene = snapshot();
            std::map<std::string, std::pair<std::vector<std::uint64_t>, WorldBounds>> groups;
            for (const auto& object : scene.objects) {
                for (auto path = object.group; !path.empty(); path = path.rfind('/') == path.npos ? "" : path.substr(0, path.rfind('/'))) {
                    auto& [ids, bounds] = groups[path];
                    if (!effective_mesh(object)->indices.empty()) {
                        const auto box = world_bounds(object);
                        bounds = ids.empty() ? box : WorldBounds{glm::min(bounds.low, box.low), glm::max(bounds.high, box.high)};
                    }
                    ids.push_back(object.id);
                }
            }
            auto list = Json::array();
            for (const auto& [path, entry] : groups)
                list.push_back({{"group", path}, {"ids", entry.first}, {"min", array(entry.second.low)}, {"max", array(entry.second.high)}});
            return Json{{"groups", std::move(list)}};
        });
    change("group.transform", "Move, rotate in XYZ degrees or uniformly scale a group around a world pivot. "
           "The pivot defaults to the centre of its bounds.",
        {{"group", group_schema}, {"translate", vec_schema()}, {"rotate", vec_schema(-36000, 36000)},
         {"scale", numeric(.001f, 1000)}, {"pivot", vec_schema()}}, {"group"},
        [members](Scene& next, const Json& params) {
            const auto ids = members(next, params);
            const auto translate = vector(params.value("translate", array(vec3(0))));
            const auto degrees = vector(params.value("rotate", array(vec3(0))), -36000, 36000);
            const auto scale = params.value("scale", 1.f);
            vec3 pivot{};
            if (params.contains("pivot")) pivot = vector(params.at("pivot"));
            else {
                WorldBounds total{vec3(1e30f), vec3(-1e30f)};
                for (const auto id : ids) {
                    const auto box = world_bounds(find_object(next, Json{{"id", id}}));
                    total = {glm::min(total.low, box.low), glm::max(total.high, box.high)};
                }
                pivot = (total.low + total.high) * .5f;
            }
            const auto rotation = object_orientation(degrees);
            const bool turns = degrees != vec3(0), resizes = scale != 1;
            const auto place = [&](ObjectPose pose) {
                pose.position = vector(array(pivot + translate + rotation * ((pose.position - pivot) * scale)));
                if (turns) pose.rotation = glm::degrees(glm::eulerAngles(glm::normalize(rotation * object_orientation(pose.rotation))));
                if (resizes) pose.scale = vector(array(pose.scale * scale), .001f, 1000);
                return pose;
            };
            for (const auto id : ids) {
                auto& object = find_object(next, Json{{"id", id}});
                if (object.design && (turns || resizes))
                    throw Error("InvalidOperation", "Bake " + object.name + " to a mesh before rotating or scaling its group");
                set_object_pose(object, place(object_pose(object)));
                object.array_step = vector(array(rotation * (object.array_step * scale)));
                if (object.keys) {
                    auto keys = std::make_shared<std::vector<TransformKey>>(*object.keys);
                    for (auto& key : *keys) key.pose = place(key.pose);
                    object.keys = std::move(keys);
                }
            }
            return Json{{"group", params.at("group")}, {"ids", ids}, {"pivot", array(pivot)}};
        });
    change("group.visibility", "Show or hide every object of a group.", {{"group", group_schema}, {"visible", flag}},
        {"group", "visible"}, [members](Scene& next, const Json& params) {
            const auto ids = members(next, params);
            for (const auto id : ids) find_object(next, Json{{"id", id}}).visible = params.at("visible").get<bool>();
            return Json{{"group", params.at("group")}, {"ids", ids}, {"visible", params.at("visible")}};
        });
    change("group.remove", "Delete every object of a group.", {{"group", group_schema}}, {"group"},
        [members](Scene& next, const Json& params) {
            const auto ids = members(next, params);
            remove_objects(next, {ids.begin(), ids.end()});
            return Json{{"group", params.at("group")}, {"removed", ids}};
        });
    change("group.duplicate", "Copy a group with its subgroups, optionally linked to the source geometry.",
        {{"group", group_schema}, {"name", group_schema}, {"offset", vec_schema()}, {"linked", flag}}, {"group", "name"},
        [this, members](Scene& next, const Json& params) {
            const auto ids = members(next, params);
            const auto from = read_group(params.at("group")), to = read_group(params.at("name"));
            if (std::ranges::any_of(next.objects, [&](const Object& object) { return in_group(object, to); }))
                throw Error("InvalidGroup", "Choose an unused group name");
            if (next.objects.size() + ids.size() > max_objects) throw Error("SceneLimit", "Object limit reached");
            const auto offset = vector(params.value("offset", array(vec3(0))));
            std::map<std::uint64_t, std::uint64_t> copies;
            std::vector<Object> added;
            for (const auto id : ids) {
                const auto& source = find_object(next, Json{{"id", id}});
                // Projectors hold no mesh of their own. They follow their copied receiver.
                auto copy = duplicate_object(next, source, params.value("linked", false) && !source.decal, offset);
                copy.id = copies[id] = next_id_++;
                copy.group = to + source.group.substr(from.size());
                added.push_back(std::move(copy));
            }
            for (std::size_t i = 0; i < added.size(); ++i) {
                const auto& source = find_object(next, Json{{"id", ids[i]}});
                if (added[i].decal && copies.contains(added[i].decal->target)) added[i].decal->target = copies[added[i].decal->target];
                if (source.support && copies.contains(source.support->target)) {
                    added[i].support = source.support;
                    added[i].support->target = copies[source.support->target];
                }
                if (source.lod_of && copies.contains(source.lod_of)) {
                    added[i].lod_of = copies[source.lod_of];
                    added[i].lod_distance = source.lod_distance;
                }
            }
            auto connections = std::vector<Json>{};
            for (const auto& link : next.connections) {
                const auto a = link[0][0].get<std::uint64_t>(), b = link[1][0].get<std::uint64_t>();
                if (!copies.contains(a) || !copies.contains(b)) continue;
                auto copy = link;
                copy[0][0] = copies[a];
                copy[1][0] = copies[b];
                connections.push_back(std::move(copy));
            }
            next.connections.insert(next.connections.end(), connections.begin(), connections.end());
            auto pairs = Json::array();
            for (const auto id : ids) pairs.push_back({{"source", id}, {"id", copies[id]}});
            next.selected = added.back().id;
            for (auto& object : added) next.objects.push_back(std::move(object));
            return Json{{"group", to}, {"objects", std::move(pairs)}};
        });

    const Json step{{"type", "object"}, {"properties", {{"tool", label}, {"arguments", {{"type", "object"}}}, {"as", label}}},
                    {"required", {"tool"}}, {"additionalProperties", false}};
    tools_.add({"scene.batch", "Run up to 256 tools as one atomic, undoable edit. If a step fails nothing is applied. "
        "A string such as \"$0.id\" or \"$wall.id\" is replaced with a value returned by step 0 or by the step named wall. "
        "Files written by a step are not rolled back.",
        arguments({{"operations", {{"type", "array"}, {"minItems", 1}, {"maxItems", 256}, {"items", step}}},
                   {"dry_run", {{"type", "boolean"}, {"description", "Check every step, then discard the result."}}},
                   {"full_results", {{"type", "boolean"}, {"description", "Return complete object descriptions."}}}},
                  {"operations"}), {{"type", "object"}}, false,
        [this](const Json& params, const cymcp::CallContext& context) {
            const auto& operations = params.at("operations");
            const auto forbidden = [](std::string_view tool) {
                return tool == "scene.batch" || tool == "scene.open" || tool == "scene.sync_links" || tool == "scene.stop_unreal" ||
                    tool.starts_with("history.") || tool.starts_with("ai.") || tool.starts_with("workflow.");
            };
            for (const auto& operation : operations)
                if (forbidden(operation.at("tool").get<std::string>()))
                    throw Error("BatchTool", operation.at("tool").get<std::string>() + " cannot run inside a batch");
            // Steps run on a private document. Readers and the editor only ever see the finished edit.
            std::lock_guard single(batch_mutex_);
            if (!batch_) batch_ = std::make_unique<Session>(resources_);
            auto& work = *batch_;
            Scene base;
            {
                std::lock_guard lock(mutex_);
                base = scene_;
                work.viewport_ = viewport_;
                work.next_document_stamp_ = next_document_stamp_;
                if (exchange_assets_) work.exchange_assets_ = exchange_assets_;
            }
            work.scene_ = base;
            work.next_id_ = next_id_.load();
            const auto view = describe_view(work.viewport_);
            struct Release {
                Session& work;
                ~Release() {
                    work.scene_ = {};
                    work.undo_.clear();
                    work.redo_.clear();
                    work.unreal_live_.clear();
                }
            } release{work};
            std::vector<Json> results;
            std::map<std::string, std::size_t> names;
            const std::function<Json(const Json&)> resolve = [&](const Json& value) -> Json {
                if (value.is_array() || value.is_object()) {
                    auto copy = value;
                    for (auto& child : copy) child = resolve(child);
                    return copy;
                }
                if (!value.is_string()) return value;
                const auto& text = value.get_ref<const std::string&>();
                if (text.empty() || text[0] != '$') return value;
                if (text.starts_with("$$")) return text.substr(1);
                const auto dot = std::min(text.find('.'), text.size());
                const auto key = text.substr(1, dot - 1);
                auto index = results.size();
                if (const auto found = names.find(key); found != names.end()) index = found->second;
                else if (!key.empty() && key.size() < 5 && std::ranges::all_of(key, [](unsigned char c) { return std::isdigit(c); }))
                    index = static_cast<std::size_t>(std::stoul(key));
                if (index >= results.size()) throw Error("BatchReference", text + " does not name an earlier step");
                const Json* target = &results[index];
                for (auto start = dot; start < text.size();) {
                    const auto end = std::min(text.find('.', start + 1), text.size());
                    const auto part = text.substr(start + 1, end - start - 1);
                    if (target->is_array() && !part.empty() && part.size() < 8 &&
                        std::ranges::all_of(part, [](unsigned char c) { return std::isdigit(c); }) && std::stoul(part) < target->size())
                        target = &(*target)[std::stoul(part)];
                    else if (target->is_object() && target->contains(part)) target = &target->at(part);
                    else throw Error("BatchReference", text + " is missing from that result");
                    start = end;
                }
                return *target;
            };
            for (std::size_t i = 0; i < operations.size(); ++i) {
                context.cancellation.check();
                const auto tool = operations[i].at("tool").get<std::string>();
                const auto fail = [&](const std::string& code, const std::string& reason) {
                    return Error("BatchFailed", "Step " + std::to_string(i) + " (" + tool + ") failed with " + code + ": " + reason +
                                 ". Nothing was applied");
                };
                try {
                    const auto input = resolve(operations[i].value("arguments", Json::object()));
                    if (input.value("live", false)) throw Error("BatchTool", "Start live links outside a batch");
                    results.push_back(work.tools_.invoke(tool, input, context));
                } catch (const Error& e) {
                    if (e.code == "Cancelled") throw;
                    throw fail(e.code, e.what());
                } catch (const std::exception& e) { throw fail("Error", e.what()); }
                if (operations[i].contains("as") && !names.emplace(operations[i].at("as").get<std::string>(), i).second)
                    throw fail("BatchReference", "This step name is already used");
            }
            const bool dry = params.value("dry_run", false);
            const bool changed = work.scene_.revision != base.revision;
            if (!dry) {
                std::lock_guard serial(edit_mutex_);
                const auto after = describe_view(work.viewport_);
                if (changed && !publish(base, work.scene_))
                    throw Error("SceneChanged", "The scene was edited during the batch. Nothing was applied, run it again");
                std::lock_guard lock(mutex_);
                next_id_ = std::max(next_id_.load(), work.next_id_.load());
                if (after != view) viewport_ = work.viewport_;
                if (!exchange_assets_) exchange_assets_ = work.exchange_assets_;
            }
            auto replies = Json::array();
            for (auto& result : results) {
                if (!params.value("full_results", false) && result.is_object() && result.contains("source") && result.contains("material")) {
                    Json brief;
                    for (const auto* key : {"id", "name", "triangles", "measure", "boolean", "unwrap"})
                        if (result.contains(key)) brief[key] = std::move(result.at(key));
                    replies.push_back(std::move(brief));
                } else replies.push_back(std::move(result));
            }
            return Json{{"applied", !dry && changed}, {"steps", operations.size()}, {"results", std::move(replies)}};
        }, {}});
#include "session_contacts.inl"
}
