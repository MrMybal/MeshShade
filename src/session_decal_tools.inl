// SPDX-License-Identifier: GPL-3.0-or-later
    Json decal_maps=arguments({{"base_color",path_schema},{"orm",path_schema},{"emissive",path_schema},
                          {"normal",path_schema},{"height",path_schema},{"directx_normal",{{"type","boolean"}}}},{"base_color"});
    const Json decal_fields{{"opacity",numeric(0,1)},{"angle",numeric(.1f,90)},{"offset",numeric(0,1)},
        {"order",{{"type","integer"},{"minimum",-100000},{"maximum",100000}}},
        {"path",path_schema},{"maps",decal_maps},{"dimensions",vec_schema(.001f,10000)},
        {"position",vec_schema()},{"rotation",vec_schema(-36000,36000)}};
    for (const std::string mode:{"project","mesh","set"}) {
        auto props=decal_fields;
        std::vector<std::string> required;
        if (mode=="project") {
            props["target"]=id_schema;
            required={"target","position","dimensions"};
        } else props["id"]=id_schema;
        if (mode=="set") required={"id"};
        else props["name"]=profile_name;
        const auto cmd="decal."+mode;
        change(cmd.c_str(),mode=="project"?
            "Project RGBA onto target in an oriented box. +Z points outward, dimensions are width, height, depth in metres.":
            mode=="mesh"?"Turn a UV mesh (id) into a decal or create a new XY decal quad. Supply path or maps.":
            "Change a decal's placement, material or projection. A PNG path replaces the map set.",
            props,required,[this,mode,decal_maps](Scene& next,const Json& args) {
                Object* ptr=nullptr;
                const bool existing=args.contains("id");
                if (existing) {
                    ptr=&find_object(next,args);
                    if (mode=="set" && !ptr->decal) throw Error("InvalidDecal","Select a decal");
                    if (mode=="mesh" && (ptr->decal || ptr->material_count()!=1 || ptr->material.paint ||
                        ptr->material.coating || ptr->material.shaderixel || ptr->design))
                        throw Error("InvalidDecal","Use an unpainted UV object with one regular material");
                    if (mode=="mesh" && (!ptr->morphs.empty() || !ptr->zones.empty() || ptr->instance_of || ptr->lod_of))
                        throw Error("InvalidDecal","A decal is an independent mesh without morphs or zones. Duplicate and bake it first");
                } else {
                    if (next.objects.size()>=max_objects) throw Error("SceneLimit","Object limit reached");
                    ptr=&next.objects.emplace_back();
                    ptr->source="mesh";
                    ptr->id=next_id_++;
                    ptr->name=mode=="project"?"Projected decal":"Mesh decal";
                }
                auto& obj=*ptr;
                if (mode!="set") {
                    obj.decal=Decal{};
                    obj.name=args.value("name",obj.name);
                    if (mode=="project") {
                        obj.decal->target=args.at("target").get<std::uint64_t>();
                        obj.mesh=std::make_shared<Mesh>();
                    }
                }
                auto& decal=*obj.decal;
                read_decal_fields(decal,args);
                set_object_pose(obj,read_pose(args,object_pose(obj)));
                if (args.contains("dimensions")) {
                    if (existing && !decal.target) throw Error("InvalidDecal","Use object.transform scale for a mesh decal");
                    obj.dimensions=vector(args.at("dimensions"),.001f,10000);
                }
                if (!decal.target && !existing) {
                    auto m=std::make_shared<Mesh>();
                    for (auto uv:std::array<glm::vec2,4>{{{0,0},{1,0},{1,1},{0,1}}})
                        m->vertices.push_back({{(uv.x-.5f)*obj.dimensions.x,(uv.y-.5f)*obj.dimensions.y,0},{0,0,1},uv});
                    append_face(*m,{{0,1,2,3},4});
                    obj.mesh=m;
                }
                Json warnings=Json::array();
                if (args.contains("path") || args.contains("maps")) warnings=decal_texture(obj.material,decal,args,decal_maps);
                if (!obj.material.textures || !obj.material.texture_files || !obj.material.texture_files->contains("base_color"))
                    throw Error("InvalidDecal","Choose an RGBA PNG or a mapped object");
                if (!existing) next.selected=obj.id;
                if (mode=="project") {
                    auto receiver=std::ranges::find(next.objects,decal.target,&Object::id);
                    if (receiver==next.objects.end() || receiver->decal) throw Error("InvalidDecal","Select a non-decal target");
                    obj.mesh=std::make_shared<Mesh>(decal_patch(obj,*receiver));
                    if (obj.mesh->indices.empty()) throw Error("ProjectionMiss","Point +Z outward and intersect the receiver");
                }
                auto result=describe(obj);
                if (!warnings.empty()) result["warnings"]=warnings;
                return result;
            });
    }
    add("decal.export_preset","Save a MeshShade.Decal.1 preset referencing the original PNG maps.",
        false,{{"id",id_schema},{"path",path_schema}},{"id","path"},[this](const Json& args,const auto&) {
            const auto scene=snapshot();
            const auto& obj=find_object(scene,args);
            const auto file=std::filesystem::absolute(path_of(args.at("path")));
            if (file.extension()!=".json" || !obj.decal || !obj.material.texture_files)
                throw Error("InvalidDecal","Select a decal and choose a .json file");
            auto maps=*obj.material.texture_files;
            for (auto& f:maps) if (f.is_string()) f=texture_reference(f,file);
            Json preset{{"format","MeshShade.Decal.1"},{"maps",maps},{"opacity",obj.decal->opacity}};
            const auto& relief=obj.material.parallax;
            if (relief.depth>0) preset["parallax"]={{"depth",relief.depth},{"min_steps",relief.min_steps},{"max_steps",relief.max_steps}};
            write_json(file,preset,1024*1024);
            return Json{{"id",obj.id}};
        });
    change("decal.freeze","Keep the current clipped projection as a standalone editable mesh decal.",
        {{"id",id_schema}},{"id"},[](Scene& next,const Json& args) {
            auto& obj=find_object(next,args);
            if (!obj.decal || !obj.decal->target || obj.mesh->indices.empty())
                throw Error("InvalidDecal","Select a projection that intersects a surface");
            obj.decal->target=0;
            return describe(obj);
        });
    change("decal.clear","Keep decal geometry and convert to an ordinary opaque PBR mesh.",
        {{"id",id_schema}},{"id"},[](Scene& next,const Json& args) {
            auto& obj=find_object(next,args);
            if (!obj.decal || obj.mesh->indices.empty()) throw Error("InvalidDecal","Select a visible decal");
            obj.decal.reset();
            return describe(obj);
        });
    add("scene.export_decals","Export visible decal placements, texture references and mesh geometry in metres.",
        false,{{"path",path_schema},{"package",{{"type","boolean"}}},{"glb",{{"type","boolean"}}},
               {"unreal",{{"type","boolean"}}}},{"path"},[this](const Json& args,const auto& context) {
            const auto scene=snapshot();
            const auto dest=std::filesystem::absolute(path_of(args.at("path")));
            const bool package=args.value("package",false);
            const bool unreal=package && args.value("unreal",true);
            const bool glb=package && args.value("glb",true);
            if (!package && (args.contains("glb") || args.contains("unreal")))
                throw Error("InvalidPath","Select package mode and an empty directory");
            if (package && std::filesystem::exists(dest) &&
                (!std::filesystem::is_directory(dest) || !std::filesystem::is_empty(dest)))
                throw Error("InvalidPath","Choose an empty directory for the decal package");
            const auto out=package ? dest/"Decals.json" : dest;
            if (out.extension()!=".json") throw Error("InvalidPath","Choose a JSON file for the decal manifest");
            Json decals=Json::array();
            for (const auto& obj:scene.objects) {
                if (!obj.visible || !obj.decal || obj.mesh->indices.empty()) continue;
                context.cancellation.check();
                const auto& mat=obj.material;
                if (!mat.texture_files || !mat.textures || !mat.texture_files->contains("base_color"))
                    throw Error("TextureRead","Relink decal maps before export");
                auto item=decal_properties(*obj.decal);
                item["id"]=obj.id;
                item["name"]=obj.name;
                item["dimensions"]=array(obj.dimensions*obj.scale);
                item["rotation"]=array(obj.rotation);
                item["axis_u"]=array(object_orientation(obj.rotation)*vec3(1,0,0));
                item["axis_v"]=array(object_orientation(obj.rotation)*vec3(0,1,0));
                item["normal"]=array(object_orientation(obj.rotation)*vec3(0,0,1));
                item["maps"]=*mat.texture_files;
                for (auto& f:item["maps"]) if (f.is_string()) f=texture_reference(f,out);
                item["color"]=array(mat.color);
                item["roughness"]=mat.roughness;
                item["metallic"]=mat.metallic;
                if (!obj.decal->target) item["mesh"]=mesh_json(*effective_mesh(obj));
                for (unsigned i=0;i<obj.array_count;++i) {
                    item["position"]=array(obj.position+float(i)*obj.array_step);
                    item["copy"]=i;
                    decals.push_back(item);
                }
            }
            if (decals.empty()) throw Error("InvalidDecal","No visible decals intersect the scene");
            const auto count=decals.size();
            Json document{{"format","MeshShade.Decals.1"},{"units","metre"},{"up","Z"},{"decals",std::move(decals)}};
            if (package) {
                std::filesystem::create_directories(dest);
                // Stage under a unique sibling of the manifest. Publish the manifest last.
                const auto stage=dest/(".meshshade-"+cymcp::random_token(16));
                if (!std::filesystem::create_directory(stage)) throw Error("WriteError","Cannot stage decals");
                struct Staging {
                    std::filesystem::path path;
                    ~Staging() {
                        std::error_code ec;
                        for (const auto& entry:std::filesystem::directory_iterator(path,ec))
                            std::filesystem::remove(entry.path(),ec);
                        std::filesystem::remove(path,ec);
                    }
                } cleanup{stage};
                const auto export_model=[&](std::uint64_t id,const std::filesystem::path& file) {
                    const auto blender=blender_executable();
                    if (blender.empty()) throw Error("BlenderNotFound","Set MESHSHADE_BLENDER to export FBX and GLB");
                    cymcp::PrivateFile bake("decal-export","");
                    const bool fbx=file.extension()==".fbx";
                    auto objects=export_meshes(scene,id,fbx ? std::filesystem::path{} : bake.path().parent_path(),
                                               context.cancellation,false,!fbx,false,fbx,!fbx);
                    Json request{{"action","export"},{"path",cymcp::path_utf8(file)},{"objects",std::move(objects)}};
                    run_worker(resources_,"blender_tools.py",request,context,blender);
                };
                std::map<std::filesystem::path,std::string> files;
                for (auto& item:document["decals"]) {
                    context.cancellation.check();
                    for (auto& [key,v]:item.at("maps").items()) {
                        if (!v.is_string()) continue;
                        const auto source=(dest/path_of(v)).lexically_normal();
                        const auto tag="Map_"+std::to_string(files.size())+".png";
                        const auto [it,added]=files.try_emplace(source,tag);
                        if (added) std::filesystem::copy_file(source,stage/tag);
                        v=it->second;
                    }
                    if (unreal && item.at("mode")=="mesh") {
                        const auto id=item.at("id").get<std::uint64_t>();
                        const auto name="SM_Decal_"+std::to_string(id)+".fbx";
                        if (item.at("copy")==0) export_model(id,stage/name);
                        item["fbx"]=name;
                    }
                }
                if (glb) {
                    export_model(0,stage/"Scene.glb");
                    document["scene"]="Scene.glb";
                }
                if (unreal) std::filesystem::copy_file(resources_/"unreal_decals.py",stage/"unreal_decals.py");
                write_json(stage/"Decals.json",document,max_scene_bytes);
                context.cancellation.check();
                std::vector<std::filesystem::path> staged;
                for (const auto& entry:std::filesystem::directory_iterator(stage))
                    if (entry.path().filename()!="Decals.json") staged.push_back(entry.path());
                staged.push_back(stage/"Decals.json");
                for (const auto& file:staged) {
                    if (std::filesystem::exists(dest/file.filename())) throw Error("WriteError","Output changed during export");
                    std::filesystem::rename(file,dest/file.filename());
                }
            } else write_json(out,document,max_scene_bytes);
            return Json{{"decals",count},{"path",cymcp::path_utf8(out)}};
        });
