// SPDX-License-Identifier: GPL-3.0-or-later
// Local metres. Included in register_tools for the common validation and undo path.
{
    const Json flag{{"type","boolean"}};
    const auto integer=[](int lo,int hi){return Json{{"type","integer"},{"minimum",lo},{"maximum",hi}};};
    const Json region_box{{"id",id_schema},{"min",vec_schema()},{"max",vec_schema()}};
    const auto clearance=[](const Mesh& m,const Json& p,const cymcp::CallContext& ctx){
            glm::dvec3 lo=vector(p.at("min")), hi=vector(p.at("max"));
            if (glm::any(glm::lessThanEqual(hi,lo))) throw Error("Bounds","Invalid clearance bounds");
            const auto centre=(lo+hi)*.5, extent=(hi-lo)*.5;
            Json hits=Json::array();
            std::size_t count=0;
            for (std::size_t i=0;i<m.indices.size();i+=3) {
                if ((i&4095)==0) ctx.cancellation.check();
                const auto point=[&](int n){return glm::dvec3(m.vertices[m.indices[i+n]].position)-centre;};
                const auto a=point(0),b=point(1),c=point(2);
                // SAT: box normals, triangle normal and the nine edge cross products.
                auto separate=[&](glm::dvec3 axis) {
                    const double r=glm::dot(extent,glm::abs(axis));
                    const double x=glm::dot(a,axis),y=glm::dot(b,axis),z=glm::dot(c,axis);
                    return std::min({x,y,z})>r || std::max({x,y,z}) < -r;
                };
                bool outside=separate(glm::cross(b-a,c-a));
                for (int d=0;d<3 && !outside;++d) {
                    glm::dvec3 axis(0); axis[d]=1;
                    outside=separate(axis) || separate(glm::cross(axis,b-a)) ||
                            separate(glm::cross(axis,c-b)) || separate(glm::cross(axis,a-c));
                }
                if (!outside && ++count<=512) hits.push_back(i/3);
            }
            return Json{{"surface_clear",count==0},{"intersections",count},{"triangles",hits}};
    };
    add("mesh.clearance.validate","Check evaluated surface triangles against a local clearance box. Includes touching.",
        true,region_box,{"id","min","max"},[this,clearance](const Json& p,const cymcp::CallContext& ctx){
            auto scene=snapshot();
            auto report=clearance(*local_mesh(find_object(scene,p)),p,ctx);
            report["document_stamp"]=scene.document_stamp;
            return report;
        });
    Json measurement{{"id",id_schema},{"center",vec_schema()},{"direction",vec_schema()},{"across",vec_schema()},
                     {"columns",integer(1,129)},{"rows",integer(1,129)},{"spacing_cm",numeric(.001f,100000)},
                     {"minimum_cm",numeric(0,100000)}};
    add("mesh.thickness","Sum solid intervals along parallel lines in local metres. Grid values in cm, null on miss, -1 if unpaired.",
        true,measurement,{"id","center","direction"},[this](const Json& p,const cymcp::CallContext& c){
            const auto scene=snapshot();
            auto result=thickness_grid(*local_mesh(find_object(scene,p)),p,c.cancellation);
            result["document_stamp"]=scene.document_stamp;
            return result;
        });
    add("uv.raster_check","Rasterize UV0 triangle interiors and locate conflicting texels and face pairs.",
        true,{{"id",id_schema},{"resolution",integer(64,4096)}},{"id"},[this](const Json& p,const cymcp::CallContext& c){
            const auto scene=snapshot();
            return raster_quality(*local_mesh(find_object(scene,p)),p.value("resolution",2048),c.cancellation);
        });
    for (const std::string mode:{"protect","deform","relax","rebuild","consolidate"}) {
        auto props=region_box;
        props["falloff"]=numeric(0,10000);
        props["apply"]=flag;
        props["expected_document_stamp"]={{"type","integer"},{"minimum",0}};
        std::vector<std::string> required{"id","min","max"};
        if (mode=="protect") props["value"]=numeric(0,1);
        if (mode=="deform") {props["offset"]=vec_schema();required.push_back("offset");}
        if (mode=="relax" || mode=="rebuild") props["strength"]=numeric(0,1);
        if (mode=="rebuild") props["iterations"]=integer(1,64);
        if (mode=="consolidate") {
            props["direction"]=vec_schema();
            props["target_cm"]=numeric(.001f,100000);
            props["max_move_cm"]=numeric(.001f,100000);
            required.insert(required.end(),{"direction","target_cm","max_move_cm"});
        }
        if (mode!="protect") props["reduce_on_collision"]=flag;
        if (mode!="protect") props["clearance"]=arguments({{"min",vec_schema()},{"max",vec_schema()}},{"min","max"});
        add(("mesh.region."+mode).c_str(),"Preview a local edit across UV seams. Rebuild uses iterative fairing with a fixed exterior. Set apply=true to commit.",
            false,props,required,[this,mode,clearance](const Json& p,const cymcp::CallContext& ctx){
                auto next=snapshot();
                auto& obj=find_object(next,p);
                if (obj.design || obj.decal || obj.instance_of || obj.lod_of || obj.rig || obj.modifiers || !obj.sculpt_levels.empty())
                    throw Error("Region","Use an independent, baked mesh without sculpt levels");
                if (p.value("expected_document_stamp",next.document_stamp)!=next.document_stamp)
                    throw Error("SceneChanged","Repeat the preview");
                const auto lo=vector(p.at("min")), hi=vector(p.at("max"));
                if (glm::any(glm::lessThan(hi,lo))) throw Error("Bounds","Invalid region");
                auto m=std::make_shared<Mesh>(*obj.mesh);
                const float fade=p.value("falloff",0.f);
                const auto delta=vector(p.value("offset",array(vec3(0))));
                const bool protect=mode=="protect",relax=mode=="relax" || mode=="rebuild";
                const bool thicken=mode=="consolidate";
                vec3 axis{};
                std::unique_ptr<MeshSurface> surface;
                std::size_t missing=0;
                if (thicken) {
                    axis=vector(p.at("direction"));
                    if (glm::length(axis)<1.e-8f) throw Error("Direction","Select a direction towards the opposing wall");
                    axis=glm::normalize(axis);
                    surface=std::make_unique<MeshSurface>(obj.mesh);
                }
                std::size_t changed=0, locked=0;
                float peak=0;
                // Homologous seam vertices must move together. Never merge UVs or material slots.
                using Key=std::array<float,3>;
                auto key=[](vec3 v){return Key{v.x,v.y,v.z};};
                struct Group { glm::dvec3 sum{}; unsigned count{}; float mask{}; };
                std::map<Key,Group> groups;
                const auto iterations=mode=="rebuild"?p.value("iterations",8):1;
                for (int step=0;step<iterations;++step) {
                    groups.clear();
                    if (!protect) {
                        for (const auto& v:m->vertices)
                            if (relax || thicken || v.mask>0) {
                                auto& g=groups[key(v.position)];
                                g.mask=std::max(g.mask,v.mask);
                                if (thicken) g.sum+=glm::dvec3(v.normal);
                            }
                        if (relax) for (std::size_t i=0;i<m->indices.size();++i) {
                            if ((i&4095)==0) ctx.cancellation.check();
                            auto& g=groups.at(key(m->vertices[m->indices[i]].position));
                            for (int j=1;j<=2;++j) {
                                g.sum+=glm::dvec3(m->vertices[m->indices[i-i%3+(i+j)%3]].position);
                                ++g.count;
                            }
                        }
                    }
                    for (std::size_t index=0;index<m->vertices.size();++index) {
                        if ((index&4095)==0) ctx.cancellation.check();
                        auto& v=m->vertices[index];
                        const auto origin=obj.mesh->vertices[index].position;
                        const float distance=glm::length(origin-glm::clamp(origin,lo,hi));
                        if (distance>fade) continue;
                        const float weight=fade>0 ? 1-glm::smoothstep(0.f,fade,distance) : 1;
                        if (protect) {
                            const auto mask=glm::mix(v.mask,p.value("value",1.f),weight);
                            changed+=mask!=v.mask;
                            v.mask=mask;
                        } else {
                            const auto it=groups.find(key(v.position));
                            const auto mask=it==groups.end()?0.f:it->second.mask;
                            if (mask==1) {if (!step) ++locked; continue;}
                            auto shift=delta;
                            if (thicken) {
                                const auto n=vec3(it->second.sum);
                                if (glm::dot(n,axis)>=-.05f*glm::length(n)) continue;
                                const float eps=std::max(1.e-6f,glm::length(origin)*2.e-7f);
                                auto hit=surface->ray(origin+eps*axis,axis);
                                if (!hit || glm::dot(hit->vertex.normal,axis)<=0) {++missing;continue;}
                                const float gap=hit->distance+eps;
                                shift=-axis*std::clamp(p.at("target_cm").get<float>()*.01f-gap,0.f,
                                                       p.at("max_move_cm").get<float>()*.01f);
                            }
                            if (relax) {
                                const auto& g=it->second;
                                if (!g.count) continue;
                                shift=(vec3(g.sum/double(g.count))-v.position)*p.value("strength",.25f);
                            }
                            shift*=weight*(1-mask);
                            v.position+=shift;
                            if (step==iterations-1) {
                                peak=std::max(peak,glm::length(v.position-origin));
                                changed+=v.position!=origin;
                            }
                        }
                    }
                }
                const bool apply=p.value("apply",false) && changed;
                Json result{{"id",obj.id},{"changed",changed},{"protected",locked},{"max_distance_m",peak},
                            {"document_stamp",next.document_stamp},{"applied",apply}};
                if (thicken) result["unpaired_vertices"]=missing;
                if (!protect && changed) {
                    auto safety=check_deformation(*obj.mesh,*m,p.value("reduce_on_collision",false),ctx.cancellation);
                    result["valid"]=safety.at("valid");
                    result["review"]=safety;
                    result["indices_preserved"]=true;
                    result["uv_preserved"]=true;
                    if (!safety.at("valid").get<bool>()) {result["applied"]=false;return result;}
                    result["max_distance_m"]=peak*safety.at("accepted_fraction").get<double>();
                }
                if (p.contains("clearance")) {
                    auto check=clearance(*m,p.at("clearance"),ctx);
                    result["surface_clear"]=check.at("surface_clear");
                    result["clearance"]=check;
                    if (!check.at("surface_clear").get<bool>()) {
                        result["applied"]=false;
                        return result;
                    }
                }
                if (apply) {
                    if (!protect) {m->custom_normals=false;calculate_normals(*m);}
                    apply_sculpt_edit(obj,std::move(m),!protect);
                    ctx.cancellation.check();
                    std::lock_guard lock(mutex_);
                    if (next.revision!=scene_.revision) throw Error("SceneChanged","Repeat the preview");
                    commit(std::move(next));
                }
                return result;
            });
    }
    add("uv.repair_local","Preview isolated UV0 repairs with padding. Apply can resample attached maps into a new workspace.",
        false,{{"id",id_schema},{"resolution",integer(64,8192)},{"margin_px",integer(1,64)},{"patch_px",integer(2,128)},
        {"workspace",path_schema},{"apply",flag},{"resolve_overlaps",flag},{"expected_document_stamp",{{"type","integer"},{"minimum",0}}}},
        {"id"},[this](const Json& p,const cymcp::CallContext& c) {
            auto next=snapshot();
            auto& obj=find_object(next,p);
            if (obj.design || obj.decal || obj.instance_of || obj.lod_of || obj.rig || obj.modifiers || !obj.sculpt_levels.empty())
                throw Error("UV","Select a static baked mesh");
            if (p.value("expected_document_stamp",next.document_stamp)!=next.document_stamp)
                throw Error("SceneChanged","Repeat the UV preview");
            auto target=std::make_shared<Mesh>(*obj.mesh);
            auto result=patch_uv(*target,p,c.cancellation);
            if (p.value("resolve_overlaps",false)) {
                const auto check=analyze_topology(*target,{{"limit",4},{"uv_overlaps",true}},c.cancellation);
                result["remaining_overlaps"]=check.at("welded").at("uv_overlap_pairs");
                result["valid"]=result["remaining_overlaps"]==0 && check.at("welded").at("zero_uv_triangles")==0;
            }
            result["id"]=obj.id;
            result["document_stamp"]=next.document_stamp;
            result["applied"]=false;
            if (!p.value("apply",false) || result.at("repaired")==0 || !result.value("valid",true)) return result;
            auto& mat=obj.material;
            if (obj.material_count()!=1 || mat.coating || mat.paint || mat.link || mat.shaderixel)
                throw Error("UV","Use one independent, flattened material");
            if (mat.texture_files && !mat.texture_files->empty()) {
                if (!p.contains("workspace")) throw Error("UV","Choose a workspace for copied maps");
                if (mat.gltf && mat.gltf->contains("bindings")) {
                    for (const auto& binding:mat.gltf->at("bindings"))
                        if (binding.value("texCoord",0)!=0 || binding.contains("extensions"))
                            throw Error("UV","Transformed or secondary UV bindings require a separate bake");
                }
                auto maps=reproject_uv_patches(*mat.texture_files,result,path_of(p.at("workspace")),c.cancellation);
                mat.textures=mat.unpainted_textures=load_textures(maps);
                mat.texture_files=std::make_shared<Json>(maps);
                result["maps"]=maps;
                result["requires_reprojection"]=false;
                result["requires_normal_bake"]=maps.contains("normal");
                result["review_detail"]=true;
            }
            apply_sculpt_edit(obj,std::move(target),false);
            c.cancellation.check();
            std::lock_guard lock(mutex_);
            if (scene_.revision!=next.revision) throw Error("SceneChanged","Repeat the UV preview");
            commit(std::move(next));
            result["applied"]=true;
            return result;
        });
    const Json pair_schema{{"type","array"},{"minItems",2},{"maxItems",2},{"items",numeric(-10000,10000)}};
    change("uv.repair","Adjust one UV copy by a texel offset. Reject stale coordinates, collapsed and flipped triangles.",
        {{"id",id_schema},{"vertex",integer(0,2147483647)},{"resolution",integer(1,32768)},
         {"expected_uv",pair_schema},{"offset_px",pair_schema}},
        {"id","vertex","resolution","expected_uv","offset_px"},[](Scene& scene,const Json& p) {
            auto& obj=find_object(scene,p);
            const auto n=p.at("vertex").get<std::size_t>();
            if (!obj.mesh->uv_present || n>=obj.mesh->vertices.size() || obj.design || obj.instance_of || obj.lod_of ||
                obj.decal || !obj.sculpt_levels.empty()) throw Error("UV","Select a UV vertex on a baked mesh");
            const auto orig=obj.mesh->vertices[n].uv;
            auto pair=[](const Json& a){return glm::vec2(a.at(0).get<float>(),a.at(1).get<float>());};
            if (glm::length(orig-pair(p.at("expected_uv")))>1.e-6f) throw Error("UV","UV changed since inspection");
            auto m=std::make_shared<Mesh>(*obj.mesh);
            const auto uv=orig+pair(p.at("offset_px"))/p.at("resolution").get<float>();
            m->vertices[n].uv=uv;
            std::size_t affected=0;
            for (std::size_t i=0;i<m->indices.size();i+=3) {
                const auto* v=m->indices.data()+i;
                if (v[0]!=n && v[1]!=n && v[2]!=n) continue;
                auto area=[&](const Mesh& mesh) {
                    auto a=mesh.vertices[v[1]].uv-mesh.vertices[v[0]].uv,b=mesh.vertices[v[2]].uv-mesh.vertices[v[0]].uv;
                    return double(a.x)*b.y-double(a.y)*b.x;
                };
                if (std::abs(area(*m))<1e-14 || area(*m)*area(*obj.mesh)<0)
                    throw Error("UV","Move would collapse or invert a triangle");
                ++affected;
            }
            apply_sculpt_edit(obj,std::move(m),false);
            return Json{{"uv",{uv.x,uv.y}},{"triangles",affected},{"requires_rebake",true}};
        });

    add("mesh.surface.save","Save the selected evaluated local geometry in a new MSF1 file for retopology.",
        false,{{"path",path_schema},{"id",id_schema},{"keep_uv",flag}},{"path","id"},[this](const Json& p,const cymcp::CallContext& c){
            const auto scene=snapshot();
            const auto& m=*local_mesh(find_object(scene,p));
            const auto path=std::filesystem::absolute(path_of(p.at("path")));
            if (path.extension()!=".msf" || std::filesystem::exists(path) || !fits_generation(m.vertices.size(),m.indices.size()))
                throw Error("Surface","Use a new .msf file and a surface under the geometry budget");
            std::filesystem::create_directories(path.parent_path());
            auto tmp=path;tmp+="."+cymcp::random_token(16)+".tmp";
            try {
                std::ofstream out(tmp,std::ios::binary);
                const bool keep=p.value("keep_uv",false) && m.uv_present;
                // Version 1 is the bare surface. Add 1 for UV0 and 2 for authored normals.
                const bool shading=p.value("keep_uv",false) && m.custom_normals;
                std::uint32_t h[]={0x3146534d,1u+keep+2u*shading,std::uint32_t(m.vertices.size()),std::uint32_t(m.indices.size()/3)};
                out.write(reinterpret_cast<const char*>(h),16);
                for (auto& v:m.vertices) out.write(reinterpret_cast<const char*>(&v.position),12);
                out.write(reinterpret_cast<const char*>(m.indices.data()),m.indices.size()*4);
                if (keep) for (const auto& v:m.vertices) out.write(reinterpret_cast<const char*>(&v.uv),8);
                if (shading) for (const auto& v:m.vertices) out.write(reinterpret_cast<const char*>(&v.normal),12);
                out.close();
                if (!out) throw Error("Surface","Could not write surface");
                c.cancellation.check();
                std::filesystem::create_hard_link(tmp,path);
                std::filesystem::remove(tmp);
            } catch (...) {
                std::error_code ec;
                std::filesystem::remove(tmp,ec);
                throw;
            }
            return Json{{"output",cymcp::path_utf8(path)},{"triangles",m.indices.size()/3}};
        });
    const auto read_surface=[](const Json& path) {
            std::ifstream in(path_of(path),std::ios::binary|std::ios::ate);
            auto bytes=in.tellg(); in.seekg(0);
            std::uint32_t h[4]{};
            in.read(reinterpret_cast<char*>(h),16);
            const auto count=std::size_t(h[2]), indices=std::size_t(h[3])*3;
            const bool uv=h[1]==2 || h[1]==4, shading=h[1]==3 || h[1]==4;
            if (!in || h[0]!=0x3146534d || h[1]<1 || h[1]>4 || !count || !indices ||
                !fits_generation(count,indices) || bytes!=std::streamoff(16+count*(12+8*uv+12*shading)+indices*4))
                throw Error("Surface","Invalid MSF1 surface header or size");
            Mesh m; m.vertices.resize(count);m.indices.resize(indices);
            for (auto& v:m.vertices) {
                in.read(reinterpret_cast<char*>(&v.position),12);
                for (int i=0;i<3;++i) if (!std::isfinite(v.position[i]) || std::abs(v.position[i])>100000)
                    throw Error("Surface","Invalid vertex");
            }
            in.read(reinterpret_cast<char*>(m.indices.data()),indices*4);
            if (uv) {
                m.uv_present=true;
                for (auto& v:m.vertices) {
                    in.read(reinterpret_cast<char*>(&v.uv),8);
                    if (!std::isfinite(v.uv.x) || !std::isfinite(v.uv.y)) throw Error("Surface","Invalid UVs");
                }
            }
            if (!in || std::ranges::any_of(m.indices,[count](auto i){return i>=count;}))
                throw Error("Surface","Invalid surface indices");
            calculate_normals(m);
            if (shading) {
                for (auto& v:m.vertices) {
                    vec3 normal;
                    in.read(reinterpret_cast<char*>(&normal),12);
                    const float squared=glm::dot(normal,normal);
                    if (!in || !std::isfinite(squared)) throw Error("Surface","Invalid normals");
                    if (squared>1e-16f) v.normal=normal/std::sqrt(squared);
                }
                m.custom_normals=true;
            }
            return m;
    };
    change("mesh.surface.load","Load a decoded MSF1 surface in metres without Blender or JSON vertex arrays.",
        {{"path",path_schema},{"name",profile_name}},{"path"},[add_profile,read_surface](Scene& scene,const Json& p) {
            return add_profile(scene,p,"Decoded surface",read_surface(p.at("path")));
        });
#include "session_ai_jobs.inl"
}
