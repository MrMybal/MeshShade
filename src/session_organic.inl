// SPDX-License-Identifier: GPL-3.0-or-later
    Json brush=region_box;
    brush["zone"]=morph_name_schema;
    brush.update(contact_fields);
    brush.update(Json{{"direction",vec_schema()},{"amount_cm",numeric(0,100000)},{"max_move_cm",numeric(.001f,100000)},
        {"falloff",numeric(0,10000)},{"plane_m",numeric(-100000,100000)},{"detail",numeric(0,1)},
        {"wavelength",numeric(.0001f,10000)},{"chips",numeric(0,2)},{"iterations",integer(1,40)},{"reduce_on_collision",flag},
        {"seed",integer(0,2147483600)},{"apply",flag},{"expected_document_stamp",{{"type","integer"},{"minimum",0}}},
        {"clearance",arguments({{"min",vec_schema()},{"max",vec_schema()}},{"min","max"})}});
    auto edit=brush;
    edit["mode"]={{"type","string"},{"enum",{"inflate","solidify","flatten","carve","relax","patch","erode","fracture","squash","organic","asymmetric"}}};
    edit["guide"]=path_schema;
    edit["fit_guide"]=flag;
    edit["search_m"]=numeric(.00001f,100000);
    edit["replace"]=flag;
    // Moving the vertices in place keeps the skin of a rigged mesh. A static copy would lose it.
    const auto static_target=[](const Object& o,bool replace=false){
        if (o.rig && o.morph_edit.empty() && !replace) throw Error("Organic","Set replace=true to edit a rigged mesh in place");
        const char* reason=o.keys && !o.rig && o.morph_edit.empty()?"it is animated":o.decal?"it is a decal":o.instance_of?"it is a linked instance, detach it first"
            :o.lod_of?"it is a level of detail":o.design?"it is a CAD or graph object, bake it first":o.modifiers || o.array_count!=1?"it has modifiers, bake them first"
            :!o.sculpt_levels.empty()?"it has sculpt levels, bake them first":!o.mesh || o.mesh->indices.empty()?"it has no faces":nullptr;
        if (reason) throw Error("Organic","Select an independent baked static mesh. \""+o.name+"\" cannot be used: "+reason);
    };
    const auto organics=[this,static_target,clearance,read_surface,contact_options](const Json& p,const cymcp::CallContext& c) {
        auto next=snapshot();
        if (next.document_stamp!=p.value("expected_document_stamp",next.document_stamp)) throw Error("SceneChanged","Repeat preview");
        auto src=find_object(next,p);
        static_target(src,p.value("replace",false) && p.contains("mode"));
        if (!src.morph_edit.empty()) {
            if (!p.contains("mode")) throw Error("Morph", "Use a single brush on the active morph");
            src.mesh = sculpt_source(src);
        }
        const auto modes=p.value("modes",std::vector<std::string>{p.value("mode","bridge")});
        const bool multiple=p.contains("modes"),replace=!src.morph_edit.empty() || p.value("replace",false);
        if (!replace && next.objects.size()+modes.size()>max_objects) throw Error("SceneLimit","Not enough object slots");
        if (multiple && src.mesh->vertices.size()*modes.size()*sizeof(Vertex)>generation_bytes)
            throw Error("Budget","Reduce the variant count");
        std::shared_ptr<const Mesh> guide;
        if (p.contains("guide")) {
            if (modes.front()!="patch") throw Error("Guide","Choose patch mode");
            guide=std::make_shared<Mesh>(read_surface(p.at("guide")));
        }
        Json brush=p;
        std::vector<float> weights;
        if (p.contains("zone")) {
            const auto& zone=find_zone(src,p.at("zone"));
            weights=zone_weights(zone,src.mesh->vertices.size());
            const auto box=zone_bounds(*src.mesh,zone);
            brush["min"]=array(box.low-vec3(1.e-5f));
            brush["max"]=array(box.high+vec3(1.e-5f));
        } else if (modes.front()!="bridge" && (!p.contains("min") || !p.contains("max")))
            throw Error("Bounds","Give a zone, or the min and max of a box");
        const auto options=contact_options(src,p,true);
        const auto index=modes.front()=="bridge"?nullptr:deformation_index(src.mesh);
        Json variants=Json::array();
        std::vector<std::shared_ptr<Mesh>> candidates;
        for (const auto& mode:modes) {
            c.cancellation.check();
            auto m=std::make_shared<Mesh>(*src.mesh);
            auto settings=brush;
            settings["mode"]=mode;
            settings["seed"]=p.value("seed",42)+int(variants.size());
            Json trial=mode=="bridge"?organic_bridge(*m,p,c.cancellation):organic_edit(*index,*m,settings,guide,options,weights,c.cancellation);
            if (trial["valid"]==true && p.contains("clearance")) {
                auto check=clearance(*m,p.at("clearance"),c);
                trial["clearance"]=check;
                trial["valid"]=check.at("surface_clear");
            }
            if (multiple && trial["valid"]==true) {
                double nearest=1.e30;
                auto separation=[&](const Mesh& other) {
                    double total=0;
                    for (std::size_t i=0;i<m->vertices.size();++i) {
                        auto d=m->vertices[i].position-other.vertices[i].position;
                        total+=glm::dot(d,d);
                    }
                    nearest=std::min(nearest,100*std::sqrt(total/m->vertices.size()));
                };
                separation(*src.mesh);
                for (auto& prior:candidates) separation(*prior);
                trial["nearest_rms_cm"]=nearest;
                if (nearest<p.value("min_difference_cm",.01)) {
                    trial["valid"]=false;trial["reason"]="too_similar";
                }
            }
            trial["applied"]=false;
            trial["source"]=src.id;
            trial["document_stamp"]=next.document_stamp;
            if (trial["valid"]==true) candidates.push_back(std::move(m));
            variants.push_back(std::move(trial));
        }
        if (p.value("apply",false) && !candidates.empty()) {
            std::lock_guard lock(mutex_);
            if (scene_.revision!=next.revision) throw Error("SceneChanged","Repeat preview");
            std::size_t k=0;
            for (auto& trial:variants) if (trial.at("valid")==true) {
                if (replace) {
                    auto& target=find_object(next,p);
                    sculpt_target(target,candidates[k++]);
                    if (target.morph_edit.empty()) keep_edited_mesh(target);
                    trial["id"]=src.id;
                } else {
                    auto part=geometry_copy(src,next_id_++);
                    part.name=src.name+"_"+trial.value("mode","bridge")+"_"+std::to_string(k+1);
                    part.mesh=candidates[k++];
                    part.zones=src.zones;
                    part.visible=k==1;
                    if (part.visible) next.selected=part.id;
                    trial["id"]=part.id;
                    next.objects.push_back(std::move(part));
                }
                trial["applied"]=true;
            }
            if (!replace) find_object(next,p).visible=false;
            c.cancellation.check();
            commit(std::move(next));
        }
        if (!multiple) return Json(variants.at(0));
        return Json{{"variants",std::move(variants)},{"valid",!candidates.empty()},{"accepted",candidates.size()}};
    };
    add("mesh.organic","Multiscale masked edit in local metres, in a box or a named zone. Default preview. Apply creates a separate copy unless replace is requested.",
        false,edit,{"id","mode"},organics);
    auto var=brush;
    var["modes"]={{"type","array"},{"minItems",1},{"maxItems",8},
        {"items",{{"type","string"},{"enum",{"squash","inflate","asymmetric","organic","erode","fracture","carve"}}}}};
    var["min_difference_cm"]=numeric(0,100000);
    add("mesh.organic.variants","Generate seeded variants, filter collisions and reject near duplicates by RMS displacement.",
        false,var,{"id","modes"},organics);
    const Json ring{{"type","array"},{"minItems",3},{"maxItems",16384},{"items",integer(0,2147483647)}};
    add("mesh.organic.bridge","Connect two equally sized open boundary loops. A new copy requires unwrapping and projection.",
        false,{{"id",id_schema},{"first",ring},{"second",ring},{"apply",flag},{"expected_document_stamp",brush["expected_document_stamp"]}},
        {"id","first","second"},organics);

    auto prompt_patch=brush;
    prompt_patch.update(base);
    prompt_patch["crop"]=seg.at("crop");
    prompt_patch["resolution"]=shape.at("resolution");
    prompt_patch["search_m"]=edit.at("search_m");
    prompt_patch["resume"]=flag;
    add("ai.mesh.patch","Experimental. Generate a donor from the selected reference crop or resume a dual.npz. Fit the local surface with a fixed exterior.",
        false,prompt_patch,{"id","input","workspace"},[this,static_target](const Json& p,const cymcp::CallContext& c){
            const auto scene=snapshot();
            static_target(find_object(scene,p));
            if (p.value("expected_document_stamp",scene.document_stamp)!=scene.document_stamp) throw Error("SceneChanged","Repeat patch preview");
            Json job{{"workspace",p.at("workspace")},{"input",p.at("input")},{"size_m",1.}};
            const auto resume=p.value("resume",false);
            if (!resume) {
                Json segArgs{{"workspace",p.at("workspace")},{"input",p.at("input")},{"method","alpha"}};
                if (p.contains("crop")) segArgs["crop"]=p.at("crop");
                job["input"]=tools_.invoke("ai.reference.segment",segArgs,c).at("output");
                job["seed"]=p.value("seed",42);
                for (auto key:{"gpu","remote","reserve_mb","resolution","schedule"}) if (p.contains(key)) job[key]=p.at(key);
            }
            const auto donor=tools_.invoke(resume?"ai.mesh.resume":"ai.mesh.generate",job,c);
            auto editArgs=p;
            for (auto k:{"workspace","input","resume","remote","gpu","reserve_mb","resolution","crop","schedule"}) editArgs.erase(k);
            editArgs["mode"]="patch";
            editArgs["guide"]=donor.at("output");
            editArgs["expected_document_stamp"]=scene.document_stamp;
            auto result=tools_.invoke("mesh.organic",editArgs,c);
            result["experimental"]=true;
            result["donor"]=donor.at("output");
            result["conditioning"]=resume?"checkpoint":"image_crop";
            result["requires_visual_review"]=true;
            return result;
        });
    add("mesh.compare_views","Seven matched orthographic views in local coordinates. Source, edited and silhouette delta rows.",
        false,{{"source",id_schema},{"target",id_schema},{"workspace",path_schema},{"resolution",integer(64,640)},
            {"qwen",flag},{"reference",path_schema},{"gpu",integer(0,63)},{"reserve_mb",integer(256,65536)},{"minimum_iou",numeric(0,1)}},
        {"source","target","workspace"},[this](const Json& p,const cymcp::CallContext& c){
            const auto scene=snapshot();
            const auto& a=find_object(scene,Json{{"id",p["source"]}});
            const auto& b=find_object(scene,Json{{"id",p["target"]}});
            const auto folder=std::filesystem::absolute(path_of(p["workspace"]))/("compare-"+cymcp::random_token(16));
            auto result=compare_views(local_mesh(a),local_mesh(b),p.value("resolution",192),folder,c.cancellation);
            result["document_stamp"]=scene.document_stamp;
            result["valid"]=result.at("min_iou").get<double>()>=p.value("minimum_iou",0.);
            if (p.value("qwen",false)) {
                Json changes=Json::object();
                for (const auto& [view,score]:result.at("views").items())
                    changes[view]={{"lost",score["lost_px"]},{"added",score["gained_px"]}};
                Json args{{"input",result.at("output")},{"workspace",p["workspace"]},{"comparison_sheet",true},
                    {"prompt","Measured silhouette changes in pixels per view = "+changes.dump()}};
                for (auto k:{"reference","reserve_mb","gpu"}) if (p.contains(k)) args[k]=p.at(k);
                auto reply=tools_.invoke(p.contains("reference")?"ai.reference.compare":"ai.reference.analyze",args,c);
                result["advice"]=reply.at("analysis");
                result["advisory_only"]=true;
            }
            result["stale"]=snapshot().document_stamp!=scene.document_stamp;
            if (result["stale"]==true) result["valid"]=false;
            return result;
        });
    add("material.adaptive_project","Fit the projection cage to sampled surface distances. Rebuild normals and AO, transfer PBR, report misses and recoveries.",
        false,{{"source",id_schema},{"target",id_schema},{"workspace",path_schema},{"resolution",integer(64,4096)},
            {"rays",integer(4,64)},{"max_miss_ratio",numeric(0,1)},{"limit_cm",numeric(.01f,100000)},
            {"transfer_material",flag},{"attach",flag},{"expected_document_stamp",brush["expected_document_stamp"]}},
        {"source","target","workspace"},[this](const Json& p,const cymcp::CallContext& c){
            const auto scene=snapshot();
            if (scene.document_stamp!=p.value("expected_document_stamp",scene.document_stamp)) throw Error("SceneChanged","Repeat projection");
            const auto& low=find_object(scene,Json{{"id",p["target"]}});
            const auto& high=find_object(scene,Json{{"id",p["source"]}});
            auto surface=effective_mesh(low);
            if (surface->vertices.empty() || !surface->uv_present) throw Error("UV","Target must have a UV atlas");
            const float limit=p.value("limit_cm",10.f)*.01f;
            std::vector<float> distances;
            {
                MeshSurface index(effective_mesh(high));
                const auto step=std::max<std::size_t>(1,(surface->vertices.size()+4095)/4096);
                for (std::size_t i=0;i<surface->vertices.size();i+=step) {
                    c.cancellation.check();
                    auto point=surface->vertices[i].position+low.position-high.position;
                    auto hit=index.nearest(point,limit);
                    distances.push_back(hit?hit->distance:limit);
                }
            }
            std::sort(distances.begin(),distances.end());
            const float p95=distances[distances.size()*95/100],p99=distances[distances.size()*99/100];
            const float cage=std::min(limit,std::max(.0001f,1.3f*p95));
            const auto folder=std::filesystem::absolute(path_of(p["workspace"]))/("bake-"+cymcp::random_token(16));
            const auto allowed=p.value("max_miss_ratio",.01);
            Json spec{{"high",high.id},{"low",low.id},{"directory",cymcp::path_utf8(folder)},{"front",cage},{"back",cage},
                      {"nearest_distance",std::min(limit,std::max(cage,p99*1.5f))},{"directx_normal",false},
                      {"max_miss_ratio",allowed},{"attach",p.value("attach",false)},{"transfer_material",p.value("transfer_material",bool(high.material.textures))},
                      {"stabilize_normals",true},{"review_mask",true},{"expected_document_stamp",scene.document_stamp}};
            for (auto key:{"resolution","rays"}) if (p.contains(key)) spec[key]=p.at(key);
            auto result=tools_.invoke("material.bake_high_to_low",spec,c);
            result["valid"]=result["miss_ratio"].get<double>()<=allowed;
            result["p95_m"]=p95;result["p99_m"]=p99;
            result["sample_count"]=distances.size();
            result["id"]=low.id;
            result["review_mask"]=result.at("maps").at("review");
            return result;
        });
