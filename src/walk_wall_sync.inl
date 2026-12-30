// SPDX-License-Identifier: GPL-3.0-or-later
// Inside VerticalFrame. Work on disposable walk geometry. The original catalogue,
// mesh references and navigation masks are recovered by detach() on every undo.
struct Partition {
    std::string id,level;
    XY a,b;
    double z,height,thickness;
    bool facade;
    const Json* def;
    Footprint frame() const {
        return {(a+b)*.5,{glm::distance(a,b)*.5,thickness*.5},glm::normalize(b-a)};
    }
};
std::map<double,std::vector<Footprint>> wallZones;
std::vector<Partition> partitions;

static Partition segment(const Walk& w,const WalkBuilding& b,const std::string& id,const Json& item) {
    auto level=item.at("level").get<std::string>();
    Partition p{id,level,WalkEnvelope::point(item,"a"),WalkEnvelope::point(item,"b"),b.z(level),
                value(item,"height"),value(item,"thickness"),item.at("kind")=="facade",&item};
    if (item.contains("owner")) {
        const auto key=item.at("owner").get<std::string>();
        const auto& base=w.layout->catalogue->at(key);
        if (w.layout->changes.contains(key)) {
            const auto v=w.layout->inspect(key);
            p.a=w.layout->panelPoint(item,p.a); p.b=w.layout->panelPoint(item,p.b);
            p.height*=v.value("sz",1.);
            p.z+=value(v,"z")-value(base,"z");
        }
    }
    return p;
}
void wall_zone(const Walk& w,const Footprint& f,double low,double high) {
    for (auto& [z,_]:w.map.levels) if (high>z+.275 && low<z+1.98)
        wallZones[z].push_back(f);
}
bool touches_wall(double z,const Footprint& f) const {
    auto it=wallZones.find(z);
    return it!=wallZones.end() && std::ranges::any_of(it->second,[&](auto& box){
        return box.contains(f.center,glm::length(f.half)+1.2);
    });
}
#include "walk_profiles.inl"
void shell_module(Walk& w,const WalkBuilding& b,const std::string& id,const Json& item,const Json& src,const std::map<double,BorderShift>& shifts) {
    // The lining is projected separately by line_hull. Reapplying a rigid
    // transform to an unchanged rotated shell can move vertices by a few
    // microns and invalidate entire floors around an otherwise tiny slit.
    const auto sameShell=[&src](const Json& candidate) {
        if (&candidate==&src) return true;
        if (candidate.size()!=src.size()) return false;
        for (const auto& [key,original]:src.items()) {
            if (key=="lining" || key=="lining_cuts") continue;
            auto it=candidate.find(key);
            if (it==candidate.end() || *it!=original) return false;
        }
        return true;
    };
    const bool manual=!sameShell(item),visible=item.value("visible",true);
    if (!manual && shifts.empty()) return;
    const Point pos(value(item,"x"),value(item,"y"),warp(value(item,"z")));
    const Point pivot(value(src,"x"),value(src,"y"),warp(value(src,"z")));
    const Point scale(value(item,"sx"),value(item,"sy"),value(item,"sz"));
    const auto turn=glm::angleAxis(glm::radians(value(item,"yaw")-value(src,"yaw")),Point(0,0,1));
    std::optional<ProfileSpace> shape;
    XY mount(0);
    if (item.contains("frame")) {
        const auto& frame=item.at("frame");
        auto level=frame.at("deck").get<std::string>();
        if (item.value("follow",true) && b.items.contains(level) && shifts.contains(b.z(level)))
            mount=shifts.at(b.z(level)).offset(XY(pivot),5.);
        if (!item.at("spine").empty() || !item.at("profile").empty() || !item.at("openings").empty()) {
            shape=hull_space(item,src);
            auto& info=report["profiles"][id];
            info=shape->info(item,scale[frame.at("axis").get<int>()]);
            info["mount_shift"]={mount.x,mount.y};
        }
    }
    const WalkSculpt* model=nullptr;
    const WalkTopology* topology=nullptr;
    if (item.contains("topology")) {
        topology=b.envelope->modifiedMeshes.at(id).get();
        report["topology"][id]=topology->counts();
    }
    WalkSculpt::Changes moves;
    bool localOnly=false;
    if (topology || (item.contains("sculpt") && !item.at("sculpt").empty())) {
        model=&b.envelope->mesh(id,item);
        moves=model->read(item);
        auto base=item;
        base["sculpt"]=Json::array();
        base.erase("topology");
        localOnly=sameShell(base) && shifts.empty() && heights.empty();
    }
    std::size_t slot=0;
    for (auto& k:item.at("parts")) {
        auto i=k.get<std::size_t>();
        const auto material=slot++;
        auto& o=w.scene.objects.at(i); auto& part=w.parts.at(i);
        if (!o.mesh) continue;
        const auto orient=glm::dquat(object_orientation(o.rotation));
        const auto center=Point(o.position+part.center);
        if (!manual && std::ranges::none_of(shifts,[&](auto& it){
            if (center.z+part.radius<it.first-1. || center.z-part.radius>it.first+7.) return false;
            return std::ranges::any_of(it.second.spans,[&](auto& line){
                return glm::distance((line.a+line.b)*.5,XY(center))<part.radius+6.+.5*glm::distance(line.a,line.b);
            });
        })) continue;
        auto place=[&](Point origin) {
            Point q=pos+turn*(orient*(scale*(glm::conjugate(orient)*(origin-pivot))));
            if (glm::length(mount)>1.e-6) q+=Point(mount,0);
            else if (item.value("follow",true)) {
                double best=1.e10;
                XY delta(0);
                for (auto& [z,shift]:shifts) if (origin.z>=z-1. && origin.z<=z+7. && std::abs(origin.z-z)<best) {
                    const auto d=shift.offset(XY(origin),5.);
                    if (glm::length(d)>1.e-6) {delta=d;best=std::abs(origin.z-z);}
                }
                q+=Point(delta,0);
            }
            return q;
        };
        std::vector<glm::vec3> offsets;
        std::shared_ptr<Mesh> rebuilt;
        const Mesh* surface=o.mesh.get();
        bool retriangulated=topology && topology->changed.contains(unsigned(material));
        if (model) {
            const auto first=model->offsets.at(material),end=model->offsets.at(material+1);
            const auto& reference=b.envelope->models->get(item);
            const unsigned initialCorner=reference.offsets.at(material),stop=reference.offsets.at(material+1);
            const auto& original=originals.contains(i)?originals.at(i).mesh:o.mesh;
            if (stop-initialCorner!=o.mesh->vertices.size() || original->vertices.size()!=stop-initialCorner)
                throw std::runtime_error("Liaison de sculpture incompatible avec la visite.");
            for (auto j=initialCorner;j<stop;++j)
                if (glm::vec3(reference.points[reference.corners[j]])!=original->vertices[j-initialCorner].position)
                    throw std::runtime_error("Le maillage de référence ne correspond pas à la coque.");
            const double datum=value(src,"z");
            if (retriangulated) {
                // Material colours are constant per walk triangle. Keep the parent
                // sample through splits, and the original corner on retained faces.
                rebuilt=std::make_shared<Mesh>();
                rebuilt->vertices.reserve(end-first);rebuilt->indices.reserve(end-first);
                for (auto j=first;j<end;++j) {
                    auto faceId=topology->faceIds[j/3];
                    auto sample=topology->faces[faceId].sample;
                    auto vertex=o.mesh->vertices.at(3*sample-initialCorner+j%3);
                    if (faceId!=sample) {
                        auto q=model->points[model->corners[j]];
                        q.z=warp(datum+q.z)-datum;
                        vertex.position=glm::vec3(q);
                    }
                    rebuilt->indices.push_back(j-first);
                    rebuilt->vertices.push_back(vertex);
                }
                surface=rebuilt.get();
            }
            for (auto j=first;j<end;++j) {
                auto index=model->corners[j];
                auto p=model->points[index];
                if (!moves.contains(index)) continue;
                if (offsets.empty()) offsets.resize(end-first,glm::vec3(0));
                auto d=moves.at(index);
                d.z=warp(datum+p.z+d.z)-warp(datum+p.z);
                offsets[j-first]=glm::vec3(d);
                auto& handle=report["sculpt"][id][std::to_string(index)];
                if (handle.is_null()) {
                    auto q=Point(surface->vertices[j-first].position)+d;
                    if (shape) q=shape->deform(q);
                    auto origin=Point(o.position)+orient*q;
                    auto world=place(origin);
                    handle={{"source",WalkSculpt::triple(p)},{"local",WalkSculpt::triple(p+moves.at(index))},
                            {"handle",WalkSculpt::triple(world)},{"corners",model->incident[index].size()}};
                }
            }
            if (localOnly && offsets.empty() && !retriangulated) continue;
        }
        auto transformed=shape?hull_shape(*surface,*shape,item,offsets):std::make_shared<Mesh>(*surface);
        if (!shape && !offsets.empty()) {
            for (std::size_t j=0;j<offsets.size();++j) transformed->vertices[j].position+=offsets[j];
        }
        Point lo(1.e20),hi(-1.e20);
        bool applied=shape.has_value() || !offsets.empty() || retriangulated;
        if (applied) {
            for (auto& vertex:o.mesh->vertices) {
                auto p=Point(o.position)+orient*Point(vertex.position);
                lo=glm::min(lo,p);hi=glm::max(hi,p);
            }
        }
        if (shape) {
            auto& info=report["profiles"][id];
            info["triangles"][std::to_string(i)]=transformed->indices.size()/3;
        }
        for (auto& vertex:transformed->vertices) {
            const auto origin=Point(o.position)+orient*Point(vertex.position);
            auto q=place(origin);
            if (!visible || glm::distance(origin,q)>1.e-6) applied=true;
            lo=glm::min(lo,glm::min(origin,q)); hi=glm::max(hi,glm::max(origin,q));
            vertex.position=glm::vec3(glm::conjugate(orient)*(q-Point(o.position)));
        }
        if (!applied) continue;
        remember(w,i);
        if (topology) report["topology"][id]["triangles"][std::to_string(i)]=visible?transformed->indices.size()/3:0;
        if (localOnly && retriangulated) {
            // Removed triangles no longer appear in the dense output. Include
            // their old footprints even when a whole material becomes empty.
            auto invalidate=[&](const Mesh& geometry,unsigned j) {
                Point a(1.e20),c(-1.e20);
                for (unsigned k=0;k<3;++k) {
                    auto p=Point(o.position)+orient*Point(geometry.vertices[j+k].position);
                    a=glm::min(a,p);c=glm::max(c,p);
                }
                wall_zone(w,Footprint(XY(a+c)*.5,XY(c-a)*.5,{1,0}),a.z,c.z);
            };
            const auto& ref=b.envelope->models->get(item);
            unsigned initialCorner=ref.offsets[material],first=model->offsets[material];
            for (auto j=initialCorner;j<ref.offsets[material+1];j+=3)
                if (!topology->faces[j/3].active) invalidate(*o.mesh,j-initialCorner);
            for (auto j=first;j<model->offsets[material+1];j+=3) {
                auto f=topology->faceIds[j/3];
                auto& face=topology->faces[f];
                if (face.sample!=f) invalidate(*transformed,j-first);
                else if (std::ranges::any_of(face.vertices,[&](auto v){return moves.contains(v);})) {
                    invalidate(*o.mesh,3*f-initialCorner);
                    invalidate(*transformed,j-first);
                }
            }
        } else if (localOnly) {
            // Invalidate only the old and new extents of the incident faces.
            for (std::size_t j=0;j+2<offsets.size();j+=3) {
                if (offsets[j]==glm::vec3(0) && offsets[j+1]==glm::vec3(0) && offsets[j+2]==glm::vec3(0)) continue;
                Point a(1.e20),c(-1.e20);
                for (auto t=j;t<j+3;++t) {
                    auto old=Point(o.position)+orient*Point(o.mesh->vertices[t].position);
                    auto now=Point(o.position)+orient*Point(transformed->vertices[t].position);
                    a=glm::min(a,glm::min(old,now));c=glm::max(c,glm::max(old,now));
                }
                wall_zone(w,Footprint(XY(a+c)*.5,XY(c-a)*.5,{1,0}),a.z,c.z);
            }
        } else wall_zone(w,Footprint(XY(lo+hi)*.5,XY(hi-lo)*.5,{1,0}),lo.z,hi.z);
        part.hidden=!visible || transformed->indices.empty();
        if (!part.hidden) {
            auto& v=transformed->vertices;
            for (std::size_t j=0;j+2<v.size();j+=3) {
                const auto n=glm::cross(v[j+1].position-v[j].position,v[j+2].position-v[j].position);
                if (glm::length(n)>1.e-8f) v[j].normal=v[j+1].normal=v[j+2].normal=glm::normalize(n);
            }
            o.mesh=transformed;
            Bounds box(*o.mesh);
            part.center=object_orientation(o.rotation)*((box.lo+box.hi)*.5f);
            part.radius=glm::length(box.hi-box.lo)*.5f;
        }
        ++clips;
        auto& stat=report["modules"][std::to_string(i)];
        stat={{"visible",visible},{"min",{lo.x,lo.y,lo.z}},{"max",{hi.x,hi.y,hi.z}},
              {"center",{center.x,center.y,center.z}},{"now",{o.position.x+part.center.x,o.position.y+part.center.y,o.position.z+part.center.z}}};
    }
}
void prepare_walls(Walk& w,const WalkBuilding& b,const Json& edits) {
    if (!b.envelope) return;
    auto& env=*b.envelope;
    std::map<double,BorderShift> shifts;
    for (auto& [id,v]:edits.items()) if (v.contains("contours")) {
        BorderShift edge(b.source.at(id).at("contours"),v.at("contours"));
        if (!edge.spans.empty()) shifts.emplace(b.z(id),std::move(edge));
    }
    std::map<std::size_t,std::set<std::size_t>> suppressed;
    std::map<std::size_t,std::vector<Opening>> linings;
    env.each([&](const std::string& id,const Json& item){
        if (item.at("kind")=="hull") {
            shell_module(w,b,id,item,env.source->at(id),shifts);return;
        }
        const bool imported=env.source->contains(id);
        const auto level=item.at("level").get<std::string>();
        if (imported && !env.edits.contains(id) && !edits.contains(level)) return;
        auto p=segment(w,b,id,item);
        if (imported) {
            auto& ref=env.source->at(id);
            auto i=ref.at("part").get<std::size_t>();
            if (w.parts.at(i).hidden) return;
            if (!env.edits.contains(id)) {
                // A new courtyard may cut through an unchanged interior wall.
                if (!outlines.contains(level)) return;
                const auto& delta=outlines.at(level);
                auto middle=(p.a+p.b)*.5;
                if (delta.after.contains(middle)==delta.before.contains(middle) &&
                    std::ranges::none_of(delta.edges,[&](auto line){return FloorOutline::intersects({p.a,p.b},line);})) return;
            }
            auto old=segment(w,b,id,ref);
            auto band=old.frame();
            band.half.y+=.54;
            linings[i].push_back({band,old.z+.06,old.z+old.height-.001});
            wall_zone(w,band,old.z,old.z+old.height);
            for (auto& first:ref.at("faces")) for (std::size_t j=0;j<12;++j)
                suppressed[i].insert(first.get<std::size_t>()+j);
        }
        if (item.value("visible",true)) partitions.push_back(p);
    });
    for (auto& [i,skip]:suppressed) {
        auto& o=w.scene.objects.at(i);
        auto m=std::make_shared<Mesh>(*o.mesh);
        if (*skip.rbegin()>=m->indices.size()/3) throw std::runtime_error("Référence de panneau incompatible.");
        std::size_t n=0;
        for (std::size_t k=0;k<m->indices.size();++k) if (!skip.contains(k/3)) m->indices[n++]=m->indices[k];
        m->indices.resize(n);
        remember(w,i); ++clips;
        if (n) {
            o.mesh=std::move(m);
            // The same room mesh can also contain appliqués, finish panels
            // and skirtings. Only clear those in the old panel's band.
            for (auto& opening:linings.at(i)) {
                auto rest=std::make_shared<Mesh>();
                if (opening.trim(o,*rest)) o.mesh=std::move(rest);
            }
            if (o.mesh->indices.empty()) w.parts[i].hidden=true;
        }
        else w.parts[i].hidden=true;
    }
}

// Subdivide at the exact contour crossings and aperture jambs. Each remaining
// span has a single support and a single opening state.
void build_panel(Walk& w,const WalkBuilding& b,const LayoutIndex& index,const Partition& p,std::size_t end) {
    auto f=p.frame();
    FrameMesh block(f);
    const auto& item=*p.def;
    const auto total=2*f.half.x;
    ProfileSpace skin(f,p.z,p.height,1.,item);
    const bool profiled=skin.form.active();
    auto foot=[&](double along){return p.a+f.axis*along+f.other()*skin.form.offset(along/total,0);};
    std::vector<double> cuts{0,total};
    for (auto& k:skin.form.spine) if (k.x>0 && k.x<1) cuts.push_back(total*k.x);
    std::ranges::sort(cuts);
    const auto spans=cuts;
    const auto& deckItem=b.items.at(p.level);
    std::optional<FloorOutline> plan;
    if (item.value("follow",true)) {
        if (deckItem.contains("contours")) plan.emplace(deckItem.at("contours"));
        else {
            Footprint d(deckItem);
            Json corners=Json::array();
            for (double i:{-1.,1.}) for (double j:{-1.,1.}) {
                auto q=d.world(i*d.half.x,i*j*d.half.y);
                corners.push_back({q.x,q.y});
            }
            plan.emplace(Json::array({corners}));
        }
        for (auto& ring:plan->rings) {
            auto a=ring.back();
            for (auto c:ring) {
                for (std::size_t j=1;j<spans.size();++j) {
                    auto from=foot(spans[j-1]),stop=foot(spans[j]);
                    if (!FloorOutline::intersects({from,stop},{a,c})) continue;
                    auto d=FloorOutline::cross(stop-from,c-a);
                    if (std::abs(d)>1.e-9) cuts.push_back(std::lerp(spans[j-1],spans[j],
                        std::clamp(FloorOutline::cross(a-from,c-a)/d,0.,1.)));
                }
                a=c;
            }
        }
    }
    auto& result=report["walls"][p.id];
    result={{"a",{p.a.x,p.a.y}},{"b",{p.b.x,p.b.y}},{"z",p.z},{"openings",Json::array()}};
    for (auto& hole:item.at("openings")) {
        auto middle=total*value(hole,"at"),half=.5*value(hole,"width");
        cuts.push_back(middle-half);cuts.push_back(middle+half);
        auto q=p.a+f.axis*middle+f.other()*skin.form.offset(middle/total,value(hole,"sill")/p.height);
        auto info=hole;
        info["center"]={q.x,q.y,p.z+value(hole,"sill")};
        result["openings"].push_back(std::move(info));
    }
    std::ranges::sort(cuts);
    double kept=0;
    for (std::size_t i=1;i<cuts.size();++i) {
        const double width=cuts[i]-cuts[i-1],mid=(cuts[i]+cuts[i-1])*.5,x=mid-f.half.x;
        if (width<.0001) continue;
        auto q=foot(mid);
        auto offset=f.other()*(p.thickness*.5+.002);
        if (plan && !plan->contains(q) && !plan->contains(q+offset) && !plan->contains(q-offset)) continue;
        kept+=width;
        if (p.facade) {
            auto line=foot(cuts[i])-foot(cuts[i-1]);
            Footprint replace(q,{glm::length(line)*.5,std::max(1.5,p.thickness*.5+.2)},glm::normalize(line));
            cut(w,{replace,p.z+.05,p.z+p.height+.001},end,index);
            wall_zone(w,replace,p.z,p.z+p.height);
        }
        const auto d=p.thickness;
        const int paint=p.facade?0:6;
        const auto& holes=item.at("openings");
        auto h=std::ranges::find_if(holes,[&](auto& v){
            return std::abs(total*value(v,"at")-mid)<value(v,"width")*.5;
        });
        if (h==holes.end()) {
            block.box(x,0,p.z,width,d,p.height,paint);
            block.box(x,0,p.z+.04,width,d+.04,.17,1);
            block.box(x,0,p.z+p.height-.16,width,d+.042,.13,1);
            block.box(x,0,p.z+p.height-.22,width,d+.025,.035,p.facade?2:3);
        } else {
            auto sill=value(*h,"sill"),height=value(*h,"height"),top=sill+height;
            bool open=h->at("open").get<bool>();
            block.box(x,0,p.z,width,d,sill,paint);
            block.box(x,0,p.z+top,width,d,p.height-top,paint);
            for (double sign:{-1.,1.}) {
                double edge=total*value(*h,"at")+sign*value(*h,"width")*.5;
                if (std::abs(edge-mid-sign*width*.5)<.00001)
                    block.box(x+sign*(width*.5+.024),0,p.z+sill,.048,d+.085,height,1);
            }
            if (!open) {
                block.box(x,0,p.z+sill,width,d*.65,height,1);
                block.box(x,0,p.z+sill+.49*height,width,d*.7,.05,2);
                block.box(x,0,p.z+sill,.028,d*.72,height,0);
            }
            if (top+.08<=p.height) {
                block.box(x,0,p.z+top,width,d+.08,.08,1);
                block.box(x,0,p.z+top+.02,width*.72,d+.085,.04,open?4:2);
            }
        }
    }
    result["length"]=kept;
    if (profiled) {
        block.mesh=skin.bend(*block.mesh);
        auto& info=report["profiles"][p.id];
        info=skin.info(item);
        info["triangles"]=block.mesh->indices.size()/3;
        for (auto& v:block.mesh->vertices) f.half.y=std::max(f.half.y,std::abs(f.local(XY(v.position)).y));
    }
    if (!block.mesh->indices.empty()) {
        wall_zone(w,f,p.z,p.z+p.height);
        if (b.envelope && b.envelope->profiles) result["part"]=w.parts.size();
        append(w,block);
    }
}
void finish_walls(Walk& w,const WalkBuilding& b,const LayoutIndex& index) {
    const auto end=w.parts.size();
    for (auto& p:partitions) build_panel(w,b,index,p,end);
    auto& grid=w.map;
    for (auto& [z,zones]:wallZones) {
        auto& mask=grid.levels.at(z);
        saved.try_emplace(z,mask);
        grid.invalidate(z);
        // Reproject remaining solids as well as additions. Removing a panel
        // cannot erase a second wall, an object or furniture behind the door.
        Layer layer;
        for (std::size_t i=0;i<w.parts.size();++i) {
            const auto& o=w.scene.objects[i]; const auto& part=w.parts[i];
            if (part.hidden || part.lift>=0 || !o.mesh) continue;
            Point center(o.position+part.center);
            if (!loose.contains(i) && (center.z+part.radius<z-.18 || center.z-part.radius>z+1.98 ||
                std::ranges::none_of(zones,[&](auto& box){return box.contains(XY(center),part.radius+1.2);}))) continue;
            layer.geometry=o.mesh;layer.rotation=object_orientation(o.rotation);layer.size=o.scale;
            layer.offset=o.position;layer.count=o.array_count;layer.step=o.array_step;
            Raster{grid,layer,{}}.apply({},i<end && !part.detail,i<end && !loose.contains(i),z);
        }
        double baseline=z;
        for (auto& [old,now]:heights) if (now==z) baseline=old;
        for (auto& box:zones) box.pixels(grid,.6,[&](int k,XY) {
            if (blocked(layer,k,grid.w,z)) {set(mask,k,false);return;}
            auto x=k%grid.w,y=k/grid.w;
            auto hit=layer.tiles.find({z,x/side,y/side});
            const auto bit=std::uint64_t(1)<<(x%side);
            if (hit==layer.tiles.end() || !(hit->second.support[y%side]&bit)) return;
            if (auto t=index.occupancy.find({baseline,x/side,y/side});t!=index.occupancy.end())
                for (auto& [key,stamp]:t->second) if ((stamp->obstacle[y%side]&bit) &&
                    w.layout->catalogue->at(key).at("kind")=="furniture") return;
            set(mask,k,true);
        });
    }
}
