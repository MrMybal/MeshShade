// SPDX-License-Identifier: GPL-3.0-or-later
// Included from register_tools, sharing the regular mesh transaction and undo path.
    const Json outline_schema{{"type","array"},{"minItems",3},{"maxItems",1024},
        {"items",{{"type","array"},{"minItems",2},{"maxItems",2},{"items",numeric(-10000,10000)}}}};
    const Json route_schema{{"type","array"},{"minItems",2},{"maxItems",100001},{"items",vec_schema()}};
    for (const std::string kind : {"extrude_profile", "sweep", "loft", "tube"}) {
        Json fields{{"name",profile_name},{"position",vec_schema()},{"caps",{{"type","boolean"}}},
                    {"smooth",{{"type","boolean"}}},{"smooth_angle",numeric(0,180)},{"twist",numeric(-36000,36000)}};
        std::vector<std::string> must;
        std::string help;
        if (kind=="extrude_profile") {
            fields["height"]=numeric(.0001f,10000);
            must.push_back("height");
            help="Extrude a simple XY outline along +Z, including concave caps.";
        } else {
            fields["path"]=route_schema;
            fields["up"]=vec_schema();
            must.push_back("path");
            help="Sweep a closed XY profile along a 3D polyline with parallel transport.";
        }
        if (kind=="loft") {
            fields["sections"]={{"type","array"},{"minItems",2},{"maxItems",100001},{"items",outline_schema}};
            must.push_back("sections");
            help="Loft matching closed profiles, one per path point. Profiles must share winding and corner order.";
        } else if (kind=="tube") {
            fields["radius"]=numeric(.0001f,10000);
            fields["end_radius"]=numeric(.0001f,10000);
            fields["sides"]={{"type","integer"},{"minimum",3},{"maximum",1024}};
            must.push_back("radius");
            help="Build a smooth round tube along a 3D polyline, optionally tapered.";
        } else {
            fields["profile"]=outline_schema;
            must.push_back("profile");
        }
        const auto command="mesh."+kind;
        change(command.c_str(),help.c_str(),fields,must,[kind,add_profile](Scene& next, const Json& params) {
            std::vector<vec3> path;
            if (kind=="extrude_profile") path={{0,0,0},{0,0,params.at("height").get<float>()}};
            else for (const auto& v:params.at("path")) path.push_back(vector(v));
            std::vector<std::vector<glm::vec2>> rings;
            const auto outline=[&](const Json& points) {
                auto& ring=rings.emplace_back();
                for (auto& v:points) ring.emplace_back(v[0].get<float>(),v[1].get<float>());
            };
            if (kind=="loft") {
                if (params.at("sections").size()!=path.size())
                    throw Error("InvalidProfile","Match the number of sections to the path");
                for (auto& ring:params.at("sections")) outline(ring);
            } else if (kind=="tube") {
                auto sides=params.value("sides",24u);
                if (!fits_generation(2ull*sides*(path.size()+1),6ull*sides*path.size()))
                    throw Error("MeshLimit","Reduce path points or tube sides");
                const float r=params.at("radius").get<float>(), end=params.value("end_radius",r);
                for (std::size_t i=0;i<(end==r?1:path.size());++i) {
                    const float radius=glm::mix(r,end,float(i)/float(path.size()-1));
                    auto& ring=rings.emplace_back();
                    for (unsigned j=0;j<sides;++j) {
                        float a=float(j)*6.28318530718f/float(sides);
                        ring.emplace_back(radius*std::cos(a),radius*std::sin(a));
                    }
                }
            } else outline(params.at("profile"));
            try {
                auto mesh=make_sweep(path,std::move(rings),vector(params.value("up",array(vec3(0,1,0)))),
                    params.value("caps",true),params.value("smooth",kind=="tube" || params.contains("smooth_angle")),
                    params.value("twist",0.f),params.value("smooth_angle",180.f));
                return add_profile(next,params,kind,std::move(mesh));
            } catch (const std::invalid_argument& e) { throw Error("InvalidProfile",e.what()); }
        });
    }
