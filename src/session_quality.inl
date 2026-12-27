// SPDX-License-Identifier: GPL-3.0-or-later
    add("asset.open","Open a static, single-material GLB for local UV editing, without Blender.",
        false,{{"workspace",path_schema},{"input",path_schema},{"name",profile_name}},{"workspace","input"},
        [this,read_surface,add_profile](const Json& p,const cymcp::CallContext& c){
            auto next=snapshot();
            auto extracted=tools_.invoke("asset.unpack",{{"workspace",p.at("workspace")},{"input",p.at("input")},{"maps",true}},c);
            auto mesh=read_surface(extracted.at("output"));
            auto maps=extracted.at("maps");
            auto description=extracted.at("material");
            if (!maps.empty()) description["textures"]=maps;
            auto material=read_material(description);
            if (!maps.empty() && !material.unpainted_textures) throw Error("TextureRead","Could not resolve the extracted maps");
            c.cancellation.check();
            std::lock_guard lock(mutex_);
            if (next.revision!=scene_.revision) throw Error("SceneChanged","Repeat the import");
            add_profile(next,p,cymcp::path_utf8(path_of(p.at("input")).stem()),std::move(mesh));
            auto& obj=next.objects.back();
            obj.material=std::move(material);
            auto reply=describe(obj);
            reply["maps"]=maps;
            commit(std::move(next));
            return reply;
        });

    add("asset.export","Write a validated static UV0 GLB with embedded textures in a new revision. Coordinates are local.",
        false,{{"workspace",path_schema},{"id",id_schema},{"profile",contract},{"reference",path_schema},
               {"lightmap",integer(128,4096)},{"game_name",profile_name}},{"workspace","id"},
        [this](const Json& p,const cymcp::CallContext& c){
            const auto scene=snapshot();
            const auto& obj=find_object(scene,p);
            const auto& mat=obj.material;
            if (obj.material_count()!=1 || obj.rig || obj.design || obj.instance_of || obj.decal || obj.modifiers ||
                !obj.mesh->colors.empty() || !obj.mesh->uv1.empty() || !obj.mesh->uv_present ||
                mat.coating || mat.paint || mat.link || mat.shaderixel || !mat.texture_files || !mat.unpainted_textures)
                throw Error("Material","Use one static, flattened UV0 material with resolved maps");
            auto material=describe_material(mat,false);
            material["maps"]=material.at("textures");
            // These bake diagnostics stay with the document, outside the glTF material.
            if (mat.parallax.depth<=0) material["maps"].erase("height");
            material["maps"].erase("mesh_maps");
            material.erase("textures");
            cymcp::PrivateFile temp("export.tmp","");
            const auto msf=cymcp::path_utf8(temp.path().parent_path()/"mesh.msf");
            tools_.invoke("mesh.surface.save",{{"id",obj.id},{"keep_uv",true},{"path",msf}},c);
            if (scene.document_stamp!=snapshot().document_stamp) throw Error("SceneChanged","Repeat export");
            Json args{{"input",msf},{"workspace",p.at("workspace")},{"material",material},{"profile",p.value("profile","full")}};
            if (p.contains("reference")) args["reference"]=p.at("reference");
            for (auto k:{"lightmap","game_name"}) if (p.contains(k)) args[k]=p.at(k);
            return run_worker(resources_,"reconstruction.py",{{"op","asset.pack"},{"args",args}},c);
        });

    const Json entry=arguments({{"path",path_schema},{"profile",contract},{"reference",path_schema},{"name",profile_name},
        {"center",vec_schema()},{"direction",vec_schema()},{"minimum_cm",numeric(0,100000)}},{"path"});
    add("quality.batch","Audit an explicit list of static GLBs sequentially. Save a JSON report after every item.",
        false,{{"workspace",path_schema},{"items",{{"type","array"},{"minItems",1},{"maxItems",256},{"items",entry}}},
               {"profile",contract},{"uv_overlaps",flag},{"raster",flag},{"roundtrip",flag}},{"workspace","items"},
        [this,read_surface](const Json& p,const cymcp::CallContext& c){
            const auto directory=std::filesystem::absolute(path_of(p.at("workspace")));
            std::filesystem::create_directories(directory);
            const auto file=directory/("quality-"+cymcp::random_token(16)+".json");
            Json summary{{"output",cymcp::path_utf8(file)},{"requested",p.at("items").size()},{"valid",true},
                         {"items",Json::array()},{"complete",false}};
            std::size_t done=0,passed=0;
            for (const auto& item:p.at("items")) {
                c.cancellation.check();
                const auto& path=item.at("path");
                Json row{{"path",path},{"valid",false}};
                try {
                    row["name"]=item.value("name",cymcp::path_utf8(path_of(path).stem()));
                    Json spec{{"path",path},{"profile",item.value("profile",p.value("profile","full"))}};
                    if (item.contains("reference")) spec["reference"]=item.at("reference");
                    row["pbr"]=tools_.invoke("export.validate",spec,c);
                    auto source=tools_.invoke("asset.unpack",{{"workspace",p.at("workspace")},{"input",path},{"maps",false}},c);
                    auto mesh=read_surface(source.at("output"));
                    const Json opts{{"limit",8},{"intersections",true},{"resolution",4096},{"uv_overlaps",p.value("uv_overlaps",false)}};
                    auto topo=analyze_topology(mesh,opts,c.cancellation);
                    const auto& raw=topo.at("raw");
                    const auto& geom=topo.at("welded");
                    row["raw_boundary_edges"]=raw.at("boundary_edges");
                    row["welded"]=geom;
                    if (geom.at("winding_conflicts")!=0) {
                        auto ids=orientation_plan(mesh,c.cancellation);
                        row["flip_count"]=ids.size();
                        if (ids.size()>128) ids.resize(128);
                        row["flip_faces"]=ids;
                    }
                    const auto section=thickness_grid(mesh,{{"center",item.value("center",Json::array({0,0,0}))},
                        {"direction",item.value("direction",Json::array({0,0,1}))},{"minimum_cm",item.value("minimum_cm",0.)}},c.cancellation);
                    row["section"]=section;
                    bool ok=row.at("pbr").at("valid").get<bool>() && geom.at("closed_oriented_manifold").get<bool>() &&
                            geom.at("self_intersections")==0 && geom.at("components")==1 && geom.value("zero_uv_triangles",Json(nullptr))==0;
                    if (geom.contains("signed_volume_m3") && geom.at("signed_volume_m3").is_number() &&
                        geom.at("signed_volume_m3").get<double>()<=0) ok=false;
                    if (item.contains("minimum_cm") && (section["missed"]!=0 || section["unpaired"]!=0 || section["below_minimum"]!=0)) ok=false;
                    if (p.value("uv_overlaps",false) && geom.value("uv_overlap_pairs",Json(nullptr))!=0) ok=false;
                    if (p.value("raster",false) && mesh.uv_present) {
                        for (const int side:{2048,4096}) {
                            auto result=raster_quality(mesh,side,c.cancellation);
                            if (result["extra_writes"]!=0 || result["outside"]!=0) ok=false;
                            row["raster"][std::to_string(side)]=std::move(result);
                        }
                    }
                    if (p.value("roundtrip",false)) {
                        const auto folder=directory/("roundtrip-"+cymcp::random_token(16));
                        const auto document=cymcp::path_utf8(folder/"model.meshshade");
                        row["roundtrip"]={{"document",document},{"textures_ready",false}};
                        Session trial(resources_);
                        const auto& api=trial.tools();
                        api.invoke("asset.open",{{"input",path},{"workspace",p.at("workspace")}},c);
                        api.invoke("scene.save",{{"path",document},{"bundle_textures",true}},c);
                        api.invoke("scene.new",Json::object(),c);
                        api.invoke("scene.open",{{"path",document}},c);
                        const auto reopened=trial.snapshot();
                        const auto& obj=reopened.objects.at(0);
                        const auto& material=obj.material;
                        if (!material.texture_files || !material.unpainted_textures)
                            throw Error("TextureRead","Missing material after reopening "+document);
                        row["roundtrip"]["maps"]=*material.texture_files;
                        for (const auto& value:*material.texture_files) if (value.is_string()) {
                            const auto image=path_of(value);
                            if (!std::filesystem::is_regular_file(image) || image.parent_path()!=folder/"model.assets")
                                throw Error("TextureRead","Unresolved bundled map "+value.get<std::string>());
                        }
                        row["roundtrip"]["textures_ready"]=true;
                        auto out=api.invoke("asset.export",{{"workspace",cymcp::path_utf8(folder)},{"id",obj.id},
                             {"reference",path},{"profile",spec.at("profile")}},c);
                        row["roundtrip"]["output"]=out.at("output");
                        row["roundtrip"]["validation"]=out.at("validation");
                    }
                    row["valid"]=ok;
                    passed+=ok;
                } catch (const std::exception& e) {
                    c.cancellation.check();
                    row["error"]=to_utf8(e.what());
                }
                summary["items"].push_back(std::move(row));
                summary["processed"]=++done;
                summary["valid"]=passed==done;
                summary["passed"]=passed;
                summary["complete"]=done==p.at("items").size();
                write_json(file,summary,max_scene_bytes);
            }
            // Keep the response small enough for JSONL clients, the file contains the full evidence.
            if (done>8) {
                Json issues=Json::array();
                for (auto& row:summary["items"]) if (row.at("valid")==false) issues.push_back(row.at("path"));
                summary.erase("items");
                summary["review"]=std::move(issues);
            }
            return summary;
        });

    auto review=measurement;
    review["workspace"]=path_schema;
    review["reference"]=path_schema;
    review["prompt"]=path_schema;
    review["gpu"]=integer(0,63);
    review["reserve_mb"]=integer(256,65536);
    add("ai.quality.review","Review a framed view and underside with local Qwen3-VL, with measured thickness and welded topology as evidence.",
        false,review,{"workspace","id","center","direction"},[this](const Json& p,const cymcp::CallContext& c) {
            const auto id=p.at("id");
            Json probe=p;
            for (auto k:{"workspace","prompt","reference","gpu","reserve_mb"}) probe.erase(k);
            const auto grid=tools_.invoke("mesh.thickness",probe,c);
            auto topology=tools_.invoke("mesh.analyze_topology",{{"id",id},{"intersections",true},{"limit",3},{"evaluated",true}},c);
            if (topology.at("document_stamp")!=grid.at("document_stamp")) throw Error("SceneChanged","Repeat review");
            const auto& welded=topology.at("welded");
            Json evidence=Json::object();
            for (auto k:{"center_m","direction","center_cm","min_cm","max_cm","missed","unpaired","below_minimum"})
                evidence[k]=grid.at(k);
            for (auto k:{"triangles","components","self_intersections","winding_conflicts","boundary_edges","zero_uv_triangles"})
                if (welded.contains(k)) evidence[k]=welded.at(k);
            cymcp::PrivateFile front("front.png",""),below("below.png","");
            Json job{{"workspace",p.at("workspace")},{"input",cymcp::path_utf8(front.path())},
                     {"underside",cymcp::path_utf8(below.path())},{"prompt",evidence.dump()+" "+p.value("prompt","")}};
            for (auto k:{"reference","reserve_mb","gpu"}) if (p.contains(k)) job[k]=p.at(k);
            for (auto k:{"input","underside"}) {
                Json view{{"mode","raster"},{"isolate",id},{"frame_isolated",true},{"width",896},{"height",896},{"path",job.at(k)}};
                if (std::string_view(k)=="underside") view["view"]={{"pitch",-1.38}};
                tools_.invoke("render.image",view,c);
            }
            if (snapshot().document_stamp!=grid.at("document_stamp")) throw Error("SceneChanged","Repeat review");
            auto advice=run_worker(resources_,"reconstruction.py",{{"op","ai.quality.describe"},{"args",job}},c);
            advice["measurements"]=evidence;
            advice["advisory_only"]=true;
            advice["document_stamp"]=grid.at("document_stamp");
            advice["stale"]=snapshot().document_stamp!=grid.at("document_stamp");
            return advice;
        });
