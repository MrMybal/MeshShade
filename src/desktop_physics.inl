// SPDX-License-Identifier: GPL-3.0-or-later

    void seek_simulation(int frame) {
        if (invoke("view.set", {{"physics_frame", frame}})) orbit.physics_frame = frame;
    }

    void tick_simulation(const Scene& scene) {
        if (mode != Mode::physics || !scene.physics) {
            simulation_playing = false;
            return;
        }
        if (simulation_setup_cache.lock() != scene.physics) {
            simulation_setup_cache = scene.physics;
            simulation_frames = scene.physics->frames;
            simulation_fps = scene.physics->fps;
            const auto& settings = scene.physics->settings;
            simulation_substeps = settings.at("substeps").get<int>();
            simulation_iterations = settings.at("iterations").get<int>();
            const auto& gravity = settings.at("gravity");
            const auto& wind = settings.at("wind");
            for (int axis = 0; axis < 3; ++axis) {
                simulation_gravity[axis] = gravity[axis].get<float>();
                simulation_wind[axis] = wind[axis].get<float>();
            }
        }
        if (!simulation_playing) return;
        const double now = glfwGetTime();
        const auto advance = std::min(scene.physics->frames,
            static_cast<int>((now - simulation_tick) * scene.physics->fps));
        if (advance < 1) return;
        simulation_tick += static_cast<double>(advance) / scene.physics->fps;
        const auto frame = (std::max(1, orbit.physics_frame) - 1 + advance) % scene.physics->frames + 1;
        seek_simulation(frame);
    }

    const Scene& displayed_simulation(const Scene& scene) {
        if (mode != Mode::physics || !scene.physics || !orbit.physics_frame) {
            simulation_preview.reset();
            return scene;
        }
        if (!simulation_preview || scene.revision != simulation_revision || orbit.physics_frame != simulation_preview_frame) {
            simulation_preview = sample_physics(scene, orbit.physics_frame);
            simulation_revision = scene.revision;
            simulation_preview_frame = orbit.physics_frame;
        }
        return *simulation_preview;
    }

    bool has_fluid_domain(const Scene& scene) const {
        return std::ranges::any_of(scene.objects, [](const Object& actor) {
            return actor.body && actor.body->at("kind") == "fluid_domain";
        });
    }

    void start_simulation(const Scene& scene) {
        simulation_playing = false;
        if (has_fluid_domain(scene)) simulation_frames = std::min(simulation_frames, 60);
        start_task("physics.bake", {{"frames", simulation_frames}, {"fps", simulation_fps},
                   {"substeps", simulation_substeps}, {"iterations", simulation_iterations},
                   {"gravity", coordinates(simulation_gravity)}, {"wind", coordinates(simulation_wind)}},
                   "Bake simulation");
    }

    void physics_timeline(const ViewRect& view, float height, const Scene& scene) {
        const ImVec2 pos{view.x, view.y + view.height};
        panel("##simulation-timeline", pos, {view.width, height}, ImGuiWindowFlags_NoScrollbar);
        ImGui::GetWindowDrawList()->AddLine(pos, {pos.x + view.width, pos.y}, cyui::palette().lineStrong);
        const auto* cache = scene.physics.get();
        if (!cache) {
            ImGui::BeginDisabled(file_job.valid());
            if (cyui::primaryButton("Bake simulation", {118, 31})) start_simulation(scene);
            ImGui::EndDisabled();
            ImGui::SameLine();
            label(job_tool == "physics.bake" && file_job.valid() ? "Computing frames..." : "Assign physics to objects in the inspector");
            ImGui::End();
            return;
        }
        const bool shortcut = ImGui::IsKeyPressed(ImGuiKey_Space) && !ImGui::GetIO().WantTextInput &&
            !ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopupId);
        if (cyui::primaryButton(simulation_playing ? "Pause" : "Play", {61, 29}) || shortcut) {
            simulation_playing = !simulation_playing;
            simulation_tick = glfwGetTime();
            if (!orbit.physics_frame) seek_simulation(1);
        }
        ImGui::SameLine(0, 5);
        if (cyui::ghostButton("Rest pose", {73, 29})) {
            simulation_playing = false;
            seek_simulation(0);
        }
        ImGui::SameLine(0, 10);
        auto frame = orbit.physics_frame;
        ImGui::SetNextItemWidth(-1);
        if (ImGui::SliderInt("##simulation-frame", &frame, 1, cache->frames, frame ? "Frame %d" : "Rest pose")) {
            simulation_playing = false;
            seek_simulation(frame);
        }
        ImGui::TextColored(cyui::vec(cyui::palette().textDim), "%d frames    %.2f s    %d fps",
                           cache->frames, static_cast<float>(cache->frames - 1) / static_cast<float>(cache->fps), cache->fps);
        ImGui::End();
    }

    void physics_tools(const Object* object, const Scene& scene) {
        constexpr const char* kinds[]{"none", "rigid", "collider", "cloth", "soft", "particles", "fluid_domain", "fluid_source"};
        constexpr const char* roles[]{"None", "Rigid body", "Static collider", "Cloth", "Soft body", "Particle emitter",
                                       "Fluid domain", "Fluid source"};
        constexpr const char* fluids[]{"liquid", "smoke", "fire"};
        constexpr const char* fluid_labels[]{"Liquid", "Smoke", "Smoke and fire"};
        constexpr const char* shapes[]{"convex", "box", "sphere", "mesh"};
        constexpr const char* shape_labels[]{"Convex hull", "Box", "Sphere", "Triangle mesh"};
        constexpr const char* pins[]{"none", "top_y", "top_z", "corners"};
        constexpr const char* pin_labels[]{"None", "Edge at +Y", "Edge at +Z", "Two +Y corners"};
        constexpr const char* joints[]{"fixed", "hinge", "point", "spring"};
        constexpr const char* joint_labels[]{"Fixed", "Hinge", "Ball joint", "Spring"};
        const auto index = [](const auto& values, const std::string& name) {
            const auto found = std::ranges::find_if(values, [&](const char* value) { return name == value; });
            return found == std::end(values) ? 0 : static_cast<int>(found - std::begin(values));
        };
        if (object) {
            if (actor_id != object->id || actor_settings != object->body) {
                actor_id = object->id;
                actor_settings = object->body;
                const auto body = actor_settings ? *actor_settings : Json::object();
                body_kind = index(kinds, body.value("kind", "none"));
                body_shape = index(shapes, body.value("shape", body_kind == 2 ? "mesh" : "convex"));
                body_pin = index(pins, body.value("pin", "none"));
                body_joint = index(joints, body.value("joint", "fixed"));
                joint_target = body.value("joint_target", std::uint64_t{});
                body_mass = body.value("mass", body_kind == 3 ? .3f : 1.f);
                body_friction = body.value("friction", .5f);
                body_bounce = body.value("bounce", .25f);
                body_damping = body.value("damping", .075f);
                body_stiffness = body.value("stiffness", .6f);
                body_pressure = body.value("pressure", 0.f);
                body_margin = body.value("margin", .015f);
                body_self_collision = body.value("self_collision", false);
                particle_count = body.value("particle_count", 160);
                particle_radius = body.value("particle_radius", .04f);
                particle_speed = body.value("particle_speed", 3.f);
                particle_spread = body.value("particle_spread", .4f);
                fluid_type = index(fluids, body.value("fluid_type", "liquid"));
                fluid_resolution = body.value("fluid_resolution", 24);
                fluid_threshold = body.value("fluid_threshold", .18f);
                fluid_density = body.value("fluid_density", .85f);
                fluid_temperature = body.value("fluid_temperature", 1.f);
                fluid_inflow = body.value("fluid_inflow", fluid_type != 0);
            }
            section_title("Physics body");
            ImGui::SetNextItemWidth(-1);
            if (ImGui::Combo("##body-role", &body_kind, roles, IM_ARRAYSIZE(roles))) {
                body_shape = body_kind == 2 ? 3 : 0;
                body_mass = body_kind == 3 ? .3f : 1.f;
            }
            Json body{{"kind", kinds[body_kind]}};
            const auto scalar = [&](const char* key, const char* title, float& value, float low, float high,
                                    float increment = .01f) {
                ImGui::PushID(key);
                property_label(title);
                ImGui::DragFloat("##slider", &value, increment, low, high, "%.3f", ImGuiSliderFlags_AlwaysClamp);
                ImGui::PopID();
                body[key] = value;
            };
            if (body_kind == 1 || body_kind == 2) {
                property_label("Collision shape");
                ImGui::Combo("##body-shape", &body_shape, shape_labels, IM_ARRAYSIZE(shape_labels));
                body["shape"] = shapes[body_shape];
                scalar("friction", "Friction", body_friction, 0, 1);
                scalar("bounce", "Restitution", body_bounce, 0, 1);
            }
            if (body_kind == 1 || body_kind == 3 || body_kind == 4)
                scalar("mass", "Mass (kg)", body_mass, .001f, 10000.f);
            if (body_kind >= 1 && body_kind <= 5) scalar("damping", "Damping", body_damping, 0, 1);
            if (body_kind >= 1 && body_kind <= 4) scalar("margin", "Margin (m)", body_margin, .001f, .5f, .001f);
            if (body_kind == 3 || body_kind == 4) {
                scalar("stiffness", "Stiffness", body_stiffness, 0, 1);
                property_label("Pin vertices");
                ImGui::Combo("##body-pin", &body_pin, pin_labels, IM_ARRAYSIZE(pin_labels));
                body["pin"] = pins[body_pin];
                ImGui::Checkbox("Self collision", &body_self_collision);
                body["self_collision"] = body_self_collision;
                if (body_kind == 3) scalar("pressure", "Pressure", body_pressure, 0, 100);
            }
            if (body_kind == 1 && ImGui::TreeNode("Rigid joint")) {
                property_label("Joint type");
                ImGui::Combo("##body-joint", &body_joint, joint_labels, IM_ARRAYSIZE(joint_labels));
                const auto target = std::ranges::find(scene.objects, joint_target, &Object::id);
                ImGui::SetNextItemWidth(-1);
                if (ImGui::BeginCombo("##joint-target", target == scene.objects.end() ? "No target" : target->name.c_str())) {
                    if (ImGui::Selectable("No target", joint_target == 0)) joint_target = 0;
                    for (const auto& actor : scene.objects) {
                        if (actor.id == object->id || !actor.body ||
                            (actor.body->at("kind") != "rigid" && actor.body->at("kind") != "collider")) continue;
                        ImGui::PushID(static_cast<int>(actor.id));
                        if (ImGui::Selectable(actor.name.c_str(), joint_target == actor.id)) joint_target = actor.id;
                        ImGui::PopID();
                    }
                    ImGui::EndCombo();
                }
                ImGui::TreePop();
            }
            if (body_kind == 1 && joint_target) {
                body["joint"] = joints[body_joint];
                body["joint_target"] = joint_target;
            }
            if (body_kind == 5) {
                property_label("Count");
                ImGui::SliderInt("##particle-count", &particle_count, 1, 1024);
                body["particle_count"] = particle_count;
                scalar("particle_radius", "Radius (m)", particle_radius, .003f, 2, .002f);
                scalar("particle_speed", "Speed (m/s)", particle_speed, 0, 50);
                scalar("particle_spread", "Spread", particle_spread, 0, 1);
                scalar("friction", "Friction", body_friction, 0, 1);
                scalar("bounce", "Restitution", body_bounce, 0, 1);
            }
            if (body_kind == 6 || body_kind == 7) {
                property_label("Fluid");
                if (ImGui::Combo("##fluid-type", &fluid_type, fluid_labels, IM_ARRAYSIZE(fluid_labels)))
                    fluid_inflow = fluid_type != 0;
                body["fluid_type"] = fluids[fluid_type];
                if (body_kind == 6) {
                    property_label("Grid resolution");
                    ImGui::SliderInt("##fluid-resolution", &fluid_resolution, 16, 48);
                    body["fluid_resolution"] = fluid_resolution;
                    if (fluid_type)
                        scalar("fluid_threshold", "Density surface", fluid_threshold, .01f, 1);
                } else {
                    ImGui::Checkbox("Continuous inflow", &fluid_inflow);
                    body["fluid_inflow"] = fluid_inflow;
                    if (fluid_type) {
                        scalar("fluid_density", "Density", fluid_density, 0, 1);
                        scalar("fluid_temperature", "Temperature", fluid_temperature, -1, 5);
                    }
                }
            }
            if (cyui::primaryButton("Apply body settings", {-1, 30}))
                invoke("physics.configure", {{"id", object->id}, {"body", std::move(body)}}, "Physics body updated");
            ImGui::Spacing();
            ImGui::Separator();
        }
        section_title("Simulation");
        const bool has_fluid = has_fluid_domain(scene);
        if (has_fluid) simulation_frames = std::min(simulation_frames, 60);
        property_label("Frames");
        ImGui::SliderInt("##simulation-frames", &simulation_frames, 2, has_fluid ? 60 : physics_max_frames);
        property_label("Frame rate");
        ImGui::SliderInt("##simulation-fps", &simulation_fps, 12, 60);
        ImGui::TextUnformatted("Gravity (m/s²)");
        ImGui::SetNextItemWidth(-1);
        ImGui::DragFloat3("##simulation-gravity", glm::value_ptr(simulation_gravity), .05f, -50, 50,
                          "%.2f", ImGuiSliderFlags_AlwaysClamp);
        ImGui::TextUnformatted("Wind");
        ImGui::SetNextItemWidth(-1);
        ImGui::DragFloat3("##simulation-wind", glm::value_ptr(simulation_wind), .05f, -100, 100,
                          "%.2f", ImGuiSliderFlags_AlwaysClamp);
        if (ImGui::TreeNode("Solver settings")) {
            property_label("Substeps");
            ImGui::SliderInt("##simulation-steps", &simulation_substeps, 1, 25);
            property_label("Iterations");
            ImGui::SliderInt("##simulation-iterations", &simulation_iterations, 1, 100);
            ImGui::TreePop();
        }
        ImGui::BeginDisabled(file_job.valid());
        if (cyui::primaryButton(scene.physics ? "Rebake simulation" : "Bake simulation", {-1, 31})) start_simulation(scene);
        ImGui::EndDisabled();
        if (scene.physics) {
            ImGui::BeginDisabled(!orbit.physics_frame || file_job.valid());
            if (cyui::ghostButton("Apply current pose", {-1, 28})) {
                simulation_playing = false;
                invoke("physics.apply", {{"frame", orbit.physics_frame}}, "Simulation pose applied");
            }
            ImGui::EndDisabled();
            ImGui::BeginDisabled(file_job.valid());
            if (cyui::ghostButton("Clear cache", {-1, 28})) invoke("physics.clear", {}, "Simulation cache cleared");
            ImGui::EndDisabled();
        }
    }
