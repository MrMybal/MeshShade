// SPDX-License-Identifier: GPL-3.0-or-later
    add("mesh.transfer_attributes","Measure or transfer linear RGBA, sculpt masks, UV1 to UV3 and polygon materials onto a static mesh. Retains the target UV0. The extra UVs need one, so a target without UV0 takes that of the source as well.",
        false,{{"source",id_schema},{"target",id_schema},{"fit_bounds",{{"type","boolean"}}},{"colors",{{"type","boolean"}}},{"mask",{{"type","boolean"}}},
               {"uv1",{{"type","boolean"}}},{"materials",{{"enum",{"none","atlas","copy"}}}},
               {"max_distance",numeric(0,4000000)},{"apply",{{"type","boolean"}}},
               {"expected_document_stamp",{{"type","integer"},{"minimum",0}}}},{"source","target"},
        [this](const Json& p,const cymcp::CallContext& context) {
            auto next=snapshot();
            if (next.document_stamp!=p.value("expected_document_stamp",next.document_stamp))
                throw Error("SceneChanged","Repeat the attribute transfer preview");
            const auto& source=find_object(next,Json{{"id",p.at("source")}});
            auto& target=find_object(next,Json{{"id",p.at("target")}});
            if (source.id==target.id || source.decal || target.decal || source.array_count!=1 || target.array_count!=1 ||
                target.modifiers || target.rig || target.instance_of || target.design || !target.sculpt_levels.empty())
                throw Error("Transfer","Use two distinct meshes and an independent static target without modifiers");
            const auto fitted=projection_source(source,target,p.value("fit_bounds",false));
            const auto& from=effective_mesh(fitted);
            const auto& to=*effective_mesh(target);
            if (from->indices.empty() || to.indices.empty()) throw Error("Transfer","Expected two nonempty surfaces");
            // An unchanged copy can have a different colour on each side of a UV seam.
            // A nearest-triangle tie would select the same colour for both corners.
            const auto offset=target.position-fitted.position;
            const bool exact=from->indices==to.indices && from->face_sizes==to.face_sizes &&
                std::ranges::equal(from->vertices,to.vertices,[&](const Vertex& a,const Vertex& b){
                    return a.position==b.position+offset;
                });
            std::unique_ptr<MeshSurface> surface;
            if (!exact) surface=std::make_unique<MeshSurface>(from);
            const auto materials=p.value("materials","none");
            const bool colors=p.value("colors",true) && !from->colors.empty();
            const bool uv1=p.value("uv1",true) && !from->uv1.empty();
            const auto has_uv=[](const Mesh& mesh) {
                return mesh.uv_present || std::ranges::any_of(mesh.vertices,[](const Vertex& v) { return v.uv!=glm::vec2(0); });
            };
            const bool uv0=uv1 && !has_uv(to);
            const bool mask=p.value("mask",true);
            const bool apply=p.value("apply",false);
            auto mesh=apply?std::make_shared<Mesh>(*target.mesh):nullptr;
            if (mesh && colors) mesh->colors.resize(to.vertices.size());
            if (mesh && uv0) mesh->uv_present=true;
            if (mesh && uv1) for (const auto layer:Mesh::extra_uvs()) ((*mesh).*layer).assign(((*from).*layer).empty()?0:to.vertices.size(),{});
            const float distance=p.value("max_distance",4000000.f);
            auto samples=Json::array();
            double sum=0, maximum=0;
            std::size_t missing=0, face_misses=0, reversed=0;
            for (std::size_t i=0;i<to.vertices.size();++i) {
                if (i%1024==0) context.cancellation.check();
                const auto& v=to.vertices[i];
                if (exact) {
                    reversed+=glm::dot(v.normal,from->vertices[i].normal)<0;
                    if (mesh && colors) mesh->colors[i]=from->colors[i];
                    if (mesh && uv1) for (const auto layer:Mesh::extra_uvs()) if (!((*from).*layer).empty()) ((*mesh).*layer)[i]=((*from).*layer)[i];
                    if (mesh && uv0) mesh->vertices[i].uv=from->vertices[i].uv;
                    if (mesh && mask) mesh->vertices[i].mask=from->vertices[i].mask;
                    continue;
                }
                auto hit=surface->nearest(v.position+offset,distance);
                if (!hit) {
                    if (samples.size()<32) samples.push_back(i);
                    ++missing;
                    continue;
                }
                sum+=hit->distance;
                maximum=std::max(maximum,double(hit->distance));
                reversed+=glm::dot(v.normal,hit->vertex.normal)<0;
                if (!mesh) continue;
                const auto* idx=from->indices.data()+std::size_t(hit->triangle)*3;
                const auto w=hit->weights;
                const auto sample=[&](const auto& layer) {
                    return layer[idx[0]]*w.x+layer[idx[1]]*w.y+layer[idx[2]]*w.z;
                };
                if (colors) mesh->colors[i]=glm::clamp(sample(from->colors),0.f,1.f);
                if (uv1) for (const auto layer:Mesh::extra_uvs()) if (!((*from).*layer).empty()) ((*mesh).*layer)[i]=sample((*from).*layer);
                if (uv0) mesh->vertices[i].uv=from->vertices[idx[0]].uv*w.x+from->vertices[idx[1]].uv*w.y+from->vertices[idx[2]].uv*w.z;
                if (mask) mesh->vertices[i].mask=glm::clamp(from->vertices[idx[0]].mask*w.x+
                    from->vertices[idx[1]].mask*w.y+from->vertices[idx[2]].mask*w.z,0.f,1.f);
            }
            std::vector<std::size_t> counts;
            if (materials!="none") {
                if (materials=="atlas" && target.material_count()!=1)
                    throw Error("Transfer","Apply the shared atlas to a single-slot target");
                std::vector<std::uint32_t> slots;
                for (std::size_t f=0;f<from->face_count();++f)
                    slots.insert(slots.end(),from->face_width(f)/3,from->slot(f));
                counts.resize(source.material_count());
                if (mesh) mesh->face_materials.resize(to.face_count());
                std::size_t cursor=0;
                for (std::size_t f=0;f<to.face_count();++f) {
                    if (f%1024==0) context.cancellation.check();
                    if (exact) {
                        ++counts.at(from->slot(f));
                        if (mesh) mesh->face_materials[f]=from->slot(f);
                        continue;
                    }
                    const auto width=to.face_width(f);
                    vec3 center{};
                    for (std::size_t k=0;k<width;++k) center+=to.vertices[to.indices[cursor++]].position;
                    const auto hit=surface->nearest(center/float(width)+offset,distance);
                    if (!hit) {++face_misses;continue;}
                    const auto s=slots[hit->triangle];
                    ++counts.at(s);
                    if (mesh) mesh->face_materials[f]=s;
                }
                if (mesh) {
                    const auto atlas=target.material;
                    target.extra_materials.resize(source.material_count()-1);
                    for (std::size_t i=0;i<source.material_count();++i) {
                        auto& m=target.material_at(i);
                        m=materials=="atlas"?atlas:source.material_at(i);
                        m.name=source.material_at(i).name;
                        const auto& original=source.material_at(i);
                        if (colors && original.gltf && original.gltf->contains("extras") &&
                            original.gltf->at("extras").is_object() &&
                            original.gltf->at("extras").value("maskProfile","")=="qanga.ice.v1") {
                            auto info=m.gltf?*m.gltf:Json::object();
                            info["extras"]=original.gltf->at("extras");
                            info["alphaMode"]="OPAQUE";
                            m.gltf=std::make_shared<Json>(std::move(info));
                        }
                        m.link.reset();
                    }
                }
            }
            const auto matched=to.vertices.size()-missing;
            Json report{{"source",source.id},{"target",target.id},{"document_stamp",next.document_stamp},
                {"vertices",to.vertices.size()},{"matched",matched},{"misses",missing},{"missed_vertices",samples},
                {"correspondence",exact?"indexed":"nearest"},{"opposing_normals",reversed},{"max_distance_m",maximum},{"mean_distance_m",matched?sum/matched:0},
                {"colors",colors},{"mask",mask},{"uv0",uv0},{"uv1",uv1},{"materials",materials},{"slot_faces",counts},
                {"face_misses",face_misses},{"applied",false}};
            if (!apply) return report;
            if (missing || face_misses) throw Error("TransferMiss","Unmatched vertices or faces. Preview with a larger max_distance");
            target.mesh=std::move(mesh);
            target.source="mesh";
            std::lock_guard lock(mutex_);
            if (scene_.revision!=next.revision) throw Error("SceneChanged","Repeat the attribute transfer");
            context.cancellation.check();
            commit(std::move(next));
            report["applied"]=true;
            return report;
        });

    add("scene.budget","Estimate visible logical geometry and unique mesh and texture payload sizes, excluding renderer overhead.",
        true,empty,{},[this](const Json&,const auto&) {
            const auto view=snapshot();
            std::map<const Mesh*,bool> meshes;
            std::map<const TextureImage*,bool> images;
            std::uint64_t total=0,unique=0,bytes=0,pixels=0,vertices=0,draws=0;
            for (const auto& obj:view.objects) if (obj.visible) {
                const auto& m=*render_mesh(obj);
                const auto triangles=m.indices.size()/3;
                total+=triangles*obj.array_count;
                vertices+=m.vertices.size()*obj.array_count;
                draws+=obj.array_count*obj.material_count();
                if (meshes.emplace(&m,true).second) {
                    unique+=triangles;
                    bytes+=m.vertices.size()*sizeof(Vertex)+m.indices.size()*sizeof(std::uint32_t)+
                        m.face_sizes.size()+m.face_materials.size()*sizeof(std::uint32_t)+
                        (m.uv1.size()+m.uv2.size()+m.uv3.size())*sizeof(glm::vec2)+m.colors.size()*sizeof(glm::vec4);
                }
                for (std::size_t s=0;s<obj.material_count();++s) if (const auto& maps=obj.material_at(s).textures)
                    for (const auto& image:maps->images) if (image && images.emplace(image.get(),true).second) pixels+=image->rgba.size();
            }
            return Json{{"triangles",total},{"vertices",vertices},{"unique_triangles",unique},{"unique_meshes",meshes.size()},
                {"geometry_bytes",bytes},{"texture_bytes",pixels},{"unique_images",images.size()},{"slot_instances",draws}};
        });
