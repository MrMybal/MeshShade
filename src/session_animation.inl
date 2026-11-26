// SPDX-License-Identifier: GPL-3.0-or-later

void Session::register_animation() {
    auto add = [&](const char* name, const char* description, Json fields, std::vector<std::string> required,
                   bool read_only, auto handler) {
        tools_.add({name, description, arguments(std::move(fields), std::move(required)), {{"type", "object"}},
                    read_only, std::move(handler), {}});
    };
    add("animation.inspect", "Read the timeline range, active frame and all object transform tracks.", empty, {}, true,
        [this](const Json&, const auto&) {
            std::lock_guard lock(mutex_);
            auto result = describe_range(scene_.animation);
            result["frame"] = viewport_.animation_frame;
            auto tracks = Json::array();
            for (const auto& object : scene_.objects) {
                if (!object.keys) continue;
                auto keys = Json::array();
                for (const auto& key : *object.keys) keys.push_back(describe_key(key));
                tracks.push_back({{"id", object.id}, {"name", object.name}, {"keys", std::move(keys)}});
            }
            result["tracks"] = std::move(tracks);
            return result;
        });
    add("animation.configure", "Set the playback and export range and frame rate.",
        {{"first", animation_frame_schema}, {"last", animation_frame_schema},
         {"fps", {{"type", "integer"}, {"minimum", 1}, {"maximum", 120}}}}, {}, false,
        [this](const Json& params, const auto&) {
            std::lock_guard lock(mutex_);
            auto next = scene_;
            next.animation.first = params.value("first", scene_.animation.first);
            next.animation.last = params.value("last", scene_.animation.last);
            next.animation.fps = params.value("fps", scene_.animation.fps);
            if (next.animation.first > next.animation.last)
                throw Error("AnimationRange", "The first frame must be before or equal to the last");
            auto result = describe_range(next.animation);
            if (next.animation != scene_.animation) commit(std::move(next));
            return result;
        });
    add("animation.frame", "Evaluate the absolute transform of one object or all animated objects at a frame.",
        {{"id", id_schema}, {"frame", animation_frame_schema}}, {"frame"}, true,
        [this](const Json& params, const auto&) {
            const auto scene = snapshot();
            const auto frame = params.at("frame").get<int>();
            auto objects = Json::array();
            const auto append = [&](const Object& object) {
                auto result = describe_pose(evaluate_animation(object, frame));
                result["id"] = object.id;
                objects.push_back(std::move(result));
            };
            if (params.contains("id")) append(find_object(scene, params));
            else for (const auto& object : scene.objects) if (object.keys) append(object);
            return Json{{"frame", frame}, {"objects", std::move(objects)}};
        });
    auto key_fields = Json{{"id", id_schema}, {"frame", animation_frame_schema}};
    auto pose_fields = key_fields;
    pose_fields.update({{"position", vec_schema()}, {"rotation", vec_schema(-36000, 36000)},
        {"scale", vec_schema(.001f, 1000)}, {"interpolation", {{"enum", interpolation_names}}}, {"ease", easing_schema}});
    pose_fields["expected_document_stamp"] = {{"type", "integer"}, {"minimum", 0}};
    add("animation.key_set", "Insert or replace a keyframe, including interpolation to the following key.",
        std::move(pose_fields), {"id", "frame"}, false, [this](const Json& params, const auto&) {
            std::lock_guard lock(mutex_);
            if (params.value("expected_document_stamp", scene_.document_stamp) != scene_.document_stamp)
                throw Error("SceneChanged", "The document changed during the edit");
            auto next = scene_;
            auto& object = find_object(next, params);
            if (object.design) throw Error("AnimationObject", "Bake an engineering or procedural design before animating it");
            const auto frame = params.at("frame").get<int>();
            auto keys = object.keys ? std::make_shared<std::vector<TransformKey>>(*object.keys) :
                                      std::make_shared<std::vector<TransformKey>>();
            const auto position = std::ranges::lower_bound(*keys, frame, {}, &TransformKey::frame);
            const bool existing = position != keys->end() && position->frame == frame;
            TransformKey key{frame, read_pose(params, evaluate_animation(object, frame)),
                             existing ? position->interpolation : KeyInterpolation::linear,
                             read_easing(params, existing ? position->ease : default_easing)};
            if (params.contains("interpolation")) key.interpolation = interpolation(params.at("interpolation"));
            if (existing) *position = key;
            else keys->insert(position, key);
            object.keys = std::move(keys);
            commit(std::move(next));
            return describe_key(key);
        });
    for (const auto move : {false, true}) {
        auto fields = key_fields;
        if (move) fields["to"] = animation_frame_schema;
        add(move ? "animation.key_move" : "animation.key_remove",
            move ? "Move one keyframe without replacing any key at its destination." : "Remove one keyframe.",
            std::move(fields), move ? std::vector<std::string>{"id", "frame", "to"} :
                                      std::vector<std::string>{"id", "frame"}, false,
            [this, move](const Json& params, const auto&) {
                std::lock_guard lock(mutex_);
                auto next = scene_;
                auto& object = find_object(next, params);
                if (!object.keys) throw Error("AnimationKey", "This object has no animation track");
                auto keys = std::make_shared<std::vector<TransformKey>>(*object.keys);
                const auto index = std::ranges::find(*keys, params.at("frame").get<int>(), &TransformKey::frame);
                if (index == keys->end()) throw Error("AnimationKey", "No key exists at the requested frame");
                auto result = describe_key(*index);
                if (move) {
                    const auto target = params.at("to").get<int>();
                    if (target == index->frame) return result;
                    if (std::ranges::find(*keys, target, &TransformKey::frame) != keys->end())
                        throw Error("AnimationKey", "A key already exists at that frame");
                    index->frame = target;
                    result["frame"] = target;
                    std::ranges::sort(*keys, {}, &TransformKey::frame);
                } else keys->erase(index);
                object.keys = keys->empty() ? nullptr : std::move(keys);
                commit(std::move(next));
                return result;
            });
    }
    add("animation.apply_pose", "Set the object's rest placement to the transform at one keyframe time.",
        key_fields, {"id", "frame"}, false, [this](const Json& params, const auto&) {
            std::lock_guard lock(mutex_);
            auto next = scene_;
            auto& object = find_object(next, params);
            if (!object.keys) throw Error("AnimationKey", "This object has no animation track");
            const auto pose = evaluate_animation(object, params.at("frame").get<int>());
            set_object_pose(object, pose);
            commit(std::move(next));
            return describe_pose(pose);
        });
}
