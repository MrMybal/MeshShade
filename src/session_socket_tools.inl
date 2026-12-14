// SPDX-License-Identifier: GPL-3.0-or-later
    auto socket_args=socket_fields;
    socket_args["id"]=id_schema;
    change("socket.set","Add or replace a named, typed socket in local metres. Normal points outward.",
        socket_args,{"id","name","type","position","normal","up"},[](Scene& scene,const Json& args) {
            auto& obj=find_object(scene,args);
            if (obj.decal) throw Error("SocketTarget","Choose a module instead of a decal");
            auto data=args;
            data.erase("id");
            auto s=read_socket(data);
            auto it=std::ranges::find(obj.sockets,s.name,&ModuleSocket::name);
            if (it==obj.sockets.end()) obj.sockets.push_back(s);
            else *it=s;
            return socket_info(obj,s,true);
        });
    change("socket.remove","Remove a named module socket.",{{"id",id_schema},{"name",socket_name}},
        {"id","name"},[](Scene& scene,const Json& args) {
            auto& obj=find_object(scene,args);
            const auto key=socket_at(obj,args.at("name")).name;
            std::erase_if(obj.sockets,[&](const auto& s){return s.name==key;});
            return Json{{"removed",key}};
        });
    add("socket.list","Read local and world frames of all sockets on the base instance.",true,
        {{"id",id_schema}},{"id"},[this](const Json& args,const auto&) {
            const auto scene=snapshot();
            const auto& obj=find_object(scene,args);
            Json sockets=Json::array();
            for (const auto& s:obj.sockets) sockets.push_back(socket_info(obj,s,true));
            return Json{{"sockets",std::move(sockets)}};
        });
    change("socket.snap","Mate compatible sockets once. Turn around target normal in degrees, gap in metres.",
        {{"id",id_schema},{"socket",socket_name},{"target",id_schema},{"target_socket",socket_name},
         {"turn",numeric(-36000,36000)},{"gap",numeric(-10000,10000)}},
        {"id","socket","target","target_socket"},[](Scene& scene,const Json& a) {
            auto& moving=find_object(scene,a);
            const auto& target=find_object(scene,Json{{"id",a.at("target")}});
            if (moving.id==target.id || moving.design || moving.decal || target.decal)
                throw Error("SocketTarget","Use distinct modules and bake a parametric design before moving it");
            const auto& from=socket_at(moving,a.at("socket"));
            const auto& to=socket_at(target,a.at("target_socket"));
            if (from.type!=to.type || (from.polarity==to.polarity && from.polarity!="neutral"))
                throw Error("SocketMismatch","Socket types must match and polarities must be complementary or neutral");
            const auto b=socket_frame(target,to);
            const auto up=glm::angleAxis(glm::radians(a.value("turn",0.f)),b[2])*b[1];
            const auto rotation=socket_basis(-b[2],up)*glm::transpose(socket_basis(from.normal/moving.scale,from.up*moving.scale));
            moving.rotation=socket_angles(rotation);
            const auto anchor=target.position+local_to_object(target,to.position)+b[2]*a.value("gap",0.f);
            moving.position=vector(array(anchor-local_to_object(moving,from.position)));
            const auto actual=socket_frame(moving,from);
            if (glm::dot(actual[2],b[2])>-.99999f || glm::dot(actual[1],up)<.99999f)
                throw Error("SocketFrame","Rotation could not be represented accurately");
            return Json{{"id",moving.id},{"placement",describe_pose(object_pose(moving))},
                        {"socket",socket_info(moving,from,true)},{"target",socket_info(target,to,true)}};
        });
