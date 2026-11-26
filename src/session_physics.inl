// SPDX-License-Identifier: GPL-3.0-or-later

void Session::register_physics() {
    const Json frame{{"type", "integer"}, {"minimum", 1}, {"maximum", physics_max_frames}};
    const auto int_field = [](int low, int high) {
        return Json{{"type", "integer"}, {"minimum", low}, {"maximum", high}};
    };
    tools_.add({"physics.configure", "Assign a rigid body, collision surface, cloth, soft body, particle or fluid role.",
        arguments({{"id", id_schema}, {"body", physics_body_schema()}}, {"id", "body"}), {{"type", "object"}}, false,
        [this](const Json& params, const cymcp::CallContext&) {
            const auto& body = params.at("body");
            std::lock_guard lock(mutex_);
            auto next = scene_;
            auto& object = find_object(next, params);
            const auto kind = body.at("kind").get<std::string>();
            if (kind == "none") {
                if (!object.body) return describe(object);
                object.body.reset();
            } else {
                if (object.array_count != 1)
                    throw Error("PhysicsActor", "Use an individual object for each simulation actor");
                if (body.contains("joint_target")) {
                    if (kind != "rigid") throw Error("PhysicsJoint", "Joints are available on rigid bodies");
                    const auto id = body.at("joint_target").get<std::uint64_t>();
                    const auto target = std::ranges::find(next.objects, id, &Object::id);
                    if (id == object.id || target == next.objects.end() || !target->body ||
                        (target->body->at("kind") != "rigid" && target->body->at("kind") != "collider"))
                        throw Error("PhysicsJoint", "Choose a different rigid body or collider as the joint target");
                }
                if (object.body && *object.body == body) return describe(object);
                object.body = std::make_shared<Json>(body);
            }
            auto result = describe(object);
            commit(std::move(next));
            return result;
        }, {}});

    tools_.add({"physics.inspect", "Read configured actors, the cache range and current frame.",
        arguments(Json::object(), {}), {{"type", "object"}}, true,
        [this](const Json&, const cymcp::CallContext&) {
            std::lock_guard lock(mutex_);
            auto actors = Json::array();
            for (const auto& object : scene_.objects) if (object.body)
                actors.push_back({{"id", object.id}, {"name", object.name}, {"body", *object.body}});
            return Json{{"actors", std::move(actors)}, {"frame", viewport_.physics_frame},
                        {"cache", scene_.physics ? describe_physics_cache(*scene_.physics) : Json(nullptr)}};
        }, {}});

    tools_.add({"physics.bake", "Simulate the configured scene and commit the complete frame cache for playback.",
        arguments({{"frames", int_field(2, physics_max_frames)}, {"fps", int_field(12, 60)},
                   {"substeps", int_field(1, 25)}, {"iterations", int_field(1, 100)},
                   {"gravity", vec_schema(-50, 50)}, {"wind", vec_schema(-100, 100)}}, {}),
        {{"type", "object"}}, false,
        [this](const Json& params, const cymcp::CallContext& context) {
            const auto before = snapshot();
            const auto frames = params.value("frames", 96);
            const auto fps = params.value("fps", 24);
            const auto steps = params.value("substeps", 6);
            const auto iterations = params.value("iterations", 24);
            const auto gravity = params.value("gravity", array(vec3(0, 0, -9.81f)));
            const auto wind = params.value("wind", array(vec3(0)));
            auto actors = Json::array();
            std::size_t raw_points = 0, sampled_points = 0;
            int animated = 0, domains = 0, emitters = 0;
            for (const auto& object : before.objects) {
                if (!object.body) continue;
                if (object.array_count != 1)
                    throw Error("PhysicsActor", "Remove repetition from the configured simulation actor");
                const auto& kind = object.body->at("kind");
                  const auto count = effective_mesh(object)->vertices.size();
                raw_points += count;
                if (kind == "fluid_domain") ++domains;
                if (kind == "fluid_source") ++emitters;
                if (kind != "collider" && kind != "fluid_source") ++animated;
                if (kind == "cloth" || kind == "soft") sampled_points += count * frames;
                if (kind == "particles") sampled_points += object.body->value("particle_count", 160u) * frames;
                if (actors.size() >= 64 || raw_points > 120'000 || sampled_points > physics_max_samples)
                    throw Error("PhysicsBudget", "Reduce the frame range, actor count or simulation mesh resolution");
                auto entry = mesh_json(*effective_mesh(object));
                entry.erase("uv");
                entry.erase("mask");
                entry["id"] = object.id;
                entry["name"] = object.name;
                entry["body"] = *object.body;
                entry["position"] = array(object.position);
                actors.push_back(std::move(entry));
            }
            if (!animated) throw Error("PhysicsActor", "Configure at least one active simulation actor");
            if (domains > 1 || ((domains != 0) != (emitters != 0)))
                throw Error("PhysicsFluid", "Configure one fluid domain and at least one matching fluid source");
            if (domains && frames > 60) throw Error("PhysicsBudget", "Fluid bakes support up to 60 frames");
            const auto blender = blender_executable();
            if (blender.empty()) throw Error("BlenderNotFound", "Install Blender to bake the physics scene");
            auto data = run_worker(resources_, "blender_physics.py",
                {{"frames", frames}, {"fps", fps}, {"substeps", steps}, {"iterations", iterations},
                 {"gravity", gravity}, {"wind", wind}, {"actors", std::move(actors)}}, context, blender);
            auto cache = read_physics_cache(before, data);
            std::lock_guard lock(mutex_);
            context.cancellation.check();
            if (!same_physics_inputs(before, scene_) || before.physics != scene_.physics)
                throw Error("SceneChanged", "The simulation actors or cache changed during the bake");
            auto next = scene_;
            next.physics = std::move(cache);
            commit(std::move(next));
            viewport_.physics_frame = 1;
            return describe_physics_cache(*scene_.physics);
        }, {}});

    tools_.add({"physics.frame", "Inspect one cached frame, including optionally the evaluated mesh of an actor.",
        arguments({{"frame", frame}, {"id", id_schema}, {"mesh", {{"type", "boolean"}}}}, {"frame"}),
        {{"type", "object"}}, true,
        [this](const Json& params, const cymcp::CallContext&) {
            const auto before = snapshot();
            const auto index = params.at("frame").get<int>();
            if (!before.physics || index > before.physics->frames)
                throw Error("PhysicsFrame", "The requested frame is not in a simulation cache");
            const auto id = params.value("id", 0ULL);
            const bool include_mesh = params.value("mesh", false);
            auto result = Json::array();
            for (const auto& track : before.physics->tracks) {
                if (id && id != track.id) continue;
                auto actor = find_object(before, Json{{"id", track.id}});
                apply_physics_sample(actor, track, index);
                auto out = Json{{"id", track.id}, {"kind", track.kind}, {"position", array(actor.position)},
                                {"vertices", actor.mesh->vertices.size()}};
                const auto& pose = track.samples[static_cast<std::size_t>(index - 1)];
                if (track.kind == "rigid") out["rotation"] = {pose.rotation.w, pose.rotation.x, pose.rotation.y, pose.rotation.z};
                if (include_mesh) out["mesh"] = mesh_json(*actor.mesh);
                result.push_back(std::move(out));
            }
            if (result.empty()) throw Error("PhysicsActor", "The object has no animated track");
            return Json{{"frame", index}, {"actors", std::move(result)}};
        }, {}});

    tools_.add({"physics.apply", "Apply one simulated pose to the document as an undoable mesh edit.",
        arguments({{"frame", frame}, {"id", id_schema}}, {"frame"}), {{"type", "object"}}, false,
        [this](const Json& params, const cymcp::CallContext&) {
            std::lock_guard lock(mutex_);
            auto next = scene_;
            const auto index = params.at("frame").get<int>();
            if (!next.physics || index > next.physics->frames)
                throw Error("PhysicsFrame", "The requested frame is not in a simulation cache");
            const auto id = params.value("id", 0ULL);
            int applied = 0;
            for (const auto& track : next.physics->tracks) {
                if (id && id != track.id) continue;
                auto& actor = find_object(next, Json{{"id", track.id}});
                if (track.kind == "fluid_domain" && track.samples[static_cast<std::size_t>(index - 1)].vertices.empty())
                    continue;
                if (apply_physics_sample(actor, track, index)) {
                    actor.body.reset();
                    ++applied;
                }
            }
            if (!applied) throw Error("PhysicsActor", "The object has no animated track");
            next.physics.reset();
            commit(std::move(next));
            return Json{{"frame", index}, {"applied", applied}};
        }, {}});

    tools_.add({"physics.clear", "Clear the baked simulation while retaining actor settings.",
        arguments(Json::object(), {}), {{"type", "object"}}, false,
        [this](const Json&, const cymcp::CallContext&) {
            std::lock_guard lock(mutex_);
            if (!scene_.physics) return Json{{"cleared", false}};
            auto next = scene_;
            next.physics.reset();
            commit(std::move(next));
            return Json{{"cleared", true}};
        }, {}});
}
