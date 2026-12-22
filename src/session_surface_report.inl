// SPDX-License-Identifier: GPL-3.0-or-later
    tools_.add({"uv.stretch",
        "Measure texture stretching per material: share of the area beyond a ratio, percentiles, density and the largest "
        "stretched triangles with their world position. Texture scale and rotation kept from a GLB are applied. "
        "A mesh can have valid UVs and still stretch its grain.",
        arguments({{"id",id_schema},{"evaluated",{{"type","boolean"}}},{"threshold",{{"type","number"},{"minimum",1.01},{"maximum",10000},
                       {"description","Ratio between the most and least stretched directions. Default 4."}}},
                   {"channel",{{"enum",{"uv","uv1","uv2","uv3"}}}},{"texture_transform",{{"type","boolean"},{"description","Default true."}}},
                   {"limit",{{"type","integer"},{"minimum",1},{"maximum",4096}}}},{"id"}),
        {{"type","object"}},true,[this](const Json& params,const cymcp::CallContext& context) {
            const auto scene=snapshot();
            const auto& obj=find_object(scene,params);
            const auto& mesh=*(params.value("evaluated",true)?modified_mesh(obj):obj.mesh);
            const auto channel=params.value("channel","uv");
            const auto* layer=channel=="uv"?nullptr:channel=="uv1"?&mesh.uv1:channel=="uv2"?&mesh.uv2:&mesh.uv3;
            if (mesh.indices.empty() || (layer?layer->empty():!mesh.uv_present && std::ranges::all_of(mesh.vertices,[](const auto& v){return v.uv==glm::vec2(0);})))
                throw Error("MissingUV","This object has no "+channel+" coordinates");
            // Measure at the placed size. Object scale also stretches a texture.
            Mesh scaled;
            const auto* measured=&mesh;
            if (obj.scale!=vec3(1)) {
                scaled=mesh;
                for (auto& v:scaled.vertices) v.position*=obj.scale;
                measured=&scaled;
            }
            std::vector<UvTransform> transforms(obj.material_count());
            auto applied=Json::array();
            if (channel=="uv" && params.value("texture_transform",true)) for (std::size_t i=0;i<transforms.size();++i) {
                const auto& meta=obj.material_at(i).gltf;
                if (!meta || !meta->contains("bindings")) continue;
                const auto& bindings=meta->at("bindings");
                for (const auto* key:{"base_color","normal","orm"}) {
                    if (!bindings.contains(key)) continue;
                    const auto& binding=bindings.at(key);
                    if (binding.contains("extensions") && binding.at("extensions").contains("KHR_texture_transform")) {
                        const auto& t=binding.at("extensions").at("KHR_texture_transform");
                        const auto scale=t.value("scale",std::vector<double>{1,1});
                        if (scale.size()==2 && scale[0]!=0 && scale[1]!=0) transforms[i]={{scale[0],scale[1]},t.value("rotation",0.)};
                        applied.push_back({{"slot",i},{"map",key},{"scale",scale},{"rotation",transforms[i].rotation}});
                    }
                    break;
                }
            }
            auto materials=uv_stretch(*measured,transforms,layer,params.value("threshold",4.),params.value("limit",std::size_t{8}),context.cancellation);
            double area=0, stretched=0;
            for (auto& item:materials) {
                const auto slot=item.at("slot").get<std::size_t>();
                if (!obj.material_at(slot).name.empty()) item["material"]=obj.material_at(slot).name;
                area+=item.at("area_m2").get<double>();
                stretched+=item.at("area_m2").get<double>()*item.at("stretched_share").get<double>();
                for (auto& sample:item.at("samples")) {
                    const auto p=vector(sample.at("position"))/obj.scale;
                    sample["position"]=array(p);
                    sample["world"]=array(obj.position+local_to_object(obj,p));
                }
            }
            return Json{{"id",obj.id},{"channel",channel},{"threshold",params.value("threshold",4.)},{"stretched_share",area>0?stretched/area:0},
                        {"materials",std::move(materials)},{"texture_transforms",std::move(applied)},{"document_stamp",scene.document_stamp}};
        },{}});
    tools_.add({"material.clean_borders",
        "Find saw-toothed borders between two materials, where the split follows the diagonals of a triangle grid, and list them. "
        "Set apply=true to give each cell one material. Straight borders and quads stay as they are.",
        arguments({{"id",id_schema},{"apply",{{"type","boolean"}}},{"angle",{{"type","number"},{"minimum",.01},{"maximum",60},
                       {"description","Largest fold between both halves of a cell, in degrees. Default 15."}}},
                   {"limit",{{"type","integer"},{"minimum",1},{"maximum",4096}}}},{"id"}),
        {{"type","object"}},false,[this](const Json& params,const cymcp::CallContext& context) {
            const auto run=[&](Mesh& mesh) {
                return clean_material_borders(mesh,params.value("angle",15.),params.value("limit",std::size_t{16}),context.cancellation);
            };
            const auto finish=[&](const Object& obj,Json report,bool applied) {
                locate_samples(obj,report.at("samples"));
                report["id"]=obj.id;
                report["applied"]=applied;
                return report;
            };
            const auto scene=snapshot();
            const auto& before=find_object(scene,params);
            auto preview=*before.mesh;
            const auto report=run(preview);
            if (!params.value("apply",false) || report.at("saw_edges")==0) return finish(before,report,false);
            return transact(params,context,[&](Scene& next,const Json& args) {
                auto& obj=find_object(next,args);
                if (obj.design || obj.decal || obj.instance_of || !obj.sculpt_levels.empty())
                    throw Error("MaterialBorders","Use a baked, independent mesh without sculpt levels");
                auto mesh=std::make_shared<Mesh>(*obj.mesh);
                auto result=run(*mesh);
                obj.mesh=std::move(mesh);
                return finish(obj,std::move(result),true);
            });
        },{}});
