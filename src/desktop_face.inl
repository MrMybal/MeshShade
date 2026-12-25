// SPDX-License-Identifier: GPL-3.0-or-later
// Named zones and the face panel of the Sculpt workspace.
    std::array<char, 129> zone_name{};
    std::uint64_t zone_object{};
    std::string zone_shown; // Drawn in place of the sculpt mask while its object is selected.
    std::uint64_t zone_source{};
    float contact_tolerance{};
    ImGuiID face_slider{};
    float face_weight{};

    static ImVec4 zone_color(std::size_t index) {
        ImVec4 color{0, 0, 0, 1};
        // Golden ratio steps keep neighbours apart, however many zones there are.
        ImGui::ColorConvertHSVtoRGB(std::fmod(.58f + .618034f * static_cast<float>(index), 1.f), .72f, .92f, color.x, color.y, color.z);
        return color;
    }

    const Zone* displayed_zone(const Scene& scene) const {
        if (mode != Mode::sculpt || zone_shown.empty() || scene.selected != zone_object) return nullptr;
        const auto object = std::ranges::find(scene.objects, zone_object, &Object::id);
        if (object == scene.objects.end()) return nullptr;
        const auto zone = std::ranges::find(object->zones, zone_shown, &Zone::name);
        return zone == object->zones.end() ? nullptr : &*zone;
    }

    // Replace the mask of a display copy. The document keeps its own.
    static void paint_zone(Object& object, const std::string& name) {
        const auto zone = std::ranges::find(object.zones, name, &Zone::name);
        auto mesh = std::make_shared<Mesh>(*morphed_mesh(object));
        const auto weights = zone_weights(*zone, mesh->vertices.size());
        for (std::size_t i = 0; i < weights.size(); ++i) mesh->vertices[i].mask = weights[i];
        object.deformed_mesh = std::move(mesh);
        const auto color = zone_color(static_cast<std::size_t>(zone - object.zones.begin()));
        const auto channel = [](float value) { return static_cast<std::uint32_t>(std::lround(value * 255)); };
        object.mask_color = channel(color.x) << 16 | channel(color.y) << 8 | channel(color.z);
        update_pose_mesh(object);
    }

    void zone_controls(const Object& object, const Scene& scene) {
        if (!ImGui::CollapsingHeader("Zones")) return;
        ImGui::SetNextItemWidth(-92);
        ImGui::InputTextWithHint("##zone-name", "Zone name", zone_name.data(), zone_name.size());
        ImGui::SameLine(0, 4);
        ImGui::BeginDisabled(!zone_name[0]);
        if (cyui::ghostButton("Store mask", {-1, 27}))
            invoke("mesh.zone.store", {{"id", object.id}, {"name", zone_name.data()}}, "Zone stored");
        ImGui::EndDisabled();
        const auto& style = ImGui::GetStyle();
        const auto buttons = ImGui::GetCursorPosX() + ImGui::GetContentRegionAvail().x -
            (ImGui::CalcTextSize("ShowLoadDelete").x + 6 * style.FramePadding.x + 2 * style.ItemSpacing.x);
        for (std::size_t i = 0; i < object.zones.size(); ++i) {
            const auto name = object.zones[i].name;
            ImGui::PushID(name.c_str());
            const bool shown = zone_object == object.id && zone_shown == name;
            ImGui::ColorButton("##color", zone_color(i), ImGuiColorEditFlags_NoTooltip | ImGuiColorEditFlags_NoDragDrop, {14, 14});
            ImGui::SameLine();
            ImGui::TextUnformatted(name.c_str());
            ImGui::SameLine(std::max(90.f, buttons));
            if (ImGui::SmallButton(shown ? "Hide" : "Show")) {
                zone_object = object.id;
                zone_shown = shown ? std::string{} : name;
            }
            ImGui::SameLine();
            if (ImGui::SmallButton("Load")) {
                zone_shown.clear();
                invoke("mesh.zone.load", {{"id", object.id}, {"name", name}}, "Zone loaded into the mask");
            }
            ImGui::SameLine();
            if (ImGui::SmallButton("Delete")) invoke("mesh.zone.remove", {{"id", object.id}, {"name", name}}, "Zone deleted");
            ImGui::PopID();
        }
        const auto usable = [&](const Object& other) {
            return other.id != object.id && !other.zones.empty() && other.mesh->vertices.size() == object.mesh->vertices.size();
        };
        const auto source = std::ranges::find(scene.objects, zone_source, &Object::id);
        const bool ready = source != scene.objects.end() && usable(*source);
        if (!std::ranges::any_of(scene.objects, usable)) return;
        ImGui::SetNextItemWidth(-92);
        if (ImGui::BeginCombo("##zone-source", ready ? source->name.c_str() : "Copy zones from")) {
            for (const auto& other : scene.objects) if (usable(other)) {
                ImGui::PushID(static_cast<int>(other.id));
                if (ImGui::Selectable(other.name.c_str(), other.id == zone_source)) zone_source = other.id;
                ImGui::PopID();
            }
            ImGui::EndCombo();
        }
        ImGui::SameLine(0, 4);
        ImGui::BeginDisabled(!ready);
        if (cyui::ghostButton("Copy", {-1, 27}))
            invoke("mesh.zone.copy", {{"id", object.id}, {"source", zone_source}}, "Zones copied");
        ImGui::EndDisabled();
    }

    // Region and organic tools take a zone in place of their box.
    std::string edit_zone;
    void zone_choice(const Object& object, Json& args) {
        const auto zone = std::ranges::find(object.zones, edit_zone, &Zone::name);
        if (zone == object.zones.end()) edit_zone.clear();
        if (!object.zones.empty() && ImGui::BeginCombo("Area", edit_zone.empty() ? "Box" : edit_zone.c_str())) {
            if (ImGui::Selectable("Box", edit_zone.empty())) edit_zone.clear();
            for (const auto& item : object.zones)
                if (ImGui::Selectable(item.name.c_str(), item.name == edit_zone)) edit_zone = item.name;
            ImGui::EndCombo();
        }
        ImGui::DragFloat("Contact tolerance (mm)", &contact_tolerance, .005f, 0, 1000, "%.3f", ImGuiSliderFlags_AlwaysClamp);
        if (!edit_zone.empty()) args["zone"] = edit_zone;
        if (contact_tolerance > 0) args["contact_tolerance_mm"] = contact_tolerance;
    }

    // Targets named zone_donor, zone_donor_size and zone_donor_position belong to one row of the face panel.
    static constexpr std::array<const char*, 3> face_suffixes{"", "_size", "_position"};
    struct FaceRow {
        std::string donor;
        std::array<const MorphTarget*, 3> targets{};
    };

    static FaceRow face_row(const Object& object, const std::string& zone) {
        FaceRow row;
        for (const auto& morph : object.morphs) {
            const auto prefix = zone + "_";
            if (morph.category != "FaceIdentity" || !morph.name.starts_with(prefix) ||
                std::ranges::any_of(object.zones, [&](const Zone& other) { // eye_left must not match eye.
                    return other.name.size() > zone.size() && morph.name.starts_with(other.name + "_");
                })) continue;
            auto donor = morph.name.substr(prefix.size());
            std::size_t kind = 0;
            for (std::size_t i = 1; i < face_suffixes.size(); ++i) if (donor.ends_with(face_suffixes[i])) {
                donor.resize(donor.size() - std::string_view(face_suffixes[i]).size());
                kind = i;
                break;
            }
            if (donor.empty() || (!row.donor.empty() && row.donor != donor)) continue;
            row.donor = donor;
            row.targets[kind] = &morph;
        }
        return row;
    }

    static bool is_head_zone(const std::string& name) { return name == "head" || name == "tete"; }

    // Replace what one zone takes from another face.
    static void change_face(Json& steps, const Object& object, const std::string& zone, const Object* donor, std::array<float, 3> weights) {
        const auto step = [&](const char* tool, Json args) {
            args["id"] = object.id;
            steps.push_back({{"tool", tool}, {"arguments", std::move(args)}});
        };
        for (const auto* morph : face_row(object, zone).targets) if (morph) step("mesh.morph.remove", {{"name", morph->name}});
        if (!donor) return;
        const auto name = zone + "_" + donor->name;
        Json args{{"name", name}, {"target", donor->id}, {"zone", zone}, {"split", {"shape", "size", "position"}}};
        const auto head = std::ranges::find_if(object.zones, [](const Zone& item) { return is_head_zone(item.name); });
        if (head != object.zones.end()) args["head"] = head->name;
        step("mesh.morph.extract_zone", std::move(args));
        for (std::size_t i = 0; i < weights.size(); ++i)
            if (weights[i] != 0) step("mesh.morph.apply", {{"name", name + face_suffixes[i]}, {"weight", weights[i]}});
    }

    void face_panel(const Object& object, const Scene& scene) {
        if (!ImGui::CollapsingHeader("Face")) return;
        std::vector<const Object*> donors;
        for (const auto& other : scene.objects)
            if (other.id != object.id && !other.instance_of && other.mesh->vertices.size() == object.mesh->vertices.size() &&
                other.mesh->indices.size() == object.mesh->indices.size()) donors.push_back(&other);
        std::vector<std::string> zones;
        for (const auto& zone : object.zones) if (!is_head_zone(zone.name)) zones.push_back(zone.name);
        if (zones.empty() || (donors.empty() && object.morphs.empty())) {
            ImGui::TextWrapped(zones.empty() ? "Store or copy named zones first, such as the nose or an eye."
                                             : "Load another face with the same vertices and triangles.");
            return;
        }
        const auto run = [&](Json steps, const char* title) {
            if (!steps.empty()) start_task("scene.batch", {{"operations", std::move(steps)}}, title);
        };
        ImGui::BeginDisabled(file_job.valid());
        bool used = false;
        for (const auto& zone : zones) {
            ImGui::PushID(zone.c_str());
            const auto row = face_row(object, zone);
            property_label(zone.c_str());
            if (ImGui::BeginCombo("##donor", row.donor.empty() ? "Base" : row.donor.c_str())) {
                if (ImGui::Selectable("Base", row.donor.empty()) && !row.donor.empty()) {
                    auto steps = Json::array();
                    change_face(steps, object, zone, nullptr, {});
                    run(std::move(steps), "Face zone");
                }
                for (const auto* donor : donors) {
                    ImGui::PushID(static_cast<int>(donor->id));
                    if (ImGui::Selectable(donor->name.c_str(), donor->name == row.donor)) {
                        auto steps = Json::array();
                        change_face(steps, object, zone, donor, {1, 0, 0});
                        run(std::move(steps), "Face zone");
                    }
                    ImGui::PopID();
                }
                ImGui::EndCombo();
            }
            const auto width = (ImGui::GetContentRegionAvail().x - 8) / 3;
            for (std::size_t i = 0; i < row.targets.size(); ++i) if (const auto* morph = row.targets[i]) {
                constexpr const char* formats[]{"Shape %.2f", "Size %.2f", "Place %.2f"};
                used = true;
                ImGui::PushID(static_cast<int>(i));
                if (i) ImGui::SameLine(0, 4);
                ImGui::SetNextItemWidth(width);
                // One edit when the slider is released, so that a drag is one undo step.
                const auto slider = ImGui::GetID("##weight");
                float weight = face_slider == slider ? face_weight : morph->weight;
                ImGui::SliderFloat("##weight", &weight, 0, 1, formats[i]);
                if (ImGui::IsItemActive()) {
                    face_slider = slider;
                    face_weight = weight;
                } else if (face_slider == slider) face_slider = 0;
                if (ImGui::IsItemDeactivatedAfterEdit())
                    invoke("mesh.morph.apply", {{"id", object.id}, {"name", morph->name}, {"weight", weight}}, "Face updated");
                ImGui::PopID();
            }
            ImGui::PopID();
        }
        const auto width = (ImGui::GetContentRegionAvail().x - 4) * .5f;
        ImGui::BeginDisabled(donors.empty());
        if (cyui::ghostButton("Random", {width, 28})) {
            auto steps = Json::array();
            std::mt19937 random{std::random_device{}()};
            std::map<std::string, std::pair<const Object*, std::array<float, 3>>> draws;
            for (const auto& zone : zones) {
                // The two sides of a face take after the same donor.
                auto key = zone;
                for (const std::string_view side : {"_G", "_D", "_L", "_R", "_left", "_right"})
                    if (key.ends_with(side)) { key.resize(key.size() - side.size()); break; }
                auto [draw, added] = draws.try_emplace(key);
                if (added) {
                    std::uniform_real_distribution<float> amount(0, 1);
                    draw->second = {donors[random() % donors.size()], {.4f + .6f * amount(random), amount(random), amount(random)}};
                }
                change_face(steps, object, zone, draw->second.first, draw->second.second);
            }
            run(std::move(steps), "Random face");
        }
        ImGui::EndDisabled();
        ImGui::SameLine(0, 4);
        ImGui::BeginDisabled(!used);
        if (cyui::ghostButton("Freeze face", {-1, 28})) {
            // The expressions follow the donors that are still in the scene.
            const bool speaks = !donors.empty() && std::ranges::any_of(object.morphs, [](const auto& morph) { return morph.category == "FacsExpression"; });
            if (speaks) start_task("mesh.face.bake", {{"id", object.id}, {"check", false}, {"apply", true}}, "Freeze face");
            else start_task("mesh.morph.freeze", {{"id", object.id}}, "Freeze face");
        }
        ImGui::EndDisabled();
        ImGui::EndDisabled();
    }
