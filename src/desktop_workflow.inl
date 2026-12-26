// SPDX-License-Identifier: GPL-3.0-or-later
    Json graph_nodes=Json::array();
    int graph_selected=-1,graph_kind{},graph_serial{},graph_source{},graph_policy{},graph_quota{},graph_ram=2048;
    bool graph_reduce{},focus_retopology{};
    std::array<char,16384> graph_edit{};
    std::array<char,80> graph_input{'i','d'},graph_output{'i','d'};
    std::array<char,128> graph_peer{};
    std::string graph_notice;
    static constexpr const char* graph_ops[]={"asset.open","mesh.organic","mesh.compare_views","material.adaptive_project",
        "uv.repair_local","asset.export","export.validate","shaderixel.exchange","ai.reference.segment",
        "ai.mesh.generate","ai.mesh.resume","ai.mesh.retopology","mesh.surface.load","mesh.surface.save",
        "ai.mesh.patch","unreal.prepare","quality.batch","mesh.thickness","ai.reference.analyze","mesh.organic.variants",
        "mesh.organic.bridge","mesh.region.protect","mesh.clearance.validate","mesh.analyze_topology","mesh.generate_lods","ai.mesh.texture","ai.mesh.finish",
        "mesh.reconstruct_volume","mesh.region.deform","mesh.region.relax","mesh.region.rebuild","mesh.region.consolidate",
        "mesh.repair_orientation","uv.raster_check","uv.repair","material.bake_high_to_low","material.shaderixel_textures",
        "asset.unpack","ai.reference.compare","ai.quality.review","ai.scheduler.inspect"};

    void select_graph_node(int i) {
        graph_selected=i;
        if (i<0) return;
        std::snprintf(graph_edit.data(),graph_edit.size(),"%s",graph_nodes.at(i).at("args").dump(2).c_str());
    }
    void add_graph_node(const char* op,Json args) {
        std::string key;
        do key="n"+std::to_string(++graph_serial);
        while (std::ranges::any_of(graph_nodes,[&](const Json& n){return n["key"]==key;}));
        const int i=int(graph_nodes.size());
        graph_nodes.push_back({{"op",op},{"key",key},{"args",std::move(args)},{"x",12+(i%3)*202},{"y",12+(i/3)*86}});
        select_graph_node(i);
    }
    Json graph_schedule() const {
        const char* policies[]={"local","auto","peer"};
        Json settings{{"policy",policies[graph_policy]},{"allow_reduce",graph_reduce},{"reserve_ram_mb",graph_ram}};
        if (graph_quota>0) settings["cache_mb"]=graph_quota;
        if (graph_peer[0] && graph_policy) settings["peers"]=Json::array({graph_peer.data()});
        return settings;
    }
    void workflow_panel(auto& run) {
        try {
            ImGui::TextWrapped("Drag nodes to arrange. Select a destination, then connect a source field. File stages use verified cache entries. Scene edits replay in isolation.");
            if (ImGui::TreeNode("Hardware and routing")) {
                ImGui::Combo("Route",&graph_policy,"Local only\0Best eligible worker\0SSH only\0");
                if (graph_policy) {
                    ImGui::InputTextWithHint("SSH alias","Configured peer",graph_peer.data(),graph_peer.size());
                    ImGui::TextWrapped("Eligible stages may send files to this peer. Use trusted aliases only.");
                }
                ImGui::InputInt("Reserve RAM MiB",&graph_ram,256);
                ImGui::InputInt("Cache limit MiB (0 off)",&graph_quota,512);
                ImGui::Checkbox("Allow smaller TRELLIS grids on retry",&graph_reduce);
                if (ImGui::Button("Plan TRELLIS")) run("ai.scheduler.inspect",{{"component","trellis"},{"schedule",graph_schedule()},
                    {"resolution",512*(reconstruction_grid+1)},{"reserve_mb",reconstruction_reserve}});
                ImGui::TreePop();
            }
            ImGui::SetNextItemWidth(185);
            ImGui::Combo("##operation",&graph_kind,graph_ops,int(std::size(graph_ops)));
            ImGui::SameLine();
            ImGui::BeginDisabled(graph_nodes.size()>=64);
            if (ImGui::Button("Add node")) {
                const std::string op=graph_ops[graph_kind];
                auto spec=session.tools().describe(op)["inputSchema"]["properties"];
                Json args=Json::object();
                if (spec.contains("input")) args["input"]=reconstruction_input.data();
                if (spec.contains("path") && op!="mesh.surface.save") args["path"]=reconstruction_input.data();
                if (spec.contains("profile")) args["profile"]=quality_profiles[quality_profile];
                if (spec.contains("seed")) args["seed"]=reconstruction_seed;
                if (op=="mesh.organic") {args=brush_parameters();args["mode"]=organic_names[organic_mode];args["apply"]=true;}
                if (op=="mesh.organic.bridge") args={{"first",{0,1,2}},{"second",{3,4,5}},{"apply",true}};
                if (op=="ai.mesh.retopology") args["faces"]=reconstruction_faces;
                if (op=="unreal.prepare") args["name"]=organic_name.data();
                if (op=="mesh.thickness") {args["center"]=quality_center;args["direction"]=quality_axis;}
                add_graph_node(op.c_str(),args);
            }
            ImGui::EndDisabled();
            ImGui::SameLine();
            if (ImGui::Button("Load JSON from Input")) {
                auto document=read_json(path_of(Json(reconstruction_input.data())),1024*1024);
                const auto schema=session.tools().describe("workflow.run").at("inputSchema").at("properties").at("graph");
                cymcp::validate(document,schema);
                for (const auto& n:document.at("nodes")) if (n.at("args").dump(2).size()>=graph_edit.size())
                    throw std::runtime_error("Arguments too long to edit here. Use the SDK.");
                graph_nodes=document.at("nodes");
                select_graph_node(0);
                graph_notice.clear();
            }
            ImGui::SameLine();
            if (ImGui::Button("Save graph")) {
                if (!reconstruction_folder[0] || graph_nodes.empty()) throw std::runtime_error("Select a workspace and add nodes first");
                auto path=path_of(Json(reconstruction_folder.data()))/("workflow-"+cymcp::random_token(16)+".json");
                std::filesystem::create_directories(path.parent_path());
                write_json(path,{{"nodes",graph_nodes}},1024*1024);
                graph_notice=cymcp::path_utf8(path);
            }
            if (graph_nodes.empty()) {
                if (ImGui::Button("Example: GLB to sculpture to comparison")) {
                    graph_serial=0;
                    add_graph_node("asset.open",{{"input",reconstruction_input.data()}});
                    auto p=brush_parameters();p["mode"]="organic";p["apply"]=true;p["id"]="$node/n1/id";
                    add_graph_node("mesh.organic",p);
                    add_graph_node("mesh.compare_views",{{"source","$node/n1/id"},{"target","$node/n2/id"}});
                }
            } else {
                ImGui::BeginChild("##nodegraph",{0,202},true,ImGuiWindowFlags_HorizontalScrollbar);
                auto draw=ImGui::GetWindowDrawList();
                const auto origin=ImGui::GetCursorScreenPos();
                auto xy=[&](int i) {
                    auto& n=graph_nodes[i];
                    return ImVec2(origin.x+n.value("x",12.f+(i%3)*202),origin.y+n.value("y",12.f+(i/3)*86));
                };
                for (int i=0;i<int(graph_nodes.size());++i) {
                    const auto text=graph_nodes[i].at("args").dump();
                    const auto after=graph_nodes[i].value("after",std::vector<std::string>{});
                    for (int j=0;j<int(graph_nodes.size());++j) {
                        const auto& key=graph_nodes[j]["key"].get_ref<const std::string&>();
                        const bool field=text.find("$node/"+key+"/")!=std::string::npos;
                        if (!field && std::find(after.begin(),after.end(),key)==after.end()) continue;
                        const auto a=xy(j),b=xy(i);
                        const auto color=field?IM_COL32(97,203,185,225):IM_COL32(248,177,71,225);
                        draw->AddBezierCubic({a.x+170,a.y+24},{a.x+208,a.y+24},{b.x-38,b.y+24},{b.x,b.y+24},
                            color,2.5f);
                        draw->AddCircleFilled({b.x,b.y+24},4,color);
                    }
                }
                for (int i=0;i<int(graph_nodes.size());++i) {
                    auto pos=xy(i);
                    auto& node=graph_nodes[i];
                    ImGui::PushID(i);
                    ImGui::SetCursorScreenPos(pos);
                    ImGui::InvisibleButton("##tile",{170,48});
                    if (ImGui::IsItemClicked()) select_graph_node(i);
                    if (ImGui::IsItemActive() && ImGui::IsMouseDragging(0)) {
                        const auto d=ImGui::GetIO().MouseDelta;
                        node["x"]=std::max(4.f,pos.x-origin.x+d.x);node["y"]=std::max(4.f,pos.y-origin.y+d.y);
                    }
                    draw->AddRectFilled(pos,{pos.x+170,pos.y+48},i==graph_selected?IM_COL32(32,104,111,255):IM_COL32(53,61,73,255),5);
                    draw->AddText({pos.x+8,pos.y+4},IM_COL32(139,233,218,255),node["key"].get_ref<const std::string&>().c_str());
                    draw->AddText({pos.x+8,pos.y+24},IM_COL32_WHITE,node["op"].get_ref<const std::string&>().c_str());
                    ImGui::PopID();
                }
                ImGui::EndChild();
                if (graph_selected>=0 && graph_selected<int(graph_nodes.size())) {
                    auto& n=graph_nodes[graph_selected];
                    graph_source=std::clamp(graph_source,0,int(graph_nodes.size())-1);
                    ImGui::SetNextItemWidth(88);
                    if (ImGui::BeginCombo("##upstream",graph_nodes[graph_source]["key"].get_ref<const std::string&>().c_str())) {
                        for (int i=0;i<int(graph_nodes.size());++i)
                            if (ImGui::Selectable(graph_nodes[i]["key"].get_ref<const std::string&>().c_str())) graph_source=i;
                        ImGui::EndCombo();
                    }
                    ImGui::SameLine();ImGui::SetNextItemWidth(85);
                    ImGui::InputText("Output",graph_output.data(),graph_output.size());
                    ImGui::SameLine();ImGui::SetNextItemWidth(85);
                    ImGui::InputText("Input key",graph_input.data(),graph_input.size());
                    ImGui::SameLine();
                    if (ImGui::Button("Connect") && graph_source!=graph_selected && graph_input[0] && graph_output[0]) {
                        n["args"][graph_input.data()]="$node/"+graph_nodes[graph_source]["key"].get<std::string>()+"/"+graph_output.data();
                        select_graph_node(graph_selected);
                    }
                    if (graph_source!=graph_selected) {
                        const auto key=graph_nodes[graph_source].at("key").get<std::string>();
                        auto after=n.value("after",std::vector<std::string>{});
                        bool wait=std::find(after.begin(),after.end(),key)!=after.end();
                        ImGui::SameLine();
                        if (ImGui::Checkbox("Wait for source",&wait)) {
                            if (wait) after.push_back(key);
                            else std::erase(after,key);
                            n["after"]=after;
                        }
                        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Orange link. Wait for this stage without passing a value.");
                    }
                    ImGui::InputTextMultiline("##args",graph_edit.data(),graph_edit.size(),{-1,85});
                    if (ImGui::Button("Update arguments")) {
                        auto replacement=Json::parse(graph_edit.data());
                        if (!replacement.is_object()) throw std::runtime_error("Expected a JSON object");
                        n["args"]=replacement;
                        graph_notice.clear();
                    }
                    ImGui::SameLine();
                    if (ImGui::Button("Remove node")) {graph_nodes.erase(graph_nodes.begin()+graph_selected);select_graph_node(-1);}
                }
                ImGui::BeginDisabled(!reconstruction_folder[0] || graph_nodes.empty());
                Json payload{{"workspace",reconstruction_folder.data()},{"graph",{{"nodes",graph_nodes}}},{"schedule",graph_schedule()}};
                if (ImGui::Button("Check links")) {payload["plan_only"]=true;run("workflow.run",payload);}
                ImGui::SameLine();
                if (ImGui::Button("Run / resume")) run("workflow.run",payload);
                ImGui::EndDisabled();
            }
        } catch (const std::exception& e) {graph_notice=to_utf8(e.what());}
        if (!graph_notice.empty()) ImGui::TextWrapped("%s",graph_notice.c_str());
    }
