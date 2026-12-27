// SPDX-License-Identifier: GPL-3.0-or-later
// Included from session.cpp. Projectors are world-space boxes. The clipped
// triangles are derived, so a save/reopen never accumulates geometric offsets.
Json decal_properties(const Decal& d) {
    return {{"mode",d.target?"projected":"mesh"},{"target",d.target},{"opacity",d.opacity},
            {"offset",d.offset},{"angle",d.angle},{"order",d.order}};
}

void read_decal_fields(Decal& d, const Json& spec) {
    if (spec.contains("opacity")) d.opacity=number(spec.at("opacity"),0,1);
    if (spec.contains("offset")) d.offset=number(spec.at("offset"),0,1);
    if (spec.contains("angle")) d.angle=number(spec.at("angle"),.1f,90);
    if (spec.contains("order")) d.order=static_cast<int>(number(spec.at("order"),-100000,100000));
}

Mesh decal_patch(const Object& projector, const Object& receiver) {
    const auto& d=*projector.decal;
    const auto& mesh=*effective_mesh(receiver);
    const auto box=projector.dimensions*.5f;
    const auto rot=object_orientation(projector.rotation);
    const auto inv=glm::conjugate(rot);
    const float minimum=std::max(0.f,std::cos(glm::radians(d.angle)));
    Mesh result;
    if (!receiver.visible) return result;
    // The patch is shaded like the surface below it.
    result.custom_normals=true;
    struct Corner { vec3 at,normal; };
    // Intersection of a triangle and six half spaces has at most nine corners.
    std::array<Corner,12> a{},b{};
    for (unsigned copy=0;copy<receiver.array_count;++copy) {
        const auto origin=receiver.position+float(copy)*receiver.array_step-projector.position;
        for (std::size_t k=0;k<mesh.indices.size();k+=3) {
            for (int j=0;j<3;++j) {
                const auto& vertex=mesh.vertices[mesh.indices[k+j]];
                a[j]={inv*(origin+vertex.position),(inv*vertex.normal)*projector.scale};
            }
            const auto normal=glm::cross(a[1].at-a[0].at,a[2].at-a[0].at);
            if (normal.z<=minimum*glm::length(normal)) continue;
            for (int j=0;j<3;++j) a[j].at/=projector.scale;
            const auto lo=glm::min(a[0].at,glm::min(a[1].at,a[2].at)), hi=glm::max(a[0].at,glm::max(a[1].at,a[2].at));
            if (glm::any(glm::greaterThan(lo,box)) || glm::any(glm::lessThan(hi,-box))) continue;
            unsigned n=3;
            for (int side=0;side<6 && n>=3;++side) {
                unsigned count=0;
                const int dim=side/2;
                const auto dist=[&](vec3 v){return box[dim]+(side%2?-v[dim]:v[dim]);};
                for (unsigned j=0;j<n;++j) {
                    const auto from=a[j],to=a[(j+1)%n];
                    const float x=dist(from.at), y=dist(to.at);
                    if (x>=0) b.at(count++)=from;
                    if ((x>0 && y<0)||(x<0 && y>0))
                        b.at(count++)={glm::mix(from.at,to.at,x/(x-y)),glm::mix(from.normal,to.normal,x/(x-y))};
                }
                std::swap(a,b);
                n=count;
            }
            if (n<3) continue;
            const auto start=static_cast<std::uint32_t>(result.vertices.size());
            if (!fits_generation(result.vertices.size()+n,result.indices.size()+3*(n-2)))
                throw Error("MeshLimit","Reduce projector size or simplify the receiving mesh");
            const auto before=result.indices.size();
            for (unsigned i=1;i+1<n;++i) {
                if (glm::length(glm::cross(a[i].at-a[0].at,a[i+1].at-a[0].at))<1.e-14f) continue;
                result.indices.insert(result.indices.end(),{start,start+i,start+i+1});
            }
            if (before==result.indices.size()) continue;
            for (unsigned i=0;i<n;++i) {
                auto [at,shading]=a[i];
                const auto uv=glm::vec2(at)/glm::vec2(projector.dimensions)+.5f;
                at.z+=d.offset/projector.scale.z;
                if (glm::dot(shading,shading)<1.e-12f) shading=normal*projector.scale;
                result.vertices.push_back({at,glm::normalize(shading),glm::clamp(uv,0.f,1.f)});
            }
        }
    }
    return result;
}

void refresh_projectors(Scene& scene,const Scene* previous=nullptr) {
    for (auto& obj:scene.objects) {
        if (!obj.decal) continue;
        if (obj.material_count()!=1 || obj.material.coating || obj.material.shaderixel)
            throw Error("InvalidDecal","Use one regular PBR material for a decal");
        const auto id=obj.decal->target;
        if (!id) continue;
        if (obj.rig || obj.modifiers || obj.keys || !obj.sculpt_levels.empty() || obj.array_count!=1 || obj.body)
            throw Error("InvalidDecal","Convert the projection to a mesh decal before editing topology or animation");
        auto target=std::ranges::find(scene.objects,id,&Object::id);
        if (target==scene.objects.end() || target->decal)
            throw Error("InvalidDecal","Choose an existing, non-decal receiver");
        if (previous) {
            const auto old=std::ranges::find(previous->objects,obj.id,&Object::id);
            const auto src=std::ranges::find(previous->objects,id,&Object::id);
            if (old!=previous->objects.end() && src!=previous->objects.end() && old->decal &&
                old->decal->target==id && old->decal->offset==obj.decal->offset && old->decal->angle==obj.decal->angle &&
                old->position==obj.position && old->rotation==obj.rotation && old->scale==obj.scale &&
                old->dimensions==obj.dimensions && src->visible==target->visible && src->position==target->position &&
                src->array_count==target->array_count && src->array_step==target->array_step &&
                effective_mesh(*src)==effective_mesh(*target)) {
                if (obj.mesh!=old->mesh) throw Error("InvalidDecal","Freeze the projection before editing its mesh");
                continue;
            }
        }
        obj.mesh=std::make_shared<Mesh>(decal_patch(obj,*target));
        update_pose_mesh(obj);
    }
}

Json decal_texture(Material& mat,Decal& decal,const Json& args,const Json& schema) {
    Json warnings=Json::array(),relief;
    auto maps=args.value("maps",Json::object());
    if (args.contains("path") && args.contains("maps"))
        throw Error("InvalidDecal","Use either path or maps");
    if (args.contains("path")) {
        const auto path=std::filesystem::absolute(path_of(args.at("path")));
        if (path.extension()==".json" || path.extension()==".JSON") {
            const auto preset=read_json(path,1024*1024);
            const auto profile=read_surface_profile(path,preset);
            if (!profile) throw Error("InvalidDecal","Expected a MeshShade.Decal.1 preset, or a Shaderixel .sxdecal.json or .sxmat.json file");
            maps=profile->maps;
            warnings=profile->warnings;
            relief=profile->parallax;
            for (const auto* unsupported:{"mesh_maps"}) if (maps.contains(unsupported)) {
                maps.erase(unsupported);
                warnings.push_back("A decal does not use the "+std::string(unsupported)+" map");
            }
            cymcp::validate(maps,schema);
            if (!args.contains("opacity") && preset.contains("opacity")) decal.opacity=number(preset.at("opacity"),0,1);
        } else maps["base_color"]=args.at("path");
    }
    if (!maps.contains("base_color")) throw Error("InvalidDecal","Supply an RGBA base_color PNG");
    for (auto& [k,v]:maps.items())
        if (k!="directx_normal") v=cymcp::path_utf8(std::filesystem::absolute(path_of(v)).lexically_normal());
    mat.texture_files=std::make_shared<Json>(maps);
    mat.unpainted_textures=load_textures(maps);
    mat.color=vec3(1);
    mat.roughness=maps.contains("orm")?1.f:.55f;
    mat.metallic=maps.contains("orm")?1.f:0.f;
    mat.parallax={};
    if (!relief.is_null()) set_parallax(mat,relief);
    compose_paint(mat);
    return warnings;
}
