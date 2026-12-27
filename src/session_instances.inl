// SPDX-License-Identifier: GPL-3.0-or-later
// Geometry is owned by a scene object. Instances keep their own pose and
// material stack, and snapshot the source's evaluated mesh by shared pointer.
void share_geometry(Object& target, const Object& source) {
    if (source.instance_of || source.id == target.id || source.decal || source.rig || !source.morphs.empty() ||
        source.design || !source.sculpt_levels.empty())
        throw Error("InstanceSource","Use a static mesh or primitive as the source");
    if (target.rig || !target.morphs.empty() || target.decal || target.design || target.modifiers || !target.sculpt_levels.empty())
        throw Error("LinkedGeometry","Detach before changing the geometry of an instance");
    target.source="mesh";
    target.instance_of=source.id;
    target.zones.clear();
    target.photos.reset();
    target.mesh=modified_mesh(source);
    target.dimensions=source.dimensions;
    target.sockets=source.sockets;
    validate_slots(target);
}

// Opt-in for a volume rescaled to explicit local dimensions. Keep both source and target intact.
Object projection_source(const Object& source,const Object& target,bool fit) {
    auto result=source;
    if (!fit) return result;
    if (source.rig || target.rig) throw Error("Transfer","Fit requires two static meshes");
    const auto bounds=[](const Mesh& mesh) {
        if (mesh.vertices.empty()) throw Error("Transfer","Cannot fit an empty surface");
        auto lo=mesh.vertices.front().position, hi=lo;
        for (const auto& v:mesh.vertices) {
            lo=glm::min(lo,v.position);
            hi=glm::max(hi,v.position);
        }
        const auto size=hi-lo;
        if (std::min({size.x,size.y,size.z})<1.e-7f)
            throw Error("Transfer","Bounding-box fitting requires non-flat surfaces");
        return std::pair{lo,size};
    };
    const auto [low,extent]=bounds(*modified_mesh(source));
    const auto [origin,size]=bounds(*modified_mesh(target));
    auto fitted=std::make_shared<Mesh>(*modified_mesh(source));
    const auto factor=size/extent;
    for (auto& vertex:fitted->vertices) {
        vertex.position=origin+(vertex.position-low)*factor;
        const auto normal=vertex.normal/factor;
        if (glm::dot(normal,normal)>1e-16f) vertex.normal=glm::normalize(normal);
    }
    result.mesh=std::move(fitted);
    result.modifier_mesh.reset();
    result.deformed_mesh.reset();
    result.position=target.position;
    result.scale=target.scale;
    result.rotation=target.rotation;
    update_pose_mesh(result);
    return result;
}

Object geometry_copy(const Object& source, std::uint64_t id) {
    Object result;
    result.id=id;
    result.name=source.name;
    result.group=source.group;
    result.source="mesh";
    result.mesh=modified_mesh(source);
    result.dimensions=source.dimensions;
    result.position=source.position;
    result.rotation=source.rotation;
    result.scale=source.scale;
    result.material=source.material;
    result.extra_materials=source.extra_materials;
    result.sockets=source.sockets;
    result.layer_names=source.layer_names;
    for (std::size_t i=0;i<result.material_count();++i) result.material_at(i).link.reset();
    return result;
}

const Object& instance_source(const Scene& scene, std::uint64_t id) {
    const auto it=std::ranges::find(scene.objects,id,&Object::id);
    if (it==scene.objects.end()) throw Error("InstanceSource","Missing source. Detach linked instances before removing it");
    return *it;
}

// A level is a static mesh of its own. Any other edit leaves it as an independent object.
bool is_static_level(const Object& level, const Object& base) {
    return !base.lod_of && !level.instance_of && !level.rig && !level.decal;
}

void detach_level(Object& level) {
    level.lod_of=0;
    level.lod_distance=0;
}

Json check_connections(const Scene& scene, double tolerance=1e-4) {
    auto issues=Json::array();
    std::map<std::pair<std::uint64_t,std::string>,bool> used;
    for (const auto& pair:scene.connections) {
        if (!pair.is_array() || pair.size()!=2) throw Error("Connection","Expected two endpoints");
        const Object* objects[2]{};
        const ModuleSocket* sockets[2]{};
        std::string reason;
        for (int k=0;k<2;++k) {
            const auto& endpoint=pair[k];
            if (!endpoint.is_array() || endpoint.size()!=2) throw Error("Connection","Expected [object ID, socket name]");
            cymcp::validate(endpoint[0],id_schema);
            cymcp::validate(endpoint[1],socket_name);
            const auto id=endpoint[0].get<std::uint64_t>();
            const auto name=endpoint[1].get<std::string>();
            const auto it=std::ranges::find(scene.objects,id,&Object::id);
            if (!used.emplace(std::make_pair(id,name),true).second) reason="occupied";
            if (it==scene.objects.end()) { reason="missing_object"; continue; }
            objects[k]=&*it;
            auto s=std::ranges::find(it->sockets,name,&ModuleSocket::name);
            if (s==it->sockets.end()) reason="missing_socket";
            else sockets[k]=&*s;
        }
        double gap=0;
        if (reason.empty()) {
            const auto& a=*sockets[0];
            const auto& b=*sockets[1];
            const auto& x=*objects[0];
            const auto& y=*objects[1];
            const auto u=socket_frame(x,a), v=socket_frame(y,b);
            gap=glm::distance(x.position+local_to_object(x,a.position),y.position+local_to_object(y,b.position));
            if (x.id==y.id || a.type!=b.type || (a.polarity==b.polarity && a.polarity!="neutral")) reason="incompatible";
            else if (gap>tolerance) reason="gap";
            else if (glm::dot(u[2],v[2])>-.99999f || glm::dot(u[1],v[1])<.99999f) reason="orientation";
        }
        if (!reason.empty()) issues.push_back({{"endpoints",pair},{"reason",reason},{"gap_m",gap}});
    }
    return {{"connections",scene.connections.size()},{"issues",std::move(issues)},
            {"instances",std::ranges::count_if(scene.objects,[](const auto& o){return o.instance_of!=0;})}};
}
