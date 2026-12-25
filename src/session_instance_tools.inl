// SPDX-License-Identifier: GPL-3.0-or-later
    const auto module_file=[](const Json& value) {
        const auto path=std::filesystem::absolute(path_of(value));
        auto doc=read_json(path,max_scene_bytes);
        for_each_texture_path(doc,[&](Json& file) {
            if (path_of(file).is_relative()) file=cymcp::path_utf8((path.parent_path()/path_of(file)).lexically_normal());
        });
        std::uint64_t id=1;
        const auto arrays=open_arrays(doc,path);
        auto scene=load_scene(doc,id,arrays.get());
        if (scene.objects.size()!=1) throw Error("Module","Expected one object in "+cymcp::path_utf8(path));
        const auto& o=scene.objects.front();
        if (o.rig || o.decal || o.design || o.array_count!=1 || !o.sculpt_levels.empty())
            throw Error("Module","Bake the module to one static mesh");
        return geometry_copy(o,0);
    };
    add("scene.check_connections","Check occupied sockets, types, polarities, gaps, normals and roll.",true,
        {{"tolerance",numeric(0,10000)}},{},[this](const Json& p,const auto&) {
            return check_connections(snapshot(),p.value("tolerance",1e-4));
        });
    change("object.detach","Make a linked placement independently editable without changing its local overrides.",
        {{"id",id_schema}},{"id"},[](Scene& scene,const Json& p) {
            auto& target=find_object(scene,p);
            if (!target.instance_of) throw Error("Instance","Object is already independent");
            target.instance_of=0;
            return describe(target);
        });
    add("object.refresh_source","Read one static .meshshade module. Preserve placement and material overrides.",
        false,{{"id",id_schema},{"path",path_schema},{"apply",{{"type","boolean"}}}},{"id","path"},
        [this,module_file](const Json& p,const cymcp::CallContext& context) {
            auto fresh=module_file(p.at("path"));
            context.cancellation.check();
            std::lock_guard lock(mutex_);
            auto next=scene_;
            auto& root=find_object(next,p);
            if (root.instance_of || root.rig || root.decal || root.design || root.modifiers || !root.sculpt_levels.empty())
                throw Error("InstanceSource","Refresh an independent static source without modifiers");
            if (root.material_count()!=fresh.material_count()) throw Error("Module","Material slot count changed");
            for (std::size_t i=0;i<root.material_count();++i)
                if (root.material_at(i).name!=fresh.material_at(i).name)
                    throw Error("Module","Material slots changed order or name");
            auto changed=Json::array();
            for (const auto& old:root.sockets) {
                auto it=std::ranges::find(fresh.sockets,old.name,&ModuleSocket::name);
                if (it==fresh.sockets.end() || *it!=old) changed.push_back(old.name);
            }
            root.source="mesh";
            root.mesh=fresh.mesh;
            root.dimensions=fresh.dimensions;
            root.sockets=fresh.sockets;
            const auto id=root.id;
            auto preview=next;
            unsigned count=1;
            for (auto& obj:preview.objects) if (obj.instance_of==id) { share_geometry(obj,root); ++count; }
            auto report=check_connections(preview);
            report["changed_sockets"]=std::move(changed);
            report["placements"]=count;
            report["applied"]=p.value("apply",false);
            if (p.value("apply",false)) commit(std::move(next));
            return report;
        });
    add("scene.assemble","Append a modular layout. Each module file is read once. Links use [placement key, socket].",
        false,{{"modules",{{"type","object"}}},
               {"instances",{{"type","array"},{"minItems",1},{"maxItems",max_objects},
                    {"items",arguments({{"id",socket_name},{"module",socket_name},{"origin_m",vec_schema()},
                        {"yaw_deg",numeric(-36000,36000)},{"rotation",vec_schema()},{"scale",vec_schema(.0001f,10000)}},
                        {"id","module","origin_m"})}}},
               {"links",{{"type","array"}}}},{"modules","instances"},
        [this,module_file](const Json& p,const cymcp::CallContext& context) {
            auto next=snapshot();
            if (next.objects.size()+p.at("instances").size()>max_objects)
                throw Error("SceneLimit","Too many placements");
            std::map<std::string,std::size_t> roots;
            std::map<std::string,std::uint64_t> ids;
            std::uint64_t cursor;
            { std::lock_guard lock(mutex_); cursor=next_id_; }
            const auto start=cursor;
            for (const auto& placement:p.at("instances")) {
                context.cancellation.check();
                const auto key=placement.at("module").get<std::string>();
                const auto name=placement.at("id").get<std::string>();
                if (!ids.emplace(name,cursor).second) throw Error("Module","Duplicate placement ID "+name);
                const auto [it,first]=roots.try_emplace(key,next.objects.size());
                Object obj;
                if (first) {
                    if (!p.at("modules").contains(key)) throw Error("Module","Missing module "+key);
                    obj=module_file(p.at("modules").at(key));
                    obj.id=cursor;
                } else {
                    const auto& root=next.objects[it->second];
                    obj=geometry_copy(root,cursor);
                    share_geometry(obj,root);
                }
                ++cursor;
                obj.name=name+"_"+key;
                obj.position=vector(placement.at("origin_m"));
                obj.rotation=placement.contains("rotation")?vector(placement.at("rotation")):vec3(0,0,placement.value("yaw_deg",0.f));
                obj.scale=placement.contains("scale")?vector(placement.at("scale")):vec3(1);
                next.objects.push_back(std::move(obj));
            }
            if (p.contains("links")) for (auto link:p.at("links")) {
                if (!link.is_array() || link.size()!=2) throw Error("Connection","Invalid link");
                for (auto& endpoint:link) {
                    if (!endpoint.is_array() || endpoint.size()!=2 || !endpoint[0].is_string() ||
                        !ids.contains(endpoint[0].get<std::string>())) throw Error("Connection","Unknown placement key");
                    endpoint[0]=ids.at(endpoint[0].get<std::string>());
                }
                next.connections.push_back(std::move(link));
            }
            next.selected=start;
            auto report=check_connections(next);
            report["ids"]=ids;
            report["sources"]=roots.size();
            context.cancellation.check();
            std::lock_guard lock(mutex_);
            if (next.revision!=scene_.revision || start!=next_id_) throw Error("SceneChanged","Retry assembly");
            commit(std::move(next));
            next_id_=cursor;
            return report;
        });
