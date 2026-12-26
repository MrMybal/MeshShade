// SPDX-License-Identifier: GPL-3.0-or-later
    int organic_mode{},organic_passes=5,organic_parts=3,organic_lightmap=512;
    float organic_amount=2,organic_detail=.8f,organic_plane{},organic_scale=.3f,organic_height{};
    bool organic_qwen{},organic_resume{},organic_nanite=true,organic_attach{};
    std::uint64_t organic_source{};
    std::array<char,64> organic_name{'S','M','_','A','s','s','e','t'};
    std::shared_ptr<const TextureImage> comparison_image;
    static constexpr const char* organic_names[]={"inflate","solidify","flatten","carve","relax","patch","erode","fracture","squash","organic","asymmetric"};

    Json brush_parameters() const {
        return {{"min",region_min},{"max",region_max},{"falloff",region_fade},{"direction",quality_axis},
            {"amount_cm",organic_amount},{"max_move_cm",quality_cap},{"iterations",organic_passes},{"detail",organic_detail},
            {"wavelength",organic_scale},{"plane_m",organic_plane},{"seed",reconstruction_seed},{"reduce_on_collision",quality_reduce}};
    }

    std::array<char,129> morph_name{};
    int morph_category = 3;
    void morph_controls(const Object& obj, auto& run) {
        if (ImGui::CollapsingHeader("Morph targets")) {
            ImGui::InputText("Target name", morph_name.data(), morph_name.size());
            ImGui::Combo("CyDNA category", &morph_category,
                "Style\0Body identity\0Face identity\0Anatomical slider\0Asymmetry\0FACS expression\0FACS corrective\0");
            ImGui::BeginDisabled(!morph_name[0]);
            if (ImGui::Button("Create or edit solo"))
                run("mesh.morph.edit", {{"id",obj.id},{"name",morph_name.data()},
                    {"category",std::string(morph_categories[morph_category])}});
            ImGui::EndDisabled();
            if (!obj.morph_edit.empty()) {
                ImGui::SameLine();
                if (ImGui::Button("Finish sculpt")) run("mesh.morph.edit", {{"id",obj.id}});
            }
            for (const auto& morph : obj.morphs) {
                ImGui::PushID(morph.name.c_str());
                if (ImGui::SmallButton("Edit")) run("mesh.morph.edit", {{"id",obj.id},{"name",morph.name}});
                ImGui::SameLine();
                // One edit when the slider is released, so that a drag is one undo step.
                const auto slider = ImGui::GetID(morph.name.c_str());
                auto value = face_slider == slider ? face_weight : morph.weight;
                ImGui::SliderFloat(morph.name.c_str(), &value, 0, 1);
                if (ImGui::IsItemActive()) {
                    face_slider = slider;
                    face_weight = value;
                } else if (face_slider == slider) face_slider = 0;
                if (ImGui::IsItemDeactivatedAfterEdit())
                    invoke("mesh.morph.apply", {{"id",obj.id},{"name",morph.name},{"weight",value}}, "Blend updated");
                ImGui::PopID();
            }
        }
        if (!obj.morph_edit.empty()) ImGui::TextWrapped("Editing %s at full weight.", obj.morph_edit.c_str());
    }

    void organic_panel(const Object& obj,auto& run) {
        morph_controls(obj, run);
        if (obj.morph_edit.empty()) ImGui::TextWrapped("Local metres. Use Regions for protection masks and clearance. Apply keeps the original as a hidden source.");
        ImGui::Combo("Sculpt",&organic_mode,"Inflate volume\0Solidify region\0Flatten base\0Carve\0Surface relax\0Rebuild patch\0Erode\0Fracture\0Squash\0Organic variation\0Asymmetry\0");
        ImGui::DragFloat3("Minimum",region_min,.01f);
        ImGui::DragFloat3("Maximum",region_max,.01f);
        ImGui::DragFloat("Blend (m)",&region_fade,.005f,0,1000);
        if (organic_mode==1 || organic_mode==2 || organic_mode==8 || organic_mode==10) ImGui::DragFloat3("Axis",quality_axis,.01f);
        if (organic_mode==2) ImGui::DragFloat("Plane (m)",&organic_plane,.01f);
        ImGui::DragFloat(organic_mode==1?"Thickness (cm)":"Amount (cm)",&organic_amount,.1f,0,100000);
        ImGui::DragFloat("Maximum move (cm)",&quality_cap,.1f,.001f,100000);
        ImGui::SliderFloat("Preserve detail",&organic_detail,0,1);
        ImGui::SliderInt("Smoothing passes",&organic_passes,1,40);
        ImGui::Checkbox("Reduce on collision",&quality_reduce);
        if (ImGui::TreeNode("Variation settings")) {
            ImGui::InputInt("Seed",&reconstruction_seed);
            ImGui::DragFloat("Wavelength (m)",&organic_scale,.01f,.001f,10000);
            ImGui::TreePop();
        }
        auto p=brush_parameters();
        p["id"]=obj.id;
        zone_choice(obj,p);
        if (reconstruction_guard.contains("id") && reconstruction_guard.at("id")==obj.id)
            p["clearance"]={{"min",reconstruction_guard.at("min")},{"max",reconstruction_guard.at("max")}};
        auto edit=[&](const char* op,bool apply){
            p["apply"]=apply;
            if (apply && reconstruction_action==op && reconstruction_result.contains("document_stamp"))
                p["expected_document_stamp"]=reconstruction_result["document_stamp"];
            if (apply) organic_source=obj.id;
            run(op,p);
        };
        if (ImGui::Button("Preview edit")) {p["mode"]=organic_names[organic_mode];edit("mesh.organic",false);}
        ImGui::SameLine();
        if (ImGui::Button(obj.morph_edit.empty() ? "Apply to copy" : "Apply to morph")) {p["mode"]=organic_names[organic_mode];edit("mesh.organic",true);}
        ImGui::SameLine();
        if (ImGui::Button("Create 4 variants")) {
            p["modes"]={"organic","erode","fracture","asymmetric"};
            edit("mesh.organic.variants",true);
        }
        if (ImGui::TreeNode("Image-guided patch (experimental)")) {
            ImGui::TextWrapped("Input is a reference image or a saved dual.npz. The donor is fitted to the box. Existing triangles stay connected.");
            ImGui::Checkbox("Resume donor",&organic_resume);
            if (!organic_resume) ImGui::DragFloat4("Crop xyxy",reconstruction_crop,.005f,0,1);
            ImGui::BeginDisabled(!reconstruction_input[0] || !reconstruction_folder[0]);
            p["workspace"]=reconstruction_folder.data();p["input"]=reconstruction_input.data();
            p["resume"]=organic_resume;
            if (!organic_resume) {
                p["crop"]=reconstruction_crop;
                p["gpu"]=reconstruction_gpu;
                p["reserve_mb"]=reconstruction_reserve;
                p["remote"]=reconstruction_remote;
            }
            if (ImGui::Button("Preview donor")) edit("ai.mesh.patch",false);
            ImGui::SameLine();
            if (ImGui::Button("Fit to copy")) edit("ai.mesh.patch",true);
            ImGui::EndDisabled();
            ImGui::TreePop();
        }
    }

    void production_panel(const Object& obj,auto& run) {
        if (ImGui::Button("Use selection as source")) organic_source=obj.id;
        ImGui::SameLine();
        ImGui::Text("Source %llu   Target %llu",(unsigned long long)organic_source,(unsigned long long)obj.id);
        ImGui::BeginDisabled(!reconstruction_folder[0]);
        ImGui::BeginDisabled(!organic_source || organic_source==obj.id);
        Json pair{{"workspace",reconstruction_folder.data()},{"source",organic_source},{"target",obj.id}};
        ImGui::Checkbox("Local Qwen review",&organic_qwen);
        ImGui::SameLine();
        if (ImGui::Button("Compare 7 views")) {
            auto args=pair;
            args["qwen"]=organic_qwen;
            args["gpu"]=reconstruction_gpu;args["reserve_mb"]=reconstruction_reserve;
            if (reconstruction_ref[0]) args["reference"]=reconstruction_ref.data();
            run("mesh.compare_views",args);
        }
        ImGui::Checkbox("Attach if coverage passes",&organic_attach);
        ImGui::SameLine();
        if (ImGui::Button("Adaptive projection")) {
            pair["attach"]=organic_attach;
            pair["resolution"]=512<<reconstruction_atlas;
            run("material.adaptive_project",pair);
        }
        ImGui::EndDisabled();
        if (ImGui::CollapsingHeader("Unreal package")) {
            ImGui::InputText("Asset name",organic_name.data(),organic_name.size());
            ImGui::Combo("Profile",&quality_profile,"Full PBR\0QANGA 4K\0Metal / roughness\0Base colour\0");
            ImGui::InputInt("Lightmap size",&organic_lightmap);
            ImGui::SliderInt("Collision boxes",&organic_parts,1,16);
            ImGui::DragFloat("Height cm (0 keeps scale)",&organic_height,.1f,0,100000);
            ImGui::Checkbox("Request Nanite on import",&organic_nanite);
            ImGui::TextWrapped("Static GLBs with UV1, base pivot, convex boxes and import manifest. Import and verify inside Unreal.");
            if (ImGui::Button("Prepare LOD package")) {
                Json p{{"workspace",reconstruction_folder.data()},{"id",obj.id},{"name",organic_name.data()},
                       {"profile",quality_profiles[quality_profile]},{"lightmap",organic_lightmap},
                       {"collision_parts",organic_parts},{"nanite",organic_nanite}};
                if (organic_height>0) p["height_cm"]=organic_height;
                    if (reconstruction_guard.contains("id") && reconstruction_guard.at("id")==obj.id)
                        p["clearance"]={{"min",reconstruction_guard.at("min")},{"max",reconstruction_guard.at("max")}};
                run("unreal.prepare",p);
            }
        }
        ImGui::EndDisabled();
    }
    // Region zero shows the comparison, the next three show review thumbnails.
    static constexpr int canvas_width=1120,canvas_height=480,thumbnail_side=240;

    // Average the source into a texture once instead of drawing one rectangle per pixel every frame.
    void draw_picture(std::size_t region,const std::shared_ptr<const TextureImage>& image,ImVec2 low,ImVec2 high) {
        const int left=region?thumbnail_side*int(region-1):0,top=region?canvas_height:0;
        const int width=region?thumbnail_side:canvas_width,height=region?thumbnail_side:canvas_height;
        auto& texture=comparison_canvas.texture;
        if (comparison_shown[region]!=image) {
            comparison_canvas.attach(canvas_width,canvas_height+thumbnail_side);
            const auto& im=*image;
            for (int y=0;y<height;++y) {
                auto* out=static_cast<std::uint8_t*>(texture.GetPixelsAt(left,top+y));
                const auto y0=std::size_t(y)*im.height/height,y1=std::max(y0+1,std::size_t(y+1)*im.height/height);
                for (int x=0;x<width;++x,out+=4) {
                    const auto x0=std::size_t(x)*im.width/width,x1=std::max(x0+1,std::size_t(x+1)*im.width/width);
                    std::array<std::uint64_t,4> sum{};
                    for (auto j=y0;j<y1;++j) for (auto i=x0;i<x1;++i)
                        for (int c=0;c<4;++c) sum[c]+=im.rgba[4*(j*im.width+i)+c];
                    for (int c=0;c<4;++c) out[c]=std::uint8_t(sum[c]/((x1-x0)*(y1-y0)));
                }
            }
            if (texture.Status==ImTextureStatus_Destroyed) texture.SetStatus(ImTextureStatus_WantCreate);
            if (texture.Status!=ImTextureStatus_WantCreate) ImTextureDataQueueUpload(&texture,left,top,width,height);
            comparison_shown[region]=image;
        }
        // Half a texel inside each region keeps its neighbours out of the filter.
        const float u=1.f/canvas_width,v=1.f/(canvas_height+thumbnail_side);
        ImGui::GetWindowDrawList()->AddImage(texture.GetTexRef(),low,high,{(left+.5f)*u,(top+.5f)*v},
            {(left+width-.5f)*u,(top+height-.5f)*v});
    }

    void display_comparison() {
        if (!comparison_image) return;
        ImGui::TextWrapped("Source / edit / difference     Red lost, cyan gained");
        ImGui::TextWrapped("Front, right, back, left, top, bottom, oblique");
        const auto o=ImGui::GetCursorScreenPos();
        constexpr int w=280,h=120;
        const float k=std::max(.1f,std::min(2.5f,ImGui::GetContentRegionAvail().x/w));
        ImGui::Dummy({w*k,h*k});
        draw_picture(0,comparison_image,o,{o.x+w*k,o.y+h*k});
    }
