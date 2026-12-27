// SPDX-License-Identifier: GPL-3.0-or-later
    const Json defects{"self_intersections","zero_uv_triangles","winding_conflicts","non_manifold_edges","degenerate_triangles","uv_overlap_pairs"};
    add("unreal.prepare","Build a new static game package in local space. One GLB per validated LOD, collision boxes, lightmap UV1 and import settings. "
        "Every material slot, vertex colors and an existing UV1 are kept. Needs neither Blender nor an AI component.",
        false,{{"id",id_schema},{"workspace",path_schema},{"name",profile_name},{"profile",contract},
            {"lightmap",integer(128,4096)},{"nanite",flag},{"height_cm",numeric(.01f,10000000)},{"clearance",brush.at("clearance")},
            {"pivot",{{"type","string"},{"enum",{"base","centre","origin"}}}},{"sharp_angle",numeric(0,180)},
            {"minimum_iou",numeric(0,1)},{"collision_parts",integer(1,16)},
            {"accept",{{"type","array"},{"items",{{"enum",defects}}},{"uniqueItems",true},{"description",
                "Defects that do not reject a level. Accept uv_overlap_pairs for tiling or mirrored UVs, self_intersections for parts that are meant to cross. "
                "Default none."}}},
            {"ratios",{{"type","array"},{"minItems",0},{"maxItems",5},{"items",numeric(.01f,.999f)},{"description",
                "Triangles kept by each further level, as shares of the first one, in decreasing order. An empty list writes the first level only. Default [0.65, 0.35]."}}}},
        {"id","workspace","name"},[this,static_target,clearance,defects](const Json& p,const cymcp::CallContext& c){
            const auto scene=snapshot();
            const auto& src=find_object(scene,p);
            if (src.rig) throw Error("Game","\""+src.name+"\" is skinned. A static package keeps no armature. Export it with scene.export_file, or prepare a copy without it");
            static_target(src);
            const auto name=p.at("name").get<std::string>();
            if (!name.starts_with("SM_") || name.size()<4 || name.size()>55 ||
                name.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_")!=std::string::npos)
                throw Error("Game","Use an SM_ name with letters, digits and underscores");
            const auto levels=p.value("ratios",std::vector<double>{.65,.35});
            if (std::adjacent_find(levels.begin(),levels.end(),std::less_equal<>())!=levels.end())
                throw Error("Game","LOD ratios must decrease");
            if (glm::any(glm::lessThanEqual(src.scale,vec3(0))))
                throw Error("Game","\""+src.name+"\" has a zero or negative scale ("+std::to_string(src.scale.x)+", "+std::to_string(src.scale.y)+", "+
                    std::to_string(src.scale.z)+"). Use a mirror modifier and bake it, or a positive scale");
            if (!has_uv(*src.mesh)) throw Error("Game","\""+src.name+"\" has no UV0. Create it with mesh.unwrap, then prepare the package again");
            auto high=std::make_shared<Mesh>(*src.mesh);
            high->uv_present=true;
            vec3 lower(1.e20f),upper(-1.e20f);
            for (auto& v:high->vertices) {
                v.position*=src.scale;
                lower=glm::min(lower,v.position);upper=glm::max(upper,v.position);
            }
            const auto pivotMode=p.value("pivot","base");
            vec3 pivot=pivotMode=="origin"?vec3(0):(lower+upper)*.5f;
            if (pivotMode=="base") pivot.z=lower.z;
            if (p.contains("height_cm") && upper.z-lower.z<.000001f) throw Error("Game","No vertical extent");
            const auto scale=p.contains("height_cm")?.01f*p.at("height_cm").get<float>()/(upper.z-lower.z):1.f;
            const auto dims=(upper-lower)*scale;
            if (glm::any(glm::greaterThan(dims,vec3(100000)))) throw Error("Game","Rescaled mesh exceeds the workspace");
            for (auto& v:high->vertices) {
                v.position=(v.position-pivot)*scale;
                v.normal=glm::normalize(v.normal/src.scale);
            }
            if (!high->custom_normals) update_normals(*high,*src.mesh);
            // The given profile applies to every slot. Without one, audit the channels that all slots have.
            static constexpr std::pair<const char*,const char*> channels[]={{"base_color","baseColorTexture"},{"orm","metallicRoughnessTexture"},
                {"normal","normalTexture"},{"occlusion","occlusionTexture"},{"emissive","emissiveTexture"}};
            std::vector<bool> used_slots(src.material_count());
            for (std::size_t f=0;f<src.mesh->face_count();++f) if (src.mesh->slot(f)<used_slots.size()) used_slots[src.mesh->slot(f)]=true;
            Json shared=Json::array(),surfaces=Json::array(),notes=Json::array();
            for (const auto& [key,field]:channels) shared.push_back(field);
            for (std::size_t i=0;i<src.material_count();++i) {
                const auto& mat=src.material_at(i);
                Json present=Json::array(),kept=Json::array();
                // Paint and coatings are baked to a full set when the file is written.
                const bool full=mat.textures && (mat.coating || (mat.paint && !mat.paint->empty_pixels()));
                const auto files=mat.textures?mat.textures->files:Json::object();
                for (const auto& [key,field]:channels)
                    if ((full && std::string_view(key)!="emissive") || files.contains(key) ||
                        (std::string_view(key)=="occlusion" && files.contains("orm") && !files.value("mr_only",false))) present.push_back(field);
                for (const auto& field:shared) if (!used_slots[i] || std::ranges::find(present,field)!=present.end()) kept.push_back(field);
                shared=kept;
                surfaces.push_back({{"slot",i},{"name",mat.name},{"textures",present},{"used",bool(used_slots[i])}});
                if (mat.parallax.depth>0) notes.push_back("Slot "+std::to_string(i)+": glTF carries no height map. Rebuild the parallax in the Unreal material");
            }
            const bool complete=std::ranges::all_of(std::span(channels).first(4),[&](const auto& c){return std::ranges::find(shared,c.second)!=shared.end();});
            const auto accepted=p.value("accept",std::vector<std::string>{});
            const auto folder=std::filesystem::absolute(path_of(p.at("workspace")))/(name+"-"+cymcp::random_token(16));
            std::filesystem::create_directories(folder);
            Json info{{"asset",name},{"pivot_offset_m",array(pivot)},{"scale_factor",scale},{"dimensions_cm",array(dims*100.f)},
                      {"nanite_requested",p.value("nanite",true)},{"lightmap_coordinate_index",1},
                      {"lightmap_resolution",p.value("lightmap",512)},{"levels",Json::array()},{"valid",true},
                      {"collision",Json::array()},{"requires_engine_import",true},{"source_stamp",scene.document_stamp},
                      {"materials",surfaces},{"vertex_colors",!src.mesh->colors.empty()},{"lightmap_source",src.mesh->uv1.empty()?"generated":"authored"}};
            if (!src.mesh->uv1.empty()) {
                Mesh second=*src.mesh;
                std::size_t outside=0;
                for (std::size_t i=0;i<second.vertices.size();++i) {
                    second.vertices[i].uv=second.uv1[i];
                    outside+=glm::any(glm::lessThan(second.uv1[i],glm::vec2(-1e-5f))) || glm::any(glm::greaterThan(second.uv1[i],glm::vec2(1.00001f)));
                }
                const auto pairs=analyze_topology(second,{{"uv_overlaps",true},{"limit",1}},c.cancellation).at("welded").at("uv_overlap_pairs");
                if (outside || pairs!=0) notes.push_back("The existing UV1 has "+pairs.dump()+" overlapping pairs and "+std::to_string(outside)+
                    " vertices outside the tile. Unsuitable for a lightmap, rebuild it with mesh.unwrap and channel=uv1");
            }
            vec3 keepLo{},keepHi{};
            if (p.contains("clearance")) {
                const auto transform=[&](const Json& v){return (vector(v)*src.scale-pivot)*scale;};
                keepLo=transform(p.at("clearance").at("min"));
                keepHi=transform(p.at("clearance").at("max"));
                if (glm::any(glm::lessThanEqual(keepHi,keepLo))) throw Error("Game","Invalid clearance bounds");
                info["clearance_m"]={{"min",array(keepLo)},{"max",array(keepHi)}};
            }
            // Partition surface triangles along the longest axis. Each cell has a convex box.
            const int count=p.value("collision_parts",1);
            const int axis=dims.x>=dims.y && dims.x>=dims.z?0:dims.y>=dims.z?1:2;
            if (dims[axis]<=0) throw Error("Game","Degenerate geometry");
            std::vector<vec3> lo(count,vec3(1.e20f)),hi(count,vec3(-1.e20f));
            const auto position=[&](std::size_t i){return high->vertices[high->indices[i]].position;};
            for (std::size_t t=0;t<high->indices.size();t+=3) {
                const auto centre=(position(t)+position(t+1)+position(t+2))/3.f;
                const int slot=std::clamp(int(count*(centre[axis]-(lower[axis]-pivot[axis])*scale)/dims[axis]),0,count-1);
                for (int j=0;j<3;++j) {
                    lo[slot]=glm::min(lo[slot],position(t+j));hi[slot]=glm::max(hi[slot],position(t+j));
                }
            }
            std::ofstream collision(folder/"collision.obj",std::ios::binary);
            collision.precision(9);
            int start=1;
            const auto emit_box=[&](vec3 a,vec3 b) {
                const auto size=b-a,mid=(a+b)*.5f;
                if (glm::any(glm::lessThan(size,vec3(.0001f)))) return;
                const auto id="UCX_"+name+"_"+std::to_string(info.at("collision").size());
                info["collision"].push_back({{"name",id},{"centre_m",array(mid)},{"size_m",array(size)}});
                collision<<"o "<<id<<"\n";
                for (int i=0;i<8;++i) {
                    const auto v=(mid+size*vec3(i&1?.5f:-.5f,i&2?.5f:-.5f,i&4?.5f:-.5f))*100.f;
                    collision<<"v "<<v.x<<" "<<v.y<<" "<<v.z<<"\n";
                }
                constexpr int faces[][4]={{0,2,3,1},{4,5,7,6},{0,1,5,4},{2,6,7,3},{0,4,6,2},{1,3,7,5}};
                for (auto& face:faces) collision<<"f "<<face[0]+start<<" "<<face[1]+start<<" "<<face[2]+start<<" "<<face[3]+start<<"\n";
                start+=8;
            };
            for (int k=0;k<count;++k) if (lo[k].x<=hi[k].x) {
                const auto ext=glm::max(hi[k]-lo[k],vec3(.001f))*.5f,mid=(lo[k]+hi[k])*.5f;
                auto a=mid-ext,b=mid+ext;
                // Subtract the opening as up to six disjoint slabs, allowing 1 mm for rounding.
                const auto low=keepLo-vec3(.001f),highBound=keepHi+vec3(.001f);
                if (!p.contains("clearance") || glm::any(glm::lessThanEqual(b,low)) ||
                    glm::any(glm::greaterThanEqual(a,highBound))) {emit_box(a,b);continue;}
                for (int d=0;d<3;++d) {
                    if (a[d]<low[d]) {
                        auto end=b;end[d]=low[d];emit_box(a,end);a[d]=low[d];
                    }
                    if (b[d]>highBound[d]) {
                        auto begin=a;begin[d]=highBound[d];emit_box(begin,b);b[d]=highBound[d];
                    }
                }
            }
            if (info["collision"].empty()) throw Error("Game","No collision volume outside clearance");
            collision.close();
            if (!collision) throw Error("Game","Collision output failed");
            info["collision_file"]="collision.obj";
            info["collision_space"]="Z-up centimetres";
            // Use an isolated scene for exports, never replace a previously verified asset.
            Session isolated(resources_);
            auto part=geometry_copy(src,1);
            part.position=part.rotation=vec3(0);part.scale=vec3(1);
            part.mesh=high;
            part.group.clear();
            isolated.scene_.objects={part};
            auto current=high;
            for (std::size_t i=0;i<=levels.size();++i) {
                c.cancellation.check();
                const auto title=i?name+"_LOD"+std::to_string(i):name;
                Json row{{"name",title},{"level",i}};
                if (i) {
                    const auto ratio=levels[i-1]*high->indices.size()/current->indices.size();
                    if (ratio>=1) continue;
                    auto candidate=std::make_shared<Mesh>(simplify_level(*current,ratio,p.value("sharp_angle",50.),c.cancellation));
                    if (candidate->indices.size()>=current->indices.size()) {
                        row["reason"]="protected_features";info["valid"]=false;info["levels"].push_back(row);break;
                    }
                    current=candidate;
                    row["comparison"]=compare_views(high,current,128,folder/title,c.cancellation);
                }
                const auto audit=analyze_topology(*current,{{"intersections",true},{"uv_overlaps",true},{"limit",3}},c.cancellation);
                const auto& w=audit.at("welded");
                if (info.contains("clearance_m")) {
                    row["clearance"]=clearance(*current,info.at("clearance_m"),c);
                    if (!row["clearance"].at("surface_clear").get<bool>()) {
                        row["reason"]="blocked_clearance";info["valid"]=false;info["levels"].push_back(row);break;
                    }
                }
                row["welded"]=w;
                row["triangles"]=current->indices.size()/3;
                Json found=Json::object(),tolerated=Json::object();
                for (const auto& check:defects) {
                    const auto check_name=check.get<std::string>();
                    if (!w.contains(check_name) || w.at(check_name)==0) continue;
                    (std::ranges::find(accepted,check_name)!=accepted.end()?tolerated:found)[check_name]=w.at(check_name);
                }
                if (!tolerated.empty()) row["accepted_defects"]=tolerated;
                const bool changed=i && row["comparison"]["min_iou"].get<double>()<p.value("minimum_iou",.94);
                if (!found.empty() || changed) {
                    row["reason"]="geometry_or_silhouette";
                    row["defects"]=found;
                    std::string text;
                    for (const auto& [key,value]:found.items()) text+=(text.empty()?"":", ")+key+" "+value.dump();
                    if (changed) text+=(text.empty()?"":", ")+std::string("silhouette below minimum_iou");
                    row["message"]=title+" was not written: "+text+(found.empty()?"":". Repair the mesh, or list the intended ones in accept");
                    info["valid"]=false;info["levels"].push_back(row);break;
                }
                auto shipped=std::make_shared<Mesh>(*current);
                if (shipped->uv1.empty()) {
                    UnwrapOptions unwrap;
                    unwrap.second_channel=true;
                    unwrap.resolution=info.at("lightmap_resolution").get<int>();
                    const auto layout=unwrap_mesh(*shipped,unwrap,c.cancellation);
                    row["lightmap"]={{"charts",layout.at("charts")},{"coverage",layout.at("coverage")}};
                }
                auto& single=isolated.scene_.objects[0];
                single.mesh=shipped;
                single.name=title;
                NativeExport target;
                target.selected=single.id;
                target.tangents=true;
                const auto file=folder/(title+".glb");
                const auto written=export_native(isolated.scene_,file,target,c.cancellation);
                if (!i) for (const auto& warning:written.at("warnings")) notes.push_back(warning);
                Json check{{"path",cymcp::path_utf8(file)}};
                if (p.contains("profile")) check["profile"]=p.at("profile");
                else if (complete) check["profile"]="full";
                else if (!shared.empty()) check["channels"]=shared;
                if (check.size()>1) {
                    row["pbr"]=isolated.tools().invoke("export.validate",check,c);
                    if (!row["pbr"].at("valid").get<bool>()) {
                        std::string text;
                        for (std::size_t k=0;k<surfaces.size();++k) {
                            std::string missing;
                            for (const auto& error:row["pbr"].at("errors"))
                                if (error.contains("channel") && error.value("primitive",-1)==int(std::ranges::count(used_slots.begin(),used_slots.begin()+k,true)) && used_slots[k]) {
                                    const auto channel=error.at("channel").get<std::string>(),why=error.at("reason").get<std::string>();
                                    missing+=(missing.empty()?"":", ")+channel+(why=="'"+channel+"'"?" missing":" ("+why+")");
                                }
                            if (!missing.empty()) text+="\n- slot "+std::to_string(k)+" \""+surfaces[k].at("name").get<std::string>()+"\": "+missing;
                        }
                        std::filesystem::remove(file);
                        throw Error("Game","The materials do not meet the "+p.value("profile","full")+" profile. Leave profile out to accept the channels that exist"+text);
                    }
                } else row["pbr"]={{"valid",true},{"profile","none"},{"textures",Json::array()}};
                row["file"]=title+".glb";
                info["levels"].push_back(std::move(row));
            }
            info["warnings"]=notes;
            info["output"]=cymcp::path_utf8(folder/"game.json");
            write_json(folder/"game.json",info,max_scene_bytes);
            return info;
        });
