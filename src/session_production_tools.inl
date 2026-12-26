// SPDX-License-Identifier: GPL-3.0-or-later
    add("mesh.generate_lods","Generate hidden static levels in a single undo step. Protect open edges, sharp features, slots, seams and masked vertices.",
        false,{{"ids",{{"type","array"},{"minItems",1},{"maxItems",max_objects},{"items",id_schema}}},
               {"ratios",{{"type","array"},{"minItems",1},{"maxItems",8},{"items",numeric(.001f,.99999f)}}},
               {"distances",{{"type","array"},{"minItems",1},{"maxItems",8},{"items",numeric(.0001f,4000000)}}},
               {"sharp_angle",numeric(0,180)}},{"ids","ratios"},
        [this](const Json& p,const cymcp::CallContext& context) {
            auto next=snapshot();
            if (next.objects.size()+p.at("ids").size()*p.at("ratios").size()>max_objects)
                throw Error("SceneLimit","Not enough scene slots for this LOD batch");
            const auto levels=p.at("ratios").get<std::vector<double>>();
            const auto distances=p.value("distances",std::vector<float>{});
            if (!distances.empty() && (distances.size()!=levels.size() ||
                std::adjacent_find(distances.begin(),distances.end(),std::greater_equal<>())!=distances.end()))
                throw Error("LOD","Provide one increasing distance in metres per requested ratio");
            double previous=1;
            for (double r:levels) {
                if (r>=previous) throw Error("LOD","Supply decreasing ratios relative to the original");
                previous=r;
            }
            std::uint64_t cursor;
            {std::lock_guard lock(mutex_);cursor=next_id_;}
            const auto start=cursor;
            auto entries=Json::array(),skipped=Json::array();
            std::map<std::uint64_t,bool> seen;
            std::map<const Mesh*,std::vector<std::shared_ptr<const Mesh>>> cache;
            for (const auto& id:p.at("ids")) {
                const auto source=find_object(next,Json{{"id",id}});
                if (!seen.emplace(source.id,true).second) throw Error("LOD","Duplicate source");
                if (source.lod_of || source.rig || source.decal || source.array_count!=1 || source.keys)
                    throw Error("LOD","Select individual static meshes");
                const auto& base=modified_mesh(source);
                if (base->indices.empty()) throw Error("LOD","No base triangles");
                auto& chain=cache[base.get()];
                const auto original=base->indices.size()/3;
                std::size_t number=0;
                for (std::size_t k=0;k<levels.size();++k) {
                    context.cancellation.check();
                    if (k>=chain.size()) {
                        const auto& prior=k?chain.back():base;
                        if (prior->indices.size()<=base->indices.size()*levels[k]) chain.push_back(prior);
                        else chain.push_back(std::make_shared<Mesh>(simplify_level(*prior,
                            levels[k]*base->indices.size()/prior->indices.size(),p.value("sharp_angle",50.),context.cancellation)));
                    }
                    const auto actual=chain[k]->indices.size()/3;
                    if (actual>=(k?chain[k-1]->indices.size()/3:original)) {
                        skipped.push_back({{"source",source.id},{"requested_ratio",levels[k]},
                                           {"reason","no_reduction"},{"triangles",actual}});
                        continue;
                    }
                    ++number;
                    auto part=geometry_copy(source,cursor++);
                    part.mesh=chain[k];
                    part.name=source.name+"_LOD"+std::to_string(number);
                    part.visible=false;
                    if (!distances.empty()) {
                        if (number==1) for (auto& old:next.objects) if (old.lod_of==source.id) {
                            old.lod_of=0;
                            old.lod_distance=0;
                        }
                        part.lod_of=source.id;
                        part.lod_distance=distances[k];
                    }
                    entries.push_back({{"source",source.id},{"id",part.id},{"level",number},{"requested_ratio",levels[k]},
                        {"distance",part.lod_distance},{"base_triangles",original},{"triangles",actual},{"ratio",double(actual)/original},
                        {"constrained",actual>std::size_t(std::llround(original*levels[k]))+1},{"sockets",part.sockets.size()}});
                    next.objects.push_back(std::move(part));
                }
            }
            std::lock_guard lock(mutex_);
            if (scene_.revision!=next.revision || next_id_!=start) throw Error("SceneChanged","Repeat the LOD batch");
            context.cancellation.check();
            if (!entries.empty()) commit(std::move(next));
            next_id_=cursor;
            return Json{{"levels",std::move(entries)},{"unique_sources",cache.size()},{"skipped",std::move(skipped)}};
        });
    const auto box=arguments({{"min",vec_schema()},{"max",vec_schema()}},{"min","max"});
    add("mesh.reconstruct_volume","Preview a voxel reconstruction in local metres. Read warnings and lost_surface for parts too thin for the grid. Apply creates a separate untextured mesh and hides the original.",
        false,{{"id",id_schema},{"operand",id_schema},{"mode",{{"enum",{"solid","base","envelope","union","intersection","difference"}}}},
               {"resolution",{{"type","integer"},{"minimum",12},{"maximum",256}}},
               {"strength",numeric(0,1)},{"dimensions",vec_schema(.0001f,10000)},{"smooth",{{"type","integer"},{"minimum",0},{"maximum",20}}},
               {"protect",{{"type","array"},{"items",box},{"maxItems",128}}},
               {"expected_document_stamp",{{"type","integer"},{"minimum",0}}},{"apply",{{"type","boolean"}}}},{"id"},
        [this](const Json& p,const cymcp::CallContext& context) {
            auto next=snapshot();
            if (p.value("expected_document_stamp",next.document_stamp)!=next.document_stamp)
                throw Error("SceneChanged","Repeat the volume preview");
            auto& obj=find_object(next,p);
            if (obj.rig || obj.decal || obj.keys || obj.array_count!=1) throw Error("Volume","Select one static object");
            Json report{{"source",obj.id},{"applied",false},{"units","metre"},{"protect",p.value("protect",Json::array())},
                        {"requires_reprojection",true},{"parameters",p}};
            const auto operation=p.value("mode","solid");
            const bool combine=operation=="union" || operation=="intersection" || operation=="difference";
            if (combine!=p.contains("operand")) throw Error("Volume","Boolean modes require a second mesh");
            std::unique_ptr<Mesh> operand;
            Object* other=nullptr;
            if (combine) {
                other=&find_object(next,Json{{"id",p.at("operand")}});
                if (other==&obj || other->rig || other->decal || other->keys || other->array_count!=1 ||
                    p.contains("dimensions") || p.contains("protect") || p.contains("strength"))
                    throw Error("Volume","Use distinct static operands at original scale without fill controls");
                operand=std::make_unique<Mesh>(*effective_mesh(*other));
                for (auto& v:operand->vertices)
                    v.position=object_to_local(obj,v.position+(other->position-obj.position));
                report["operand"]=other->id;
            }
            auto surface=std::make_shared<Mesh>(volume_surface(*modified_mesh(obj),p,report,context.cancellation,operand.get()));
            Json check=analyze_topology(*surface,Json{{"limit",16},{"intersections",true},{"raw",false}},context.cancellation);
            report["topology"]=std::move(check["welded"]);
            if (!p.value("apply",false)) return report;
            if (next.objects.size()>=max_objects) throw Error("SceneLimit","No room for reconstructed surface");
            Object part;
            part.name=obj.name+"_Volume";
            part.group=obj.group;
            part.source="mesh";
            part.mesh=std::move(surface);
            part.position=obj.position;
            part.rotation=obj.rotation;
            part.scale=obj.scale;
            part.material.color=vec3(.55f);
            part.material.roughness=.65f;
            part.material.metallic=0;
            part.dimensions=vector(report.at("dimensions"));
            obj.visible=false;
            if (other) other->visible=false;
            std::lock_guard lock(mutex_);
            if (scene_.revision!=next.revision) throw Error("SceneChanged","Repeat volume reconstruction");
            context.cancellation.check();
            report["id"]=next.selected=part.id=next_id_;
            next.objects.push_back(std::move(part));
            commit(std::move(next));
            ++next_id_;
            report["applied"]=true;
            return report;
        });
