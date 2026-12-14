// SPDX-License-Identifier: GPL-3.0-or-later
    struct SocketEditor {
        std::uint64_t object{}, target{};
        std::array<char,513> name{}, type{};
        std::string destination;
        std::optional<ModuleSocket> selected;
        vec3 position{}, normal{1,0,0}, up{0,0,1};
        int polarity{};
        float turn{}, gap{};
    } sockets;

    void module_sockets(const Object& object, const Scene& scene) {
        if (object.decal || !ImGui::CollapsingHeader("Module sockets")) return;
        auto& ui=sockets;
        constexpr const char* poles[]={"neutral","plug","socket"};
        auto choose=[&](const ModuleSocket* socket) {
            ui={};
            ui.object=object.id;
            if (!socket) return;
            ui.selected=*socket;
            std::copy_n(socket->name.data(),std::min(socket->name.size(),ui.name.size()-1),ui.name.begin());
            std::copy_n(socket->type.data(),std::min(socket->type.size(),ui.type.size()-1),ui.type.begin());
            ui.position=socket->position;
            ui.normal=socket->normal;
            ui.up=socket->up;
            ui.polarity=socket->polarity=="plug"?1:socket->polarity=="socket"?2:0;
        };
        if (ui.object!=object.id) choose(object.sockets.empty()?nullptr:&object.sockets.front());
        if (ui.selected) {
            const auto found=std::ranges::find(object.sockets,ui.selected->name,&ModuleSocket::name);
            if (found==object.sockets.end()) choose(nullptr);
            else if (*found!=*ui.selected) choose(&*found);
        }
        ImGui::PushID("sockets");
        ImGui::SetNextItemWidth(-1);
        if (ImGui::BeginCombo("##socket",ui.selected?ui.selected->name.c_str():"New socket")) {
            if (ImGui::Selectable("New socket",!ui.selected)) choose(nullptr);
            for (const auto& s:object.sockets) {
                ImGui::PushID(&s);
                if (ImGui::Selectable(s.name.c_str(),ui.selected && ui.selected->name==s.name)) choose(&s);
                ImGui::PopID();
            }
            ImGui::EndCombo();
        }
        property_label("Name");
        ImGui::InputText("##name",ui.name.data(),ui.name.size(),ui.selected?ImGuiInputTextFlags_ReadOnly:0);
        property_label("Type");
        ImGui::InputText("##type",ui.type.data(),ui.type.size());
        property_label("Polarity");
        ImGui::Combo("##polarity",&ui.polarity,poles,3);
        auto vector_field=[&](const char* title,vec3& v) {
            property_label(title);
            ImGui::PushID(title);
            ImGui::InputFloat3("##xyz",glm::value_ptr(v),"%.4f");
            ImGui::PopID();
        };
        vector_field("Local (m)",ui.position);
        vector_field("Outward",ui.normal);
        vector_field("Up",ui.up);
        ImGui::BeginDisabled(!ui.name[0] || !ui.type[0]);
        if (cyui::ghostButton(ui.selected?"Update socket":"Add socket",{-1,26})) {
            if (invoke("socket.set",{{"id",object.id},{"name",ui.name.data()},{"type",ui.type.data()},
                    {"polarity",poles[ui.polarity]},{"position",coordinates(ui.position)},
                    {"normal",coordinates(ui.normal)},{"up",coordinates(ui.up)}},"Socket saved")) {
                ui.selected=ModuleSocket{ui.name.data(),ui.type.data(),poles[ui.polarity],ui.position,ui.normal,ui.up};
                ui.target=0;
            }
        }
        ImGui::EndDisabled();
        if (ui.selected && cyui::ghostButton("Remove socket",{-1,26}) &&
            invoke("socket.remove",{{"id",object.id},{"name",ui.selected->name}},"Socket removed")) choose(nullptr);

        if (ui.selected && !object.design) {
            struct Candidate {std::uint64_t id; std::string name, title;};
            std::vector<Candidate> options;
            int current=-1;
            for (const auto& target:scene.objects) {
                if (target.id==object.id || target.decal) continue;
                for (const auto& s:target.sockets) {
                    if (s.type!=ui.selected->type ||
                        (s.polarity!="neutral" && s.polarity==ui.selected->polarity)) continue;
                    if (ui.target==target.id && ui.destination==s.name) current=int(options.size());
                    options.push_back({target.id,s.name,target.name+" #"+std::to_string(target.id)+" / "+s.name});
                }
            }
            ImGui::Separator();
            if (options.empty()) label("No compatible sockets in this scene.");
            else {
                ImGui::SetNextItemWidth(-1);
                if (ImGui::BeginCombo("##target",current<0?"Choose compatible socket":options[current].title.c_str())) {
                    for (int i=0;i<int(options.size());++i) {
                        ImGui::PushID(i);
                        if (ImGui::Selectable(options[i].title.c_str(),i==current)) {
                            ui.target=options[i].id;
                            ui.destination=options[i].name;
                        }
                        ImGui::PopID();
                    }
                    ImGui::EndCombo();
                }
                property_label("Turn (deg)");
                ImGui::InputFloat("##turn",&ui.turn,0,0,"%.2f");
                property_label("Gap (m)");
                ImGui::InputFloat("##gap",&ui.gap,0,0,"%.4f");
                ImGui::BeginDisabled(current<0);
                if (cyui::primaryButton("Snap module",{-1,26}))
                    invoke("socket.snap",{{"id",object.id},{"socket",ui.selected->name},{"target",ui.target},
                           {"target_socket",ui.destination},{"turn",ui.turn},{"gap",ui.gap}},"Aligned to socket");
                ImGui::EndDisabled();
            }
        }
        ImGui::PopID();
    }

    void parallax_controls(const Object& object) {
        if (!ImGui::CollapsingHeader("Height / POM")) return;
        const auto& mat=inspector.active(object);
        const bool bound=mat.texture_files && mat.texture_files->contains("height");
        if (cyui::ghostButton(bound?"Replace height PNG...":"Load height PNG...",{-1,26})) {
            material_target=object.id;
            next_file=FileAction::height_map;
        }
        if (!bound) {
            ImGui::TextWrapped("Load linear height in the red channel or bake high to low.");
            return;
        }
        auto& p=inspector.parallax;
        auto apply=[&]{
            invoke("material.parallax",{{"id",object.id},{"depth",p.depth},
                   {"min_steps",p.min_steps},{"max_steps",p.max_steps}});
        };
        auto changed=[&]{
            inspector.track_surface();
            if (ImGui::IsItemDeactivatedAfterEdit()) apply();
        };
        bool on=p.depth>0;
        if (ImGui::Checkbox("Enable parallax",&on)) {
            p.depth=on?.025f:0.f;
            apply();
        }
        if (!on) return;
        property_label("UV depth");
        ImGui::SliderFloat("##pom-depth",&p.depth,.0001f,.25f,"%.4f",ImGuiSliderFlags_AlwaysClamp);
        changed();
        property_label("Min steps");
        ImGui::SliderInt("##pom-min",&p.min_steps,1,p.max_steps,"%d",ImGuiSliderFlags_AlwaysClamp);
        changed();
        property_label("Max steps");
        ImGui::SliderInt("##pom-max",&p.max_steps,p.min_steps,128,"%d",ImGuiSliderFlags_AlwaysClamp);
        changed();
    }
