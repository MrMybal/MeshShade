// SPDX-License-Identifier: GPL-3.0-or-later
    bool reconstruction_open{}, reconstruction_remote{}, reconstruction_confirm{};
    int reconstruction_pack{}, reconstruction_seed=42, reconstruction_gpu{}, reconstruction_grid{};
    int reconstruction_faces=30000, reconstruction_atlas=1, reconstruction_reserve=2048;
    float reconstruction_size=1, reconstruction_crop[4]{0,0,1,1};
    float region_min[3]{-1,-1,-1}, region_max[3]{1,1,1}, region_offset[3]{}, region_fade=.05f;
    std::array<char,4097> reconstruction_folder{}, reconstruction_input{}, reconstruction_ref{};
    std::array<char,1024> reconstruction_question{};
    std::string reconstruction_text, reconstruction_action;
    std::future<Json> reconstruction_job;
    cymcp::Cancellation reconstruction_cancel;
    Json reconstruction_result;
    Json reconstruction_guard;
    double reconstruction_started{};
#include "desktop_quality.inl"
#include "desktop_organic.inl"
#include "desktop_workflow.inl"

    void reconstruction_panel(const Object* selected) {
        if (reconstruction_job.valid() && reconstruction_job.wait_for(std::chrono::seconds(0))==std::future_status::ready) {
            try {
                reconstruction_result=reconstruction_job.get();
                if (reconstruction_action=="ai.job.status" && reconstruction_result.contains("result"))
                    reconstruction_result=Json(reconstruction_result.at("result"));
                reconstruction_text=reconstruction_result.contains("analysis") ?
                    reconstruction_result.at("analysis").get<std::string>() : reconstruction_result.dump(2);
                if (reconstruction_result.contains("view_order") && reconstruction_result.contains("output"))
                    comparison_image=load_textures({{"base_color",reconstruction_result.at("output")}})->images[0];
                if (reconstruction_result.contains("measurements")) {
                    reconstruction_text="Measured\n"+reconstruction_result.at("measurements").dump(2)+
                        (reconstruction_result.value("stale",false)?"\nScene changed since review":"")+
                        "\n\nQwen visual suggestions (verify manually)\n"+reconstruction_text;
                    for (auto k:{"reference","input","underside"}) if (reconstruction_result.at("views").contains(k))
                        quality_views.emplace_back(k,load_textures({{"base_color",reconstruction_result["views"][k]}})->images[0]);
                }
            } catch (const std::exception& e) {reconstruction_text=to_utf8(e.what());}
        }
        if (!reconstruction_open) return;
        ImGui::SetNextWindowSize({830,800},ImGuiCond_FirstUseEver);
        if (!ImGui::Begin("AI Reconstruction",&reconstruction_open)) {ImGui::End();return;}
        const bool busy=reconstruction_job.valid();
        auto run=[this](std::string op,Json args){
            if (reconstruction_job.valid()) return;
            reconstruction_cancel={};
            reconstruction_action=op;
            reconstruction_started=ImGui::GetTime();
            reconstruction_text.clear();
            quality_views.clear();
            comparison_image.reset();
            reconstruction_result=nullptr;
            reconstruction_job=std::async(std::launch::async,
                [tools=&session.tools(),op,args=std::move(args),token=reconstruction_cancel]() mutable {
                    cymcp::CallContext c;
                    c.cancellation=token;
                    if (op=="batch.manifest") {
                        auto entries=read_json(path_of(args.at("manifest")),1024*1024);
                        args.erase("manifest");
                        args["items"]=std::move(entries);
                        return tools->invoke("quality.batch",args,c);
                    }
                    if (op=="compare.selection") {
                        const auto id=args.at("id");
                        args.erase("id");
                        cymcp::PrivateFile capture("render.png","");
                        const auto path=cymcp::path_utf8(capture.path());
                        tools->invoke("render.image",{{"path",path},{"mode","raster"},{"isolate",id},{"frame_isolated",true},
                                      {"width",1024},{"height",1024}},c);
                        args["input"]=path;
                        return tools->invoke("ai.reference.compare",args,c);
                    }
                    return tools->invoke(op,args,c);
                });
        };
        ImGui::BeginDisabled(busy);
        ImGui::SetNextItemWidth(-125);
        ImGui::InputTextWithHint("Workspace","Absolute project folder",reconstruction_folder.data(),reconstruction_folder.size());
        ImGui::SetNextItemWidth(-125);
        ImGui::InputTextWithHint("Input","Image, dual.npz, MSF or GLB",reconstruction_input.data(),reconstruction_input.size());
        ImGui::SetNextItemWidth(-125);
        ImGui::InputTextWithHint("Reference","Original PNG / JPEG",reconstruction_ref.data(),reconstruction_ref.size());
        const bool ready=reconstruction_folder[0] && reconstruction_input[0];
        Json base{{"workspace",reconstruction_folder.data()},{"input",reconstruction_input.data()},
                  {"gpu",reconstruction_gpu},{"reserve_mb",reconstruction_reserve},{"remote",reconstruction_remote}};
        if (ImGui::BeginTabBar("##reconstruction-tabs")) {
            if (ImGui::BeginTabItem("Components")) {
                if (ImGui::Button("Inspect hardware")) run("ai.hardware.inspect",Json::object());
                ImGui::SameLine();
                if (ImGui::Button("Installed components")) run("ai.components.list",Json::object());
                static constexpr const char* names[]={"geometry","segmentation","qwen","trellis"};
                if (ImGui::Combo("Component",&reconstruction_pack,
                    "Geometry and UVs (500 MiB)\0U2NetP (600 MiB)\0Qwen3-VL 8B (6.5 GiB)\0LocalMesh / TRELLIS.2 (30 GiB)\0"))
                    reconstruction_confirm=false;
                ImGui::TextWrapped("Disk budgets are estimates. Python components use uv. All downloads go to the local AI store.");
                if (reconstruction_pack==3) {
                    ImGui::TextWrapped("Experimental. Requires NVIDIA CUDA, Git and approved access to DINOv3. Linux builds CUDA extensions from source.");
                    ImGui::TextLinkOpenURL("DINOv3 access and terms","https://huggingface.co/facebook/dinov3-vitl16-pretrain-lvd1689m");
                }
                ImGui::Checkbox("Download selected runtime and weights",&reconstruction_confirm);
                ImGui::BeginDisabled(!reconstruction_confirm);
                if (ImGui::Button("Install / verify")) {
                    run("ai.components.install",{{"component",names[reconstruction_pack]},{"confirm",true}});
                    reconstruction_confirm=false;
                }
                ImGui::EndDisabled();
                ImGui::SameLine();
                if (ImGui::Button("Verify files")) run("ai.components.verify",{{"component",names[reconstruction_pack]}});
                ImGui::EndTabItem();
            }
            if (ImGui::BeginTabItem("References")) {
                ImGui::InputTextWithHint("Question","Optional review instructions",reconstruction_question.data(),reconstruction_question.size());
                ImGui::DragFloat4("Crop XYXY",reconstruction_crop,.005f,0,1);
                ImGui::BeginDisabled(!ready);
                if (ImGui::Button("Isolate subject")) {
                    auto p=base;p["crop"]=reconstruction_crop;p["method"]="u2net";run("ai.reference.segment",p);
                }
                ImGui::SameLine();
                if (ImGui::Button("Crop only")) {
                    auto p=base;p["crop"]=reconstruction_crop;p["method"]="alpha";run("ai.reference.segment",p);
                }
                ImGui::SameLine();
                auto args=base;
                if (reconstruction_question[0]) args["prompt"]=reconstruction_question.data();
                if (ImGui::Button("Analyze")) run("ai.reference.analyze",args);
                if (reconstruction_result.contains("crops")) {
                    int index=0;
                    for (const auto& box:reconstruction_result.at("crops")) {
                        if (!box.is_array() || box.size()!=4 || !std::ranges::all_of(box,[](const Json& n){return n.is_number();})) continue;
                        if (ImGui::SmallButton(("Use crop "+std::to_string(++index)+" "+box.dump()).c_str()))
                            for (int d=0;d<4;++d) reconstruction_crop[d]=box.at(d).get<float>();
                    }
                }
                args["reference"]=reconstruction_ref.data();
                ImGui::BeginDisabled(!reconstruction_ref[0]);
                if (ImGui::Button("Compare images")) run("ai.reference.compare",args);
                ImGui::EndDisabled();
                ImGui::EndDisabled();
                ImGui::BeginDisabled(!selected || !reconstruction_ref[0] || !reconstruction_folder[0]);
                if (ImGui::Button("Render selection and compare") && selected) {
                    args["id"]=selected->id;run("compare.selection",args);
                }
                ImGui::EndDisabled();
                ImGui::EndTabItem();
            }
            if (ImGui::BeginTabItem("Surface")) {
                if (reconstruction_folder[0] && ImGui::Button("Last workspace job"))
                    run("ai.job.status",{{"workspace",reconstruction_folder.data()}});
                if (reconstruction_input[0] && ImGui::Button("Load MSF from input"))
                    run("mesh.surface.load",{{"path",reconstruction_input.data()}});
                ImGui::InputInt("Seed",&reconstruction_seed);
                ImGui::Combo("Shape grid",&reconstruction_grid,"512\0" "1024\0" "1536\0");
                ImGui::DragFloat("Longest axis (m)",&reconstruction_size,.01f,.0001f,10000);
                ImGui::BeginDisabled(!ready);
                auto shape=base;
                shape["seed"]=reconstruction_seed;
                shape["resolution"]=512*(1+reconstruction_grid);
                shape["size_m"]=reconstruction_size;
                if (ImGui::Button("Decode image")) run("ai.mesh.generate",shape);
                ImGui::SameLine();
                if (ImGui::Button("Recover dual.npz locally"))
                    run("ai.mesh.resume",{{"input",reconstruction_input.data()},{"workspace",reconstruction_folder.data()},{"size_m",reconstruction_size}});
                ImGui::InputInt("Triangle target",&reconstruction_faces,1000,10000);
                ImGui::Checkbox("Prioritize detail inside Regions box",&focus_retopology);
                if (ImGui::Button("Simplify and unwrap")) {
                    auto p=base;p["faces"]=reconstruction_faces;
                    if (focus_retopology) p["focus"]={{"min",region_min},{"max",region_max},{"weight",2.5}};
                    run("ai.mesh.retopology",p);
                }
                ImGui::EndDisabled();
                if (selected && reconstruction_folder[0]) {
                    if (ImGui::Button("Save selected shape for retopology")) {
                        auto file=path_of(Json(reconstruction_folder.data()))/("surface-"+cymcp::random_token(8)+".msf");
                        run("mesh.surface.save",{{"id",selected->id},{"path",cymcp::path_utf8(file)}});
                    }
                }
                ImGui::Combo("Texture size",&reconstruction_atlas,"512\0" "1024\0" "2048\0" "4096\0");
                const bool bake=selected && reconstruction_folder[0] && ImGui::Button("Selected high to UV mesh + bake");
                const bool finish=selected && reconstruction_folder[0] && reconstruction_ref[0] &&
                    ImGui::Button("Selected high + reference to finished PBR GLB");
                if (bake || finish) {
                    const auto folder=path_of(Json(reconstruction_folder.data()));
                    const auto name="projection-"+cymcp::random_token(12);
                    Json steps=Json::array({
                        {{"op","mesh.surface.save"},{"args",{{"id",selected->id},{"path",cymcp::path_utf8(folder/(name+".msf"))}}}},
                        {{"op","ai.mesh.retopology"},{"args",{{"workspace",reconstruction_folder.data()},{"input","$previous.output"},
                            {"faces",reconstruction_faces},{"remote",reconstruction_remote}}}},
                        {{"op","mesh.surface.load"},{"args",{{"path","$previous.surface"},{"name","UV target"}}}},
                        {{"op","material.bake_high_to_low"},{"args",{{"high",selected->id},{"low","$previous.id"},
                            {"directory",cymcp::path_utf8(folder/name)},{"attach",true},{"resolution",512<<reconstruction_atlas},
                            {"transfer_material",false},{"max_miss_ratio",.05}}}}
                    });
                    if (finish) {
                        shape["input"]="$steps/1/result/output";
                        shape["atlas"]=512<<reconstruction_atlas;
                        shape["reference"]=reconstruction_ref.data();
                        steps.push_back({{"op","ai.mesh.texture"},{"args",shape}});
                        steps.push_back({{"op","ai.mesh.finish"},{"args",{
                            {"workspace",reconstruction_folder.data()},{"input","$steps/1/result/output"},
                            {"normal","$steps/3/result/maps/normal"},{"ao","$steps/3/result/maps/ao"},
                            {"directx_normal","$steps/3/result/directx_normal"},{"texture","$previous.output"}}}});
                    }
                    run("ai.workflow.run",{{"steps",steps}});
                }
                ImGui::BeginDisabled(!ready);
                ImGui::BeginDisabled(!reconstruction_ref[0]);
                if (ImGui::Button("Texture edited GLB")) {
                    shape["atlas"]=512<<reconstruction_atlas;shape["reference"]=reconstruction_ref.data();
                    run("ai.mesh.texture",shape);
                }
                ImGui::EndDisabled();
                ImGui::EndDisabled();
                ImGui::EndTabItem();
            }
            if (ImGui::BeginTabItem("Regions")) {
                ImGui::TextWrapped("Selected mesh, local metres. The sculpt mask locks vertices. Clearance checks the surface.");
                ImGui::DragFloat3("Box minimum",region_min,.01f);
                ImGui::DragFloat3("Box maximum",region_max,.01f);
                ImGui::DragFloat3("Move XYZ",region_offset,.005f);
                ImGui::DragFloat("Falloff", &region_fade,.005f,0,1000);
                if (selected) {
                    Json p{{"id",selected->id},{"min",region_min},{"max",region_max}};
                    if (ImGui::Button("Test clearance")) run("mesh.clearance.validate",p);
                    ImGui::SameLine();
                    if (ImGui::Button("Keep box clear")) reconstruction_guard=p;
                    p["apply"]=true;p["falloff"]=region_fade;
                    ImGui::SameLine();
                    if (ImGui::Button("Protect")) run("mesh.region.protect",p);
                    ImGui::SameLine();
                    if (ImGui::Button("Release")) {auto a=p;a["value"]=0;run("mesh.region.protect",a);}
                    if (reconstruction_guard.contains("id") && reconstruction_guard.at("id")==selected->id) {
                        ImGui::TextWrapped("Keep clear %s",reconstruction_guard.dump().c_str());
                        if (ImGui::Button("Forget clearance")) reconstruction_guard=nullptr;
                        else p["clearance"]={{"min",reconstruction_guard.at("min")},{"max",reconstruction_guard.at("max")}};
                    }
                    ImGui::Checkbox("Preview only",&quality_preview);
                    ImGui::SameLine();
                    ImGui::Checkbox("Reduce on collision",&quality_reduce);
                    p["apply"]=!quality_preview;
                    p["reduce_on_collision"]=quality_reduce;
                    zone_choice(*selected,p);
                    if (ImGui::Button("Relax")) run("mesh.region.relax",p);
                    ImGui::SameLine();
                    if (ImGui::Button("Move")) {p["offset"]=region_offset;run("mesh.region.deform",p);}
                    if (ImGui::Button("Rebuild region (8 smoothing passes)")) run("mesh.region.rebuild",p);
                }
                ImGui::EndTabItem();
            }
            if (ImGui::BeginTabItem("Organic")) {
                if (selected) organic_panel(*selected,run);
                else ImGui::TextWrapped("Select a mesh to edit.");
                ImGui::EndTabItem();
            }
            if (ImGui::BeginTabItem("Quality")) {
                if (selected) quality_panel(*selected,run);
                else ImGui::TextWrapped("Select a mesh or open a static GLB in Exchange.");
                ImGui::EndTabItem();
            }
            if (ImGui::BeginTabItem("Production")) {
                if (selected) production_panel(*selected,run);
                else ImGui::TextWrapped("Select a mesh to compare, project or export.");
                ImGui::EndTabItem();
            }
            if (ImGui::BeginTabItem("Workflow")) {
                workflow_panel(run);
                ImGui::EndTabItem();
            }
            if (ImGui::BeginTabItem("Exchange")) {
                ImGui::Combo("Material profile",&quality_profile,"Full PBR\0QANGA 4K\0Metal / roughness\0Base colour\0");
                const char* profile=quality_profiles[quality_profile];
                ImGui::TextWrapped("Check GLB bindings and tangents before creating a separate Shaderixel batch project recipe.");
                ImGui::BeginDisabled(!reconstruction_input[0]);
                if (ImGui::Button("Validate GLB")) run("export.validate",{{"path",reconstruction_input.data()},{"profile",profile}});
                ImGui::EndDisabled();
                ImGui::BeginDisabled(!ready);
                ImGui::SameLine();
                if (ImGui::Button("Prepare Paint 3D batch"))
                    run("shaderixel.exchange",{{"input",reconstruction_input.data()},{"workspace",reconstruction_folder.data()},{"profile",profile}});
                if (ImGui::Button("Open static GLB")) run("asset.open",{{"input",reconstruction_input.data()},{"workspace",reconstruction_folder.data()}});
                ImGui::EndDisabled();
                ImGui::SameLine();
                ImGui::BeginDisabled(!selected || !reconstruction_folder[0]);
                if (ImGui::Button("Export selected static GLB") && selected)
                    run("asset.export",{{"workspace",reconstruction_folder.data()},{"id",selected->id},{"profile",profile}});
                ImGui::EndDisabled();
                ImGui::Separator();
                ImGui::TextWrapped("For a batch, set Input to a JSON array of objects with absolute GLB paths in the path field. Only listed files are processed.");
                ImGui::Checkbox("Raster 2K + 4K",&quality_raster);
                ImGui::SameLine();
                ImGui::Checkbox("UV overlaps",&quality_overlap);
                ImGui::Checkbox("Save, reopen and check embedded maps",&quality_roundtrip);
                ImGui::BeginDisabled(!ready);
                if (ImGui::Button("Audit list")) run("batch.manifest",{{"manifest",reconstruction_input.data()},{"workspace",reconstruction_folder.data()},
                    {"profile",profile},{"raster",quality_raster},{"uv_overlaps",quality_overlap},{"roundtrip",quality_roundtrip}});
                ImGui::EndDisabled();
                ImGui::EndTabItem();
            }
            ImGui::EndTabBar();
        }
        ImGui::Separator();
        ImGui::SetNextItemWidth(105);
        ImGui::InputInt("GPU",&reconstruction_gpu);
        ImGui::SameLine();
        ImGui::SetNextItemWidth(125);
        ImGui::InputInt("Reserve MiB",&reconstruction_reserve,256);
        ImGui::SameLine();
        ImGui::Checkbox("SSH peer",&reconstruction_remote);
        if (reconstruction_remote) ImGui::TextWrapped("Reference and inference jobs send the input files to MESHSHADE_AI_SSH.");
        if (reconstruction_result.is_object() && reconstruction_result.contains("output")) {
            const auto path=reconstruction_result.at("output").get<std::string>();
            if (ImGui::Button("Use result as input"))
                std::snprintf(reconstruction_input.data(),reconstruction_input.size(),"%s",path.c_str());
            ImGui::SameLine();
            if (path.ends_with(".msf") && ImGui::Button("Add to scene"))
                run("mesh.surface.load",{{"path",path}});
            if (reconstruction_result.contains("surface") && path_of(Json(path)).filename()=="finished.glb") {
                if (ImGui::Button("Open finished PBR mesh")) {
                    const auto folder=path_of(Json(path)).parent_path();
                    Json maps{{"directx_normal",false}};
                    for (std::string key:{"base_color","normal","orm"})
                        maps[key]=cymcp::path_utf8(folder/(key+".png"));
                    Json steps=Json::array({
                        {{"op","mesh.surface.load"},{"args",{{"path",reconstruction_result.at("surface")},{"name","Finished PBR"}}}},
                        {{"op","material.shaderixel_textures"},{"args",{{"id","$previous.id"},{"maps",maps}}}}
                    });
                    run("ai.workflow.run",{{"steps",steps}});
                }
            } else if (reconstruction_result.contains("surface")) {
                if (ImGui::Button("Add UV mesh")) run("mesh.surface.load",{{"path",reconstruction_result.at("surface")}});
            } else if (path.ends_with(".glb") && ImGui::Button("Import GLB"))
                run("scene.import_file",{{"path",path},{"animation",false}});
        }
        ImGui::EndDisabled();
        if (busy) {
            ImGui::Text("%s   %.0f s",reconstruction_action.c_str(),ImGui::GetTime()-reconstruction_started);
            ImGui::SameLine();
            if (ImGui::Button("Cancel job")) reconstruction_cancel.cancel();
        }
        if (!reconstruction_text.empty()) {
            quality_results(selected);
            display_comparison();
            if (ImGui::SmallButton("Copy report")) ImGui::SetClipboardText(reconstruction_text.c_str());
            ImGui::BeginChild("##report");
            ImGui::TextWrapped("%s",reconstruction_text.c_str());
            ImGui::EndChild();
        }
        ImGui::End();
    }
