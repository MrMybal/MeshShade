// SPDX-License-Identifier: GPL-3.0-or-later
    const auto job=[&](const char* op,const char* desc,Json props,std::vector<std::string> required,bool query=false) {
        add(op,desc,query,std::move(props),std::move(required),
            [this,name=std::string(op)](const Json& p,const cymcp::CallContext& c) {
                return run_worker(resources_,"reconstruction.py",Json{{"op",name},{"args",p}},c);
            });
    };
    const Json component{{"type","string"},{"enum",{"geometry","segmentation","qwen","trellis"}}};
    job("ai.hardware.inspect","Probe host, cgroup, disk and live NVIDIA budgets.",empty,{},true);
    job("ai.components.list","Inspect optional runtimes and weights.",empty,{},true);
    job("ai.components.install","Install an optional component in the private AI store after explicit consent.",
        {{"component",component},{"confirm",flag}},{"component","confirm"});
    job("ai.components.verify","Verify the installed artifact inventory and checksums.",{{"component",component}},{"component"},true);
    job("ai.job.status","Read a reconstruction workspace status and last completed checkpoint.",{{"workspace",path_schema}},{"workspace"},true);
    const Json schedule=arguments({{"policy",{{"type","string"},{"enum",{"local","auto","peer"}}}},
        {"peers",{{"type","array"},{"minItems",1},{"maxItems",8},{"items",profile_name}}},
        {"allow_reduce",flag},{"cache_mb",integer(1,10000000)},{"reserve_ram_mb",integer(256,1000000)}},{});
    job("ai.scheduler.inspect","Check live resource budgets and select an eligible worker.",
        {{"component",component},{"schedule",schedule},{"resolution",{{"type","integer"},{"enum",{512,1024,1536}}}},
         {"reserve_mb",integer(256,65536)},{"gpu",integer(0,63)}},{"component"});
    const Json base{{"workspace",path_schema},{"input",path_schema},{"remote",flag},{"gpu",integer(0,63)},
                    {"reserve_mb",integer(256,65536)},{"schedule",schedule}};
    auto ref=base;
    ref["prompt"]=path_schema;
    ref["comparison_sheet"]=flag;
    job("ai.reference.analyze","Review an image using Qwen3-VL. The response is descriptive data.",ref,{"workspace","input"});
    ref["reference"]=path_schema;
    job("ai.reference.compare","Compare reference and rendered image with Qwen3-VL.",ref,{"workspace","input","reference"});
    auto seg=base;
    seg["crop"]={{"type","array"},{"minItems",4},{"maxItems",4},{"items",numeric(0,1)}};
    seg["method"]={{"type","string"},{"enum",{"alpha","u2net"}}};
    job("ai.reference.segment","Crop normalized xyxy and isolate the subject using alpha or U2Net.",seg,{"workspace","input"});
    auto shape=base;
    shape["seed"]=integer(0,2147483647);
    shape["resolution"]={{"type","integer"},{"enum",{512,1024,1536}}};
    shape["size_m"]=numeric(.0001f,10000);
    job("ai.mesh.generate","Decode LocalMesh TRELLIS.2 without baking. Save dual.npz and MSF1.",shape,{"workspace","input","seed"});
    job("ai.mesh.resume","Resume an existing dual.npz surface without sampling.",{{"workspace",path_schema},{"input",path_schema},
        {"size_m",numeric(.0001f,10000)}},{"workspace","input"});
    auto texture=shape;
    texture["reference"]=path_schema;
    texture["atlas"]={{"type","integer"},{"enum",{512,1024,2048,4096}}};
    job("ai.mesh.texture","Texture a validated GLB with the reference and a separate seed.",texture,{"workspace","input","reference","seed"});
    auto retopo=base;
    retopo["faces"]=integer(4,20000000);
    retopo["focus"]=arguments({{"min",vec_schema()},{"max",vec_schema()},{"weight",numeric(1,8)}},{"min","max"});
    job("ai.mesh.retopology","Simplify a surface and rebuild UV0 with xatlas. Keep the high source.",retopo,{"workspace","input","faces"});
    job("ai.mesh.finish","Combine an original UV mesh, TRELLIS texture, normal and AO. Write a checked GLB with tangent frames.",
        {{"workspace",path_schema},{"input",path_schema},{"texture",path_schema},{"normal",path_schema},
         {"ao",path_schema},{"directx_normal",flag}},{"workspace","input","texture","normal","ao"});
    const Json contract{{"type","string"},{"enum",{"full","metal_rough","qanga","color"}}};
    const Json channels{{"type","array"},{"items",profile_name},{"minItems",1},{"maxItems",5}};
    job("export.validate","Audit a GLB against a PBR profile and optionally compare original maps byte for byte.",
        {{"path",path_schema},{"channels",channels},{"profile",contract},{"reference",path_schema}},{"path"},true);
    job("shaderixel.exchange","Publish a new GLB revision, mask definitions and a Paint 3D batch recipe.",
        {{"workspace",path_schema},{"input",path_schema},{"mask",path_schema},{"semantics",{{"type","object"}}},
         {"profile",contract},{"channels",channels}},{"workspace","input"});
    job("asset.unpack","Extract a static GLB into a separate editable surface and optional UV0 PNGs.",
        {{"workspace",path_schema},{"input",path_schema},{"maps",flag}},{"workspace","input"});
#include "session_quality.inl"
#include "session_organic.inl"
#include "session_game.inl"
    const Json stage{{"type","object"},{"required",{"op","args"}},{"additionalProperties",false},
        {"properties",{{"op",{{"enum",{"ai.reference.analyze","ai.reference.segment","ai.reference.compare",
            "ai.mesh.generate","ai.mesh.resume","ai.mesh.texture","ai.mesh.retopology","ai.mesh.finish","mesh.surface.load",
            "mesh.surface.save","mesh.region.protect","mesh.region.deform","mesh.region.relax","mesh.region.rebuild","mesh.clearance.validate",
            "mesh.analyze_topology","mesh.reconstruct_volume","material.bake_high_to_low","material.shaderixel_textures","uv.repair",
            "mesh.thickness","mesh.region.consolidate","uv.raster_check","uv.repair_local","mesh.repair_orientation",
            "asset.open","asset.export","asset.unpack","ai.quality.review","quality.batch","export.validate","shaderixel.exchange",
            "rig.transfer_skin","rig.refit_armature","mesh.rbf_fit_asset","mesh.verify_canonical",
            "mesh.morph.extract_delta","mesh.morph.extract_zone","mesh.morph.apply","mesh.morph.save","mesh.morph.load","mesh.morph.freeze","mesh.morph.export_cydna",
            "mesh.zone.store","mesh.zone.load","mesh.zone.list","mesh.zone.remove","mesh.zone.copy",
            "view.photo.load","view.photo.mark","view.photo.contour","view.photo.solve","view.photo.open","view.photo.save",
            "mesh.photo.measure","mesh.photo.fit_shape","mesh.preview_image","mesh.face.check","mesh.face.seat_lids","mesh.face.bake","mesh.export_unreal_update",
            "mesh.organic","mesh.organic.variants","mesh.organic.bridge","mesh.compare_views","material.adaptive_project",
            "ai.mesh.patch","mesh.generate_lods","unreal.prepare","ai.scheduler.inspect"}}}},{"args",{{"type","object"}}}}}};
    const auto node=arguments({{"key",profile_name},{"op",stage.at("properties").at("op")},{"args",{{"type","object"}}},
        {"after",{{"type","array"},{"maxItems",64},{"items",profile_name}}},{"x",numeric(-100000,100000)},{"y",numeric(-100000,100000)}},
        {"key","op","args"});
    const Json graph=arguments({{"nodes",{{"type","array"},{"items",node},{"minItems",1},{"maxItems",64}}}},{"nodes"});
    add("workflow.run","Validate and run a dependency graph in an isolated scene. Reuse verified file stages and checkpoint the graph.",
        false,{{"workspace",path_schema},{"graph",graph},{"plan_only",flag},{"schedule",schedule}},
        {"workspace","graph"},[this](const Json& p,const cymcp::CallContext& c){return production_graph(resources_,p,c);});
    add("ai.workflow.run","Run ordered steps. Use $previous.output, $previous.surface, $previous.id or $steps/0/result/output. Stop at failed checks. Each scene edit has its own undo.",
        false,{{"steps",{{"type","array"},{"minItems",1},{"maxItems",32},{"items",stage}}}},{"steps"},
        [this](const Json& params,const cymcp::CallContext& ctx) {
            Json reports=Json::array();
            bool ok=true;
            for (const auto& step:params.at("steps")) {
                ctx.cancellation.check();
                auto args=step.at("args");
                const auto op=step.at("op").get<std::string>();
                for (auto& v:args) if (v.is_string()) {
                    const auto text=v.get<std::string>();
                    if (text.starts_with("$steps/")) {
                        const auto& source=reports.at(Json::json_pointer(text.substr(6)));
                        if (!source.is_primitive()) throw Error("Workflow","Expected a scalar result field");
                        v=source;
                    } else if (text=="$previous.output" || text=="$previous.id" || text=="$previous.surface") {
                        const auto key=text.substr(10);
                        if (reports.empty() || !reports.back().at("result").contains(key))
                            throw Error("Workflow","Missing previous field "+key);
                        v=reports.back().at("result").at(key);
                    }
                }
                auto result=tools_.invoke(op,args,ctx);
                ok=result.value("valid",true) && result.value("surface_clear",true) &&
                   !(args.value("attach",false) && result.value("reason","")=="coverage");
                reports.push_back({{"op",op},{"result",std::move(result)}});
                if (!ok) break;
            }
            Json reply{{"ok",ok}};
            if (ok && !reports.empty()) {
                const auto& last=reports.back().at("result");
                for (auto key:{"output","surface"}) if (last.contains(key)) reply[key]=last.at(key);
            }
            reply["steps"]=std::move(reports);
            return reply;
        });
