// SPDX-License-Identifier: GPL-3.0-or-later
    float quality_center[3]{},quality_axis[3]{0,0,1},quality_pitch=2,quality_target=10,quality_cap=4;
    int quality_profile{},quality_margin=4,quality_radius=16,quality_size=1,quality_conflict{},quality_patch{};
    bool quality_preview=true,quality_reduce{},quality_raster=true,quality_overlap{},quality_roundtrip{},quality_relocate{};
    static constexpr const char* quality_profiles[]={"full","qanga","metal_rough","color"};
    std::vector<std::pair<std::string,std::shared_ptr<const TextureImage>>> quality_views;

    std::uint64_t canonical_reference{};
    bool canonical_symmetry = true;
    float canonical_plane{};
    int canonical_axis{};
    void quality_panel(const Object& obj,auto& run) {
        if (ImGui::CollapsingHeader("Canonical topology")) {
            if (ImGui::Button("Use selected neutral")) canonical_reference = obj.id;
            ImGui::SameLine();
            ImGui::Text("Reference %llu", static_cast<unsigned long long>(canonical_reference));
            ImGui::Checkbox("Check mirrored connectivity", &canonical_symmetry);
            ImGui::Combo("Left / right", &canonical_axis, "X\0Y\0");
            ImGui::DragFloat("Mirror plane (m)", &canonical_plane, .001f);
            ImGui::BeginDisabled(!canonical_reference);
            if (ImGui::Button("Verify selection"))
                run("mesh.verify_canonical", {{"id",obj.id},{"reference",canonical_reference},
                    {"symmetry",canonical_symmetry},{"plane",canonical_plane},{"mirror_axis",canonical_axis ? "Y" : "X"}});
            ImGui::EndDisabled();
        }
        ImGui::DragFloat3("Centre (m)",quality_center,.005f);
        ImGui::DragFloat3("Direction",quality_axis,.01f);
        ImGui::DragFloat("Step (cm)",&quality_pitch,.1f,.01f,10000);
        ImGui::SliderInt("Radius (samples)",&quality_radius,0,64);
        ImGui::DragFloat("Minimum (cm)",&quality_target,.2f,.01f,100000);
        Json probe{{"id",obj.id},{"center",quality_center},{"direction",quality_axis},{"spacing_cm",quality_pitch},
                   {"columns",quality_radius*2+1},{"rows",quality_radius*2+1},{"minimum_cm",quality_target}};
        if (ImGui::Button("Measure section")) run("mesh.thickness",probe);
        ImGui::SameLine();
        ImGui::BeginDisabled(!reconstruction_folder[0]);
        if (ImGui::Button("Local Qwen review")) {
            probe["workspace"]=reconstruction_folder.data();
            probe["gpu"]=reconstruction_gpu;
            probe["reserve_mb"]=reconstruction_reserve;
            if (reconstruction_ref[0]) probe["reference"]=reconstruction_ref.data();
            if (reconstruction_question[0]) probe["prompt"]=reconstruction_question.data();
            run("ai.quality.review",probe);
        }
        ImGui::EndDisabled();
        if (ImGui::CollapsingHeader("Consolidate in Regions box")) {
            ImGui::TextWrapped("Direction points towards the opposite wall. Masked vertices stay fixed. Use Regions for bounds and falloff.");
            ImGui::DragFloat("Limit (cm)",&quality_cap,.1f,.01f,100000);
            ImGui::Checkbox("Reduce on collision",&quality_reduce);
            Json spec{{"id",obj.id},{"min",region_min},{"max",region_max},{"falloff",region_fade},{"direction",quality_axis},
                      {"target_cm",quality_target},{"max_move_cm",quality_cap},{"reduce_on_collision",quality_reduce}};
            if (reconstruction_guard.contains("id") && reconstruction_guard.at("id")==obj.id)
                spec["clearance"]={{"min",reconstruction_guard.at("min")},{"max",reconstruction_guard.at("max")}};
            if (ImGui::Button("Preview thickness edit")) run("mesh.region.consolidate",spec);
            ImGui::SameLine();
            if (ImGui::Button("Apply thickness edit")) {
                if (reconstruction_action=="mesh.region.consolidate" && reconstruction_result.contains("document_stamp"))
                    spec["expected_document_stamp"]=reconstruction_result["document_stamp"];
                spec["apply"]=true;
                run("mesh.region.consolidate",spec);
            }
        }
        if (ImGui::CollapsingHeader("UV0 repairs")) {
            ImGui::Combo("Atlas",&quality_size,"2048\0" "4096\0");
            ImGui::SliderInt("Border in texels",&quality_margin,1,32);
            ImGui::Checkbox("Also relocate overlapping triangles",&quality_relocate);
            Json spec{{"id",obj.id},{"resolution",2048<<quality_size}};
            if (ImGui::Button("Raster test")) run("uv.raster_check",spec);
            ImGui::SameLine();
            spec["margin_px"]=quality_margin;
            spec["resolve_overlaps"]=quality_relocate;
            if (ImGui::Button("Preview UV repair")) run("uv.repair_local",spec);
            ImGui::SameLine();
            ImGui::BeginDisabled(!reconstruction_folder[0]);
            if (ImGui::Button("Apply + copy maps")) {
                if (reconstruction_action=="uv.repair_local" && reconstruction_result.contains("document_stamp"))
                    spec["expected_document_stamp"]=reconstruction_result["document_stamp"];
                spec["workspace"]=reconstruction_folder.data();
                spec["apply"]=true;
                run("uv.repair_local",spec);
            }
            ImGui::EndDisabled();
        }
    }

    void quality_results(const Object* obj) {
        const auto& r=reconstruction_result;
        if (!r.is_object()) return;
        auto draw=ImGui::GetWindowDrawList();
        if (r.contains("section") && r.contains("cm")) {
            const int w=r["columns"],h=r["rows"];
            const float size=std::min(165.f,ImGui::GetContentRegionAvail().x*.42f);
            if (size<8) return;
            const auto o=ImGui::GetCursorScreenPos();
            const auto dx=size/w,dy=size/h;
            ImGui::InvisibleButton("##thicknessMap",{size,size});
            const auto mouse=ImGui::GetMousePos();
            const float peak=std::max(.01f,r["max_cm"].get<float>());
            for (int j=0;j<h;++j) for (int i=0;i<w;++i) {
                const auto& v=r["cm"][j*w+i];
                const float t=v.is_null()?-2:v.get<float>();
                ImVec2 a{o.x+i*dx,o.y+(h-j-1)*dy},b{a.x+dx,a.y+dy};
                const auto color=t==-2?IM_COL32(44,49,56,255):t<0?IM_COL32(235,174,55,255):
                    t<quality_target?IM_COL32(212,76,71,255):IM_COL32(28,110+int(140*t/peak),176,255);
                draw->AddRectFilled(a,b,color);
                if (i==w/2 && j==h/2) draw->AddRect(a,b,IM_COL32_WHITE);
                if (ImGui::IsItemHovered() && mouse.x>=a.x && mouse.x<b.x && mouse.y>=a.y && mouse.y<b.y) {
                    if (t>=0) ImGui::SetTooltip("%.3f cm",t);
                    else ImGui::SetTooltip("%s",t==-2?"No hit":"Unpaired crossing");
                }
            }
            ImGui::SameLine();
            const auto start=ImGui::GetCursorScreenPos();
            ImGui::InvisibleButton("##crossSection",{size,size});
            draw->AddRectFilled(start,{start.x+size,start.y+size},IM_COL32(32,38,44,255));
            auto depth=[&](const Json& p) {
                double d=0;
                for (int k=0;k<3;++k) d+=(p[k].get<double>()-r["center_m"][k].get<double>())*r["direction"][k].get<double>();
                return d;
            };
            double lo=1.e30,hi=-1.e30;
            for (const auto& cut:r["section"]) for (const auto& p:cut["points_m"]) {
                const double z=depth(p);
                lo=std::min(lo,z);hi=std::max(hi,z);
            }
            for (int i=0;i<w;++i) {
                const auto& cut=r["section"][i];
                const auto& hits=cut["points_m"];
                const auto y=[&](int k){return start.y+size-2-float((depth(hits[k])-lo)/std::max(1.e-9,hi-lo))*(size-4);};
                for (int k=0;k<int(hits.size());++k) {
                    if (cut["hits"].get<int>()%2) draw->AddCircleFilled({start.x+dx*(i+.5f),y(k)},2,IM_COL32(235,174,55,255));
                    else if (k%2) draw->AddRectFilled({start.x+i*dx,y(k)},{start.x+(i+1)*dx,y(k-1)},IM_COL32(64,186,174,255));
                }
            }
            ImGui::Text("Centre %s cm   Red: below minimum   Amber: unpaired   Grey: missed",r["center_cm"].dump().c_str());
        }
        if (r.contains("review") && r["review"].is_object()) {
            const auto& report=r["review"];
            const auto& initial=report["requested"];
            ImGui::Text("Existing %d    New %d    After reduction %d    %s",initial["existing"].get<int>(),
                initial["introduced"].get<int>(),report["evaluated"]["introduced"].get<int>(),r.value("applied",false)?"Applied":"Not applied");
            const auto& pairs=initial["new_pairs"];
            if (!pairs.empty() && obj && r["id"]==obj->id) {
                quality_conflict=std::clamp(quality_conflict,0,int(pairs.size())-1);
                ImGui::SliderInt("Conflict",&quality_conflict,0,int(pairs.size())-1);
                if (ImGui::Button("Focus Regions box on conflict")) for (int i=0;i<3;++i) {
                    auto x=pairs[quality_conflict]["bounds_center_m"][i].get<float>();
                    quality_center[i]=x;
                    region_min[i]=x-quality_pitch*.01f;
                    region_max[i]=x+quality_pitch*.01f;
                }
            }
        }
        if (r.contains("patches") && !r["patches"].empty()) {
            quality_patch=std::clamp(quality_patch,0,int(r["patches"].size())-1);
            ImGui::SliderInt("UV patch",&quality_patch,0,int(r["patches"].size())-1);
            const auto& patch=r["patches"][quality_patch];
            ImGui::Text("Face %d   Before / after, same texel scale",patch["triangle"].get<int>());
            float scale=1.f/r["resolution"].get<float>();
            for (auto k:{"original_uv","uv"}) for (const auto& p:patch[k]) for (const auto& q:patch[k])
                for (int a=0;a<2;++a) scale=std::max(scale,std::abs(p[a].get<float>()-q[a].get<float>()));
            for (auto k:{"original_uv","uv"}) {
                const auto o=ImGui::GetCursorScreenPos();
                ImGui::Dummy({96,96});
                for (int i=0;i<8;++i) for (int j=0;j<8;++j)
                    draw->AddRectFilled({o.x+12*i,o.y+12*j},{o.x+12*i+12,o.y+12*j+12},
                        (i+j)%2?IM_COL32(86,92,98,255):IM_COL32(158,165,171,255));
                ImVec2 corners[3];
                for (int i=0;i<3;++i) {
                    auto offset=[&](int a) {
                        float v=patch[k][i][a].get<float>();
                        for (const auto& p:patch[k]) v=std::min(v,p[a].get<float>());
                        return (patch[k][i][a].get<float>()-v)*76/scale;
                    };
                    corners[i]={o.x+10+offset(0),o.y+86-offset(1)};
                    draw->AddCircleFilled(corners[i],3,IM_COL32_WHITE);
                }
                draw->AddTriangle(corners[0],corners[1],corners[2],IM_COL32(26,242,209,255),2);
                if (std::string_view(k)=="original_uv") ImGui::SameLine();
            }
        }
        for (auto& [key,im]:quality_views) {
            if (key!=quality_views.front().first) ImGui::SameLine();
            ImGui::BeginGroup();
            ImGui::TextUnformatted(key=="input"?"Current":key.c_str());
            const auto o=ImGui::GetCursorScreenPos();
            const float factor=80.f/std::max(im->width,im->height);
            const int w=std::max(1,int(factor*im->width)),h=std::max(1,int(factor*im->height));
            ImGui::Dummy({120,120});
            for (int y=0;y<h;++y) for (int x=0;x<w;++x) {
                const auto* p=im->rgba.data()+4*((y*im->height/h)*im->width+x*im->width/w);
                const float a=o.x+(40-w*.5f+x)*1.5f,b=o.y+(40-h*.5f+y)*1.5f;
                draw->AddRectFilled({a,b},{a+1.5f,b+1.5f},IM_COL32(p[0],p[1],p[2],p[3]));
            }
            ImGui::EndGroup();
        }
    }
