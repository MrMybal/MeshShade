// SPDX-License-Identifier: GPL-3.0-or-later

void Session::register_rig() {
    auto add = [&](const char* name, const char* description, Json fields, std::vector<std::string> required,
                   bool read_only, auto handler) {
        fields["id"] = id_schema;
        required.push_back("id");
        tools_.add({name, description, arguments(std::move(fields), std::move(required)), {{"type", "object"}},
                    read_only, std::move(handler), {}});
    };
    const auto require_rig = [](const Object& object) -> const Rig& {
        if (!object.rig) throw Error("RigMissing", "The selected mesh does not have an armature");
        return *object.rig;
    };
    const auto edit = [&](const char* name, const char* description, Json fields, std::vector<std::string> required,
                          auto handler) {
        add(name, description, std::move(fields), std::move(required), false,
            [this, handler = std::move(handler)](const Json& args, const cymcp::CallContext& context) {
                std::lock_guard lock(mutex_);
                const auto expected = args.value("expected_document_stamp", scene_.document_stamp);
                if (scene_.document_stamp != expected) throw Error("SceneChanged", "The document changed during the edit");
                auto next = scene_;
                auto& object = find_object(next, args);
                if (object.design) throw Error("RigObject", "Bake the design to a mesh before rigging it");
                auto result = handler(object, args, context);
                if (object.rig != find_object(scene_, args).rig) commit(std::move(next));
                return result;
            });
    };
    add("rig.inspect", "Read an object's armature hierarchy, rest bones, poses and keyframes.",
        empty, {}, true, [this](const Json& args, const auto&) {
            const auto scene = snapshot();
            const auto& object = find_object(scene, args);
            return object.rig ? describe_rig(*object.rig, false) : Json{{"bones", Json::array()}, {"bound", false}};
        });
    const Json bone_fields{{"parent", bone_parent_schema}, {"name", bone_name_schema}, {"head", vec_schema()},
                           {"tail", vec_schema()}, {"roll", numeric(-36000, 36000)}};
    edit("rig.bone_add", "Create an armature bone. Head and tail are in the mesh's rest coordinates.",
        bone_fields, {"name", "head", "tail"}, [](Object& object, const Json& args, const auto&) {
            auto rig = object.rig ? std::make_shared<Rig>(*object.rig) : std::make_shared<Rig>();
            if (rig->bones.size() >= max_bones || rig->next_id > 65535)
                throw Error("RigBones", "The armature has reached its bone limit");
            Bone bone;
            bone.id = rig->next_id++;
            bone.name = args.at("name").get<std::string>();
            bone.head = vector(args.at("head"));
            bone.tail = vector(args.at("tail"));
            bone.parent = args.value("parent", BoneId{});
            bone.roll = args.value("roll", 0.f);
            rig->bones.push_back(bone);
            validate_bones(*rig);
            object.rig = std::move(rig);
            return describe_bone(bone);
        });
    auto rest_fields = bone_fields;
    rest_fields["bone"] = bone_id_schema;
    edit("rig.bone_set", "Edit a rest bone, including its position, roll, name and parent.",
         std::move(rest_fields), {"bone"}, [require_rig](Object& object, const Json& args, const auto&) {
            auto rig = std::make_shared<Rig>(require_rig(object));
            auto& bone = find_bone(*rig, args.at("bone").get<BoneId>());
            bone.name = args.value("name", bone.name);
            bone.parent = args.value("parent", bone.parent);
            bone.roll = args.value("roll", bone.roll);
            if (args.contains("head")) bone.head = vector(args.at("head"));
            if (args.contains("tail")) bone.tail = vector(args.at("tail"));
            validate_bones(*rig);
            auto result = describe_bone(bone);
            object.rig = std::move(rig);
            return result;
        });
    const Json bone_selector{{"bone", bone_id_schema}};
    edit("rig.bone_remove", "Remove a bone, reparent its children and redistribute its skin influences.",
         bone_selector, {"bone"}, [require_rig](Object& object, const Json& args, const auto&) {
            auto rig = std::make_shared<Rig>(require_rig(object));
            const auto id = args.at("bone").get<BoneId>();
            const auto parent = find_bone(*rig, id).parent;
            std::erase_if(rig->bones, [id](const Bone& bone) { return bone.id == id; });
            if (rig->bones.empty()) {
                object.rig.reset();
                return Json{{"removed", id}, {"bones", 0}};
            }
            for (auto& bone : rig->bones) if (bone.parent == id) bone.parent = parent;
            if (rig->skin) {
                auto weights = std::make_shared<std::vector<SkinWeights>>(*rig->skin);
                for (auto& row : *weights) {
                    if (skin_weight(row, id) == 0) continue;
                    set_skin_weight(row, id, 0, parent ? parent : rig->bones.front().id, rig->max_influences);
                }
                rig->skin = std::move(weights);
            }
            object.rig = std::move(rig);
            return Json{{"removed", id}, {"bones", object.rig->bones.size()}};
        });
    edit("rig.bind", "Bind the mesh to its armature with four or eight normalized distance-based bone influences per vertex.",
         {{"falloff", numeric(.25f, 12.f)}, {"max_influences", {{"enum", {4, 8}}}}}, {}, [require_rig](Object& object, const Json& args, const auto&) {
            auto rig = std::make_shared<Rig>(require_rig(object));
            rig->max_influences = args.value("max_influences", 4u);
            rig->skin = std::make_shared<std::vector<SkinWeights>>(bind_skin(*object.mesh, *rig, args.value("falloff", 3.f)));
            const auto count = rig->skin->size();
            object.rig = std::move(rig);
            return Json{{"bound", true}, {"vertices", count}};
        });
    edit("rig.unbind", "Remove skin weights while keeping the armature and its animation.",
         empty, {}, [require_rig](Object& object, const Json&, const auto&) {
            const auto& current = require_rig(object);
            if (current.skin) {
                auto rig = std::make_shared<Rig>(current);
                rig->skin.reset();
                object.rig = std::move(rig);
            }
            return Json{{"bound", false}};
        });
    const Json vertex{{"type", "integer"}, {"minimum", 0}, {"maximum", 499999}};
    add("rig.weights_read", "Read a page of normalized vertex weights as alternating bone IDs and weights.",
        {{"offset", vertex}, {"limit", {{"type", "integer"}, {"minimum", 1}, {"maximum", 8192}}}}, {}, true,
        [this, require_rig](const Json& args, const auto&) {
            const auto scene = snapshot();
            const auto& rig = require_rig(find_object(scene, args));
            if (!rig.skin) throw Error("RigUnbound", "Bind the mesh before reading weights");
            const auto offset = args.value("offset", std::size_t{0});
            const auto end = std::min(offset + args.value("limit", std::size_t{1024}), rig.skin->size());
            auto rows = Json::array();
            for (auto i = offset; i < end; ++i) rows.push_back(describe_skin_row(rig.skin->at(i)));
            return Json{{"offset", offset}, {"total", rig.skin->size()}, {"weights", std::move(rows)}};
        });
    const Json assignment{{"type", "object"}, {"properties", {{"vertex", vertex}, {"weights", skin_row_schema}}},
                          {"required", {"vertex", "weights"}}, {"additionalProperties", false}};
    edit("rig.weights_set", "Set and normalize the influences of specific vertices in a bound mesh.",
        {{"vertices", {{"type", "array"}, {"minItems", 1}, {"maxItems", 100000}, {"items", assignment}}}},
        {"vertices"}, [require_rig](Object& object, const Json& args, const auto&) {
            auto rig = std::make_shared<Rig>(require_rig(object));
            if (!rig->skin) throw Error("RigUnbound", "Bind the mesh before setting weights");
            auto weights = std::make_shared<std::vector<SkinWeights>>(*rig->skin);
            for (const auto& assignment : args.at("vertices")) {
                const auto index = assignment.at("vertex").get<std::size_t>();
                if (index >= weights->size()) throw Error("InvalidVertex", "Vertex index is outside the rest mesh");
                (*weights)[index] = read_skin_row(assignment.at("weights"), *rig);
                if (assignment.at("weights").size() > 8) rig->max_influences = 8;
            }
            rig->skin = std::move(weights);
            object.rig = std::move(rig);
            return Json{{"updated", args.at("vertices").size()}};
        });
    const Json dab{{"type", "object"}, {"properties", {{"center", vec_schema()}, {"pressure", numeric(0, 1)}}},
                   {"required", {"center"}}, {"additionalProperties", false}};
    edit("rig.weight_stroke", "Paint a normalized bone influence on the rest mesh as one undoable stroke.",
        {{"bone", bone_id_schema}, {"radius", numeric(.001f, 10000.f)}, {"strength", numeric(-1.f, 1.f)},
         {"dabs", {{"type", "array"}, {"minItems", 1}, {"maxItems", 4096}, {"items", dab}}},
         {"expected_document_stamp", {{"type", "integer"}, {"minimum", 0}}}},
        {"bone", "radius", "strength", "dabs"},
        [require_rig](Object& object, const Json& args, const auto&) {
            auto rig = std::make_shared<Rig>(require_rig(object));
            if (!rig->skin) throw Error("RigUnbound", "Bind the mesh before painting weights");
            const auto bone = args.at("bone").get<BoneId>();
            const auto parent = find_bone(*rig, bone).parent;
            const auto fallback = std::ranges::find_if(rig->bones, [bone](const Bone& candidate) { return candidate.id != bone; });
            const BoneId other = parent ? parent : fallback == rig->bones.end() ? 0 : fallback->id;
            auto weights = std::make_shared<std::vector<SkinWeights>>(*rig->skin);
            std::vector<BrushDab> dabs;
            for (const auto& point : args.at("dabs"))
                dabs.push_back({vector(point.at("center")), point.value("pressure", 1.f)});
            const auto changed = paint_skin(*object.mesh, *weights, bone, other, dabs,
                args.at("radius").get<float>(), args.at("strength").get<float>(), rig->max_influences);
            if (changed) {
                rig->skin = std::move(weights);
                object.rig = std::move(rig);
            }
            return Json{{"changed", changed}};
        });
    auto pose_fields = bone_selector;
    pose_fields.update({{"position", vec_schema()}, {"rotation", vec_schema(-36000, 36000)}, {"scale", vec_schema(.001f, 1000.f)}});
    edit("rig.pose_set", "Set the bone's default local pose when it has no active key track.",
        pose_fields, {"bone"}, [require_rig](Object& object, const Json& args, const auto&) {
            auto rig = std::make_shared<Rig>(require_rig(object));
            auto& bone = find_bone(*rig, args.at("bone").get<BoneId>());
            bone.pose = read_pose(args, bone.pose);
            auto result = describe_pose(bone.pose);
            object.rig = std::move(rig);
            return result;
        });
    pose_fields["frame"] = animation_frame_schema;
    pose_fields["interpolation"] = {{"enum", interpolation_names}};
    pose_fields["ease"] = easing_schema;
    pose_fields["expected_document_stamp"] = {{"type", "integer"}, {"minimum", 0}};
    edit("rig.key_set", "Set a bone's local transform key at one frame.",
        std::move(pose_fields), {"bone", "frame"}, [require_rig](Object& object, const Json& args, const auto&) {
            auto rig = std::make_shared<Rig>(require_rig(object));
            auto& bone = find_bone(*rig, args.at("bone").get<BoneId>());
            auto keys = bone.keys ? std::make_shared<std::vector<TransformKey>>(*bone.keys) :
                                    std::make_shared<std::vector<TransformKey>>();
            const auto frame = args.at("frame").get<int>();
            const auto it = std::ranges::lower_bound(*keys, frame, {}, &TransformKey::frame);
            const bool exists = it != keys->end() && it->frame == frame;
            TransformKey key{frame, read_pose(args, evaluate_track(bone.pose, *keys, frame)),
                             exists ? it->interpolation : KeyInterpolation::linear,
                             read_easing(args, exists ? it->ease : default_easing)};
            if (args.contains("interpolation")) key.interpolation = interpolation(args.at("interpolation"));
            if (exists) *it = key;
            else keys->insert(it, key);
            bone.keys = std::move(keys);
            object.rig = std::move(rig);
            return describe_key(key);
        });
    for (const bool move : {false, true}) {
        auto fields = bone_selector;
        fields["frame"] = animation_frame_schema;
        if (move) fields["to"] = animation_frame_schema;
        edit(move ? "rig.key_move" : "rig.key_remove", move ? "Move a bone key to an unused frame." : "Remove a bone key.",
            std::move(fields), move ? std::vector<std::string>{"bone", "frame", "to"} : std::vector<std::string>{"bone", "frame"},
            [require_rig, move](Object& object, const Json& args, const auto&) {
                auto rig = std::make_shared<Rig>(require_rig(object));
                auto& bone = find_bone(*rig, args.at("bone").get<BoneId>());
                if (!bone.keys) throw Error("AnimationKey", "This bone has no keyframes");
                auto keys = std::make_shared<std::vector<TransformKey>>(*bone.keys);
                const auto it = std::ranges::find(*keys, args.at("frame").get<int>(), &TransformKey::frame);
                if (it == keys->end()) throw Error("AnimationKey", "No bone key at this frame");
                auto result = describe_key(*it);
                if (move) {
                    const auto target = args.at("to").get<int>();
                    if (it->frame == target) return result;
                    if (std::ranges::find(*keys, target, &TransformKey::frame) != keys->end())
                        throw Error("AnimationKey", "A bone key already exists at that frame");
                    it->frame = target;
                    result["frame"] = target;
                    std::ranges::sort(*keys, {}, &TransformKey::frame);
                } else keys->erase(it);
                bone.keys = keys->empty() ? nullptr : std::move(keys);
                object.rig = std::move(rig);
                return result;
            });
    }
    add("rig.frame", "Evaluate bone endpoints and optionally the deformed local mesh at a frame.",
        {{"frame", animation_frame_schema}, {"mesh", {{"type", "boolean"}}}}, {"frame"}, true,
        [this, require_rig](const Json& args, const auto&) {
            const auto scene = snapshot();
            const auto& object = find_object(scene, args);
            const auto& rig = require_rig(object);
            const auto frame = args.at("frame").get<int>();
            const auto joints = evaluate_rig(rig, frame);
            Json result{{"frame", frame}, {"bones", Json::array()}};
            for (std::size_t i = 0; i < joints.size(); ++i) {
                const auto& bone = rig.bones[i];
                const auto length = glm::length(bone.tail - bone.head);
                result["bones"].push_back({{"bone", bone.id}, {"head", array(vec3(joints[i].pose[3]))},
                    {"tail", array(vec3(joints[i].pose * glm::vec4(0, length, 0, 1)))}});
            }
            if (args.value("mesh", false)) {
                const auto& source = modified_mesh(object);
                const auto mesh = deform_skin(*source, object.modifier_rig ? *object.modifier_rig : rig, frame);
                result["mesh"] = mesh_json(mesh ? *mesh : *source);
            }
            return result;
        });
    const Json chain_length{{"type", "integer"}, {"minimum", 1}, {"maximum", 16}};
    edit("rig.solve_ik", "Solve the selected bone tip toward a mesh-local target and key the affected chain.",
        {{"bone", bone_id_schema}, {"target", vec_schema()}, {"frame", animation_frame_schema}, {"links", chain_length},
         {"iterations", {{"type", "integer"}, {"minimum", 1}, {"maximum", 128}}},
         {"tolerance", numeric(.00001f, 1000.f)}}, {"bone", "target", "frame"},
        [require_rig](Object& object, const Json& args, const auto&) {
            auto rig = std::make_shared<Rig>(require_rig(object));
            const auto end = args.at("bone").get<BoneId>();
            find_bone(*rig, end);
            const auto frame = args.at("frame").get<int>();
            const auto tolerance = args.value("tolerance", .001f);
            auto solution = solve_ik(*rig, end, vector(args.at("target")), frame, args.value("links", 2),
                                     args.value("iterations", 48), tolerance);
            for (const auto& [id, pose] : solution.poses) {
                auto& bone = find_bone(*rig, id);
                auto keys = bone.keys ? std::make_shared<std::vector<TransformKey>>(*bone.keys) :
                                        std::make_shared<std::vector<TransformKey>>();
                const auto it = std::ranges::lower_bound(*keys, frame, {}, &TransformKey::frame);
                if (it != keys->end() && it->frame == frame) it->pose = pose;
                else keys->insert(it, TransformKey{frame, pose, KeyInterpolation::linear});
                bone.keys = std::move(keys);
            }
            object.rig = std::move(rig);
            return Json{{"tip", array(solution.tip)}, {"residual", solution.error}, {"reached", solution.error <= tolerance},
                        {"keys", solution.poses.size()}};
        });
}
