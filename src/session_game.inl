// SPDX-License-Identifier: GPL-3.0-or-later
    add("unreal.prepare","Build a new static game package in local space. One GLB per validated LOD, collision boxes, UV1 and import settings.",
        false,{{"id",id_schema},{"workspace",path_schema},{"name",profile_name},{"profile",contract},
            {"lightmap",integer(128,4096)},{"nanite",flag},{"height_cm",numeric(.01f,10000000)},{"clearance",brush.at("clearance")},
            {"pivot",{{"type","string"},{"enum",{"base","centre","origin"}}}},{"sharp_angle",numeric(0,180)},
            {"minimum_iou",numeric(0,1)},{"collision_parts",integer(1,16)},
            {"ratios",{{"type","array"},{"minItems",0},{"maxItems",5},{"items",numeric(.01f,.999f)}}}},
        {"id","workspace","name"},[this,static_target,clearance](const Json& p,const cymcp::CallContext& c){
            const auto scene=snapshot();
            const auto& src=find_object(scene,p);
            static_target(src);
            const auto name=p.at("name").get<std::string>();
            if (!name.starts_with("SM_") || name.size()<4 || name.size()>55 ||
                name.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_")!=std::string::npos)
                throw Error("Game","Use an SM_ name with letters, digits and underscores");
            const auto levels=p.value("ratios",std::vector<double>{.65,.35});
            if (std::adjacent_find(levels.begin(),levels.end(),std::less_equal<>())!=levels.end())
                throw Error("Game","LOD ratios must decrease");
            if (src.material_count()!=1 || !src.mesh->uv_present || !src.material.unpainted_textures ||
                !src.mesh->colors.empty() || !src.mesh->uv1.empty() || glm::any(glm::lessThanEqual(src.scale,vec3(0))))
                throw Error("Game","Use a textured static UV0 mesh with positive scale, without UV1 or vertex colours");
            auto high=std::make_shared<Mesh>(*src.mesh);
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
            const auto folder=std::filesystem::absolute(path_of(p.at("workspace")))/(name+"-"+cymcp::random_token(16));
            std::filesystem::create_directories(folder);
            Json info{{"asset",name},{"pivot_offset_m",array(pivot)},{"scale_factor",scale},{"dimensions_cm",array(dims*100.f)},
                      {"nanite_requested",p.value("nanite",true)},{"lightmap_coordinate_index",1},
                      {"lightmap_resolution",p.value("lightmap",512)},{"levels",Json::array()},{"valid",true},
                      {"collision",Json::array()},{"requires_engine_import",true},{"source_stamp",scene.document_stamp}};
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
                if (w.at("self_intersections")!=0 || w.at("zero_uv_triangles")!=0 || w.at("winding_conflicts")!=0 ||
                    w.at("non_manifold_edges")!=0 || w.at("degenerate_triangles")!=0 || w.at("uv_overlap_pairs")!=0 ||
                    (i && row["comparison"]["min_iou"].get<double>()<p.value("minimum_iou",.94))) {
                    row["reason"]="geometry_or_silhouette";info["valid"]=false;info["levels"].push_back(row);break;
                }
                isolated.scene_.objects[0].mesh=current;
                auto result=isolated.tools().invoke("asset.export",{{"workspace",cymcp::path_utf8(folder)},{"id",1},
                    {"lightmap",info.at("lightmap_resolution")},{"game_name",title},{"profile",p.value("profile","full")}},c);
                if (!result.value("lightmap_uv",false)) throw Error("Game","Missing secondary UVs");
                std::filesystem::copy_file(path_of(result.at("output")),folder/(title+".glb"));
                row["file"]=title+".glb";
                row["pbr"]=result.at("validation");
                info["levels"].push_back(std::move(row));
            }
            info["output"]=cymcp::path_utf8(folder/"game.json");
            write_json(folder/"game.json",info,max_scene_bytes);
            return info;
        });
