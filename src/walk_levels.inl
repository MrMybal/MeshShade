// SPDX-License-Identifier: GPL-3.0-or-later
// Included after the physical deck and shaft primitives.
namespace {
struct VerticalFrame {
    using Landing=Walk::Landing;
    using Part=Walk::Part;
    struct Original { std::shared_ptr<const Mesh> mesh; glm::vec3 position; Part part; };
    std::map<std::size_t,Original> originals;
    std::map<double,Mask> saved,prior_masks;
    std::set<std::size_t> loose;
    Layer furniture;
    std::map<double,double> heights;
    std::vector<Walk::Lift> lifts;
    std::vector<Walk::Place> places;
    std::vector<std::string> destinations;
    std::size_t length{};
    Landing start;
    std::shared_ptr<const WalkBuilding> previous;
    Json report;
    std::string goal,deck;
    bool active=false;
    std::set<std::string> modified;
    std::size_t clips=0;
    static double value(const Json& item,const char* k) { return item.at(k).get<double>(); }
    static void set(Mask& m,int k,bool free) {
        auto bit=static_cast<unsigned char>(1u<<(k&7));
        if (free) m[k/8]|=bit; else m[k/8]&=~bit;
    }
    static void remap(Walk::Map& grid,const std::map<double,double>& shift) {
        if (shift.empty()) return;
        std::map<double,Mask> output;
        for (auto& [z,m]:grid.levels) {
            grid.invalidate(z);
            output[shift.contains(z)?shift.at(z):z]=std::move(m);
        }
        grid.levels=std::move(output);
    }
    void detach(Walk& w) {
        goal.clear(); deck.clear(); modified.clear();
        loose.clear(); furniture.tiles.clear();
        if (previous) for (auto& [id,v]:previous->items.items())
            if (v.at("type")=="level" && previous->z(id)==w.here.z) deck=id;
        if (!active) return;
        if (w.target>=int(places.size())) goal=destinations.at(w.target-places.size());
        for (auto& [index,savedPart]:originals) {
            auto& o=w.scene.objects.at(index);
            o.mesh=savedPart.mesh; o.position=savedPart.position; w.parts[index]=savedPart.part;
        }
        originals.clear();
        w.scene.objects.erase(w.scene.objects.begin()+length,w.scene.objects.begin()+w.parts.size());
        w.parts.resize(length);
        for (auto& [z,m]:saved) {
            w.map.invalidate(z);
            prior_masks[z]=std::move(w.map.levels.at(z));
            if (m.empty()) w.map.levels.erase(z);
            else w.map.levels[z]=std::move(m);
        }
        saved.clear();
        std::map<double,double> inverse;
        for (auto [old,now]:heights) inverse[now]=old;
        remap(w.map,inverse); heights.clear();
        w.lifts=std::move(lifts); w.places=std::move(places); w.start=start;
        destinations.clear(); active=false;
    }
    void remember(Walk& w,std::size_t i) {
        auto& o=w.scene.objects[i];
        if (i<length) originals.try_emplace(i,Original{o.mesh,o.position,w.parts[i]});
    }
    // Insert before the sky and the navigation markings, which remain last.
    void append(Walk& w,FrameMesh& block,int car=-1,double z=0) {
        Object o; o.id=w.parts.size()+1; o.mesh=block.mesh;
        Bounds bounds(*o.mesh);
        w.scene.objects.insert(w.scene.objects.begin()+w.parts.size(),std::move(o));
        w.parts.push_back({(bounds.lo+bounds.hi)*.5f,glm::length(bounds.hi-bounds.lo)*.5f,car,float(z),false});
    }
    void cut(Walk& w,const Opening& opening,std::size_t count,const LayoutIndex& index) {
        const auto& f=opening.frame;
        for (std::size_t i=0;i<count;++i) {
            auto& o=w.scene.objects[i];
            const auto& part=w.parts[i];
            if (!o.mesh || part.hidden || part.lift>=0 || part.detail || loose.contains(i)) continue;
            if (auto owner=index.owners.find(i);owner!=index.owners.end() &&
                w.layout->catalogue->at(owner->second).at("kind")!="interior") continue;
            auto p=Point(o.position+part.center);
            if (p.z+part.radius<opening.bottom || p.z-part.radius>opening.top ||
                !f.contains(XY(p),part.radius)) continue;
            auto mesh=std::make_shared<Mesh>();
            if (!opening.trim(o,*mesh)) continue;
            remember(w,i); ++clips;
            if (mesh->indices.empty()) w.parts[i].hidden=true;
            else o.mesh=std::move(mesh);
        }
    }
    double warp(double z) const {
        if (heights.empty()) return z;
        auto after=heights.lower_bound(z);
        if (after==heights.end()) return z+heights.rbegin()->second-heights.rbegin()->first;
        // A landing must reuse the exact key of its navigation mask. Even one
        // rounding step on a decimal datum can turn it into a different key.
        if (after->first==z) return after->second;
        if (after==heights.begin()) return z+(after->second-after->first);
        const auto before=std::prev(after);
        // Keep the slab faces together and stretch only the clearance between them.
        const auto t=std::clamp((z-before->first-.12)/(after->first-before->first-.24),0.,1.);
        return z+std::lerp(before->second-before->first,after->second-after->first,t);
    }
    void shift_levels(Walk& w,const WalkBuilding& b,const LayoutIndex& index) {
        bool moved=false;
        for (auto& [id,v]:b.source.items()) if (v.at("type")=="level") {
            auto a=value(v,"z");
            heights[a]=b.z(id); moved|=b.z(id)!=a;
        }
        if (!moved) { heights.clear(); return; }
        remap(w.map,heights);
        w.start.z=warp(w.start.z);
        for (auto& p:w.places) p.at.z=warp(p.at.z);
        for (auto& l:w.lifts) {
            l.rest=warp(l.rest);
            for (auto& stop:l.stops) stop.z=warp(stop.z);
        }
        for (std::size_t i=0;i<length;++i) {
            auto& o=w.scene.objects[i];
            auto& part=w.parts[i];
            if (part.lift>=0) {
                remember(w,i);
                part.base+=float(w.lifts[part.lift].rest-lifts[part.lift].rest);
                continue;
            }
            const auto pivot=double(o.position.z);
            const auto owner=index.owners.find(i);
            if (owner!=index.owners.end() && w.layout->catalogue->at(owner->second).at("kind")!="interior") {
                remember(w,i);
                o.position.z=float(warp(pivot));
                continue;
            }
            if (!o.mesh) continue;
            std::shared_ptr<Mesh> mesh;
            for (std::size_t j=0;j<o.mesh->vertices.size();++j) {
                auto p=o.mesh->vertices[j].position;
                const double z=pivot+double(p.z)*o.scale.z;
                double change=warp(z)-z;
                if (std::abs(change)<1.e-6) continue;
                if (!mesh) mesh=std::make_shared<Mesh>(*o.mesh);
                mesh->vertices[j].position.z+=float(change/o.scale.z);
            }
            if (mesh) {
                remember(w,i);
                o.mesh=std::move(mesh);
                Bounds box(*o.mesh);
                part.center=object_orientation(o.rotation)*(o.scale*((box.lo+box.hi)*.5f));
                part.radius=glm::length(o.scale*(box.hi-box.lo))*.5f;
            }
        }
    }
    static bool blocked(const Layer& layer,int k,int w,double z) {
        auto t=layer.tiles.find({z,(k%w)/side,(k/w)/side});
        return t!=layer.tiles.end() && (t->second.obstacle[(k/w)%side]&(std::uint64_t(1)<<(k%side)));
    }
    void add_deck(Walk& w,const std::string& id,const Json& item) {
        auto z=value(item,"z");
        Footprint f(item);
        auto& mask=w.map.levels[z];
        mask.resize(w.map.w*w.map.h/8);
        saved[z]={};
        // Only project objects that can meet the new floor. The clipping and
        // obstacle checks do not infer empty space from the old navigation maps.
        Layer layer;
        for (std::size_t j=0;j<length;++j) {
            auto& o=w.scene.objects[j];
            auto& p=w.parts[j];
            if (!o.mesh || p.hidden || p.lift>=0) continue;
            auto centre=Point(o.position+p.center);
            if (centre.z+p.radius<z || centre.z-p.radius>z+1.98 || !f.contains(XY(centre),p.radius+.5)) continue;
            layer.geometry=o.mesh; layer.rotation=object_orientation(o.rotation); layer.size=o.scale;
            layer.offset=o.position; layer.count=o.array_count; layer.step=o.array_step;
            if (loose.contains(j) || p.detail) {
                furniture.geometry=o.mesh; furniture.rotation=layer.rotation; furniture.size=o.scale;
                furniture.offset=o.position; furniture.count=o.array_count; furniture.step=o.array_step;
                Raster{w.map,furniture,{}}.apply({},false,p.detail,z);
            } else Raster{w.map,layer,{}}.apply({},false,true,z);
        }
        f.pixels(w.map,-.5,[&](int k,XY){set(mask,k,!blocked(layer,k,w.map.w,z) && !blocked(furniture,k,w.map.w,z));});
        FrameMesh slab(f); slab.deck(z,value(item,"thickness")); append(w,slab);
        destinations.push_back(id);
        w.places.push_back({{f.world(-f.half.x*.62,0),z,"added/"+id},item.at("name"),"Extensions","Niveau",std::atan2(f.axis.y,f.axis.x),true});
    }
    static std::string region(Walk& w,const WalkBuilding& b,const std::string& id,XY point) {
        if (!b.source.contains(id)) return "added/"+id;
        std::string best;
        double distance=1e20;
        for (auto& p:w.places) if (p.at.z==b.z(id) && p.active) {
            double d=glm::distance(p.at.xy,point);
            if (d<distance) { distance=d; best=p.at.region; }
        }
        for (auto& car:w.lifts) for (auto& stop:car.stops) if (stop.z==b.z(id)) {
            double d=glm::distance(stop.xy,point);
            if (d<distance) { distance=d; best=stop.region; }
        }
        return best.empty()?"landing/"+id:best;
    }
    std::map<std::string,FloorChange> outlines;
    void reshape(Walk& w,const WalkBuilding& b,const std::string& id,const LayoutIndex& index,
                 const std::map<std::uint64_t,Layer>& objects,const std::map<double,Mask>& fixed) {
        const auto& original=b.source.at(id);
        const auto& now=b.items.at(id);
        if (!original.contains("contours") || now.at("contours")==original.at("contours")) return;
        auto& delta=outlines.try_emplace(id,original.at("contours"),now.at("contours")).first->second;
        auto& grid=w.map;
        const double z=b.z(id),old=value(original,"z");
        auto& mask=grid.levels.at(z);
        saved.try_emplace(z,mask);
        // Keep walls, furnishings and project obstacles independent of new support.
        const auto solid=fixed.find(old);
        auto free=[&](int k) {
            if (solid!=fixed.end() && (solid->second[k/8]&(1<<(k%8)))) return false;
            const auto x=k%grid.w,y=k/grid.w;
            const Tile tile{old,x/side,y/side};
            auto at=index.occupancy.find(tile);
            if (at!=index.occupancy.end()) for (auto& [_,stamp]:at->second)
                if (stamp->obstacle[y%side]&(std::uint64_t(1)<<(x%side))) return false;
            for (auto& [_,layer]:objects) if (blocked(layer,k,grid.w,old)) return false;
            return true;
        };
        FrameMesh slab(Footprint({0,0},{1,1},{1,0}));
        for (auto& strip:delta.strips) {
            if (strip.fill) strip.surface(*slab.mesh,z);
            else {
                auto volume=strip.volume(z);
                auto it=grid.levels.find(z);
                volume.bottom=it==grid.levels.begin()?z-1.01:std::max(z-1.01,std::prev(it)->first+.04);
                cut(w,volume,length,index);
            }
            strip.pixels(grid,[&](int k){set(mask,k,strip.fill && free(k));});
        }
        delta.trim_edges(slab,z,[&](const Footprint& border){
            border.pixels(grid,.3,[&](int k,XY){set(mask,k,false);});
        });
        if (!slab.mesh->indices.empty()) append(w,slab);
        grid.invalidate(z);
        report["contours"].push_back({{"level",id},{"z",z},{"rings",delta.after.rings.size()},
            {"added_m2",delta.add},{"removed_m2",delta.remove}});
    }
    // Access at a landing requires an intact support perimeter. Keep the
    // service schedule, so restoring the contour can reopen the stop.
    bool missing_floor(const std::string& key,const Footprint& f) const {
        auto it=outlines.find(key);
        if (it==outlines.end()) return false;
        const auto& change=it->second;
        if (!change.after.contains(f.center)) return true;
        for (auto& edge:change.edges) {
            const auto a=f.local(edge.a),d=f.local(edge.b)-a;
            double low=0,high=1;
            for (int j=0;j<2;++j) {
                // A perimeter rail can meet the frame of a narrow original
                // landing. The usable platform is inset by one grid cell.
                const auto radius=f.half[j]-.25;
                if (std::abs(d[j])<1e-10) { if (std::abs(a[j])>radius) high=-1; }
                else {
                    double u=(-radius-a[j])/d[j],v=(radius-a[j])/d[j];
                    low=std::max(low,std::min(u,v)); high=std::min(high,std::max(u,v));
                }
            }
            if (low<=high) return true;
        }
        return false;
    }
    // Restore only the part of an old shaft plug that still belongs to the floor.
    void plug_floor(Walk& w,const std::string& key,FrameMesh& plug,double z,Mask& mask) {
        const auto it=outlines.find(key);
        plug.f.pixels(w.map,0,[&](int k,XY){
            if (it==outlines.end() || it->second.after.contains(w.map.center(k))) set(mask,k,true);
        });
        if (it!=outlines.end()) for (auto& strip:it->second.strips) if (!strip.fill) {
            Object o; o.mesh=plug.mesh;
            auto next=std::make_shared<Mesh>();
            if (strip.volume(z).trim(o,*next)) plug.mesh=std::move(next);
        }
        if (!plug.mesh->indices.empty()) append(w,plug);
    }
    // A bridge can join two formerly independent regions. Give every landing
    // and destination in the connected component the same routing identity.
    void connect(Walk& w,double z) const {
        auto& grid=w.map;
        auto remaining=grid.levels.at(z);
        std::vector<Landing*> nodes;
        auto add=[&](Landing& p){if (p.z==z && grid.open(grid.cell(p.xy),z)) nodes.push_back(&p);};
        add(w.start);
        for (auto& lift:w.lifts) for (auto& stop:lift.stops) add(stop);
        for (auto& place:w.places) add(place.at);
        add(w.here);
        std::vector<int> queue;
        for (std::size_t n=0;n<nodes.size();++n) {
            auto* p=nodes[n];
            if (!p) continue;
            const auto push=[&](int k){
                if (k<0 || k>=grid.w*grid.h || !(remaining[k/8]&(1<<(k%8)))) return;
                set(remaining,k,false);
                queue.push_back(k);
            };
            queue.clear(); push(grid.cell(p->xy));
            for (std::size_t j=0;j<queue.size();++j) {
                const auto k=queue[j];
                if (k%grid.w) push(k-1);
                if (k%grid.w+1<grid.w) push(k+1);
                push(k+grid.w); push(k-grid.w);
            }
            for (auto& node:nodes) if (node) {
                auto k=grid.cell(node->xy);
                if (!(remaining[k/8]&(1<<(k%8)))) {
                    node->region=p->region;
                    node=nullptr;
                }
            }
        }
    }
    void install(Walk& w,const LayoutIndex& index,const std::map<std::uint64_t,Layer>& objects,
                 const WalkBuilding& b,std::size_t slabs,const std::string& id,const Json& item) {
        const auto order=b.ordered(item);
        const double low=b.z(order.front()),high=b.z(order.back());
        const auto bottom=low-std::max(.4,b.items.at(order.front()).value("thickness",.4))-.01;
        const bool imported=b.source.contains(id);
        const int car=imported?w.parts[index.items.at(id).indices.front()].lift:int(w.lifts.size());
        const auto& src=imported?b.source.at(id):item;
        const bool moved=imported && std::ranges::any_of(std::array{"x","y","yaw","width","depth"},[&](auto k){return src.at(k)!=item.at(k);});
        const bool physical=!imported || moved || src.at("levels")!=item.at("levels");
        Footprint f(item);
        auto& grid=w.map;
        auto floor=[&](double z)->Mask& {
            auto& m=grid.levels.at(z);
            if (!saved.contains(z)) saved.emplace(z,m);
            grid.invalidate(z);
            return m;
        };
        Walk::Lift lift{item.at("name"),imported?w.lifts.at(car).zone:"Extensions",{},low};
        lift.speed=value(item,"speed"); lift.enabled=item.at("enabled").get<bool>();
        std::vector<double> open;
        for (auto& key:order) {
            double z=b.z(key);
            if (WalkBuilding::has(item.at("closed"),key)) lift.closed.insert(z);
            if ((physical || outlines.contains(key) || touches_wall(z,f)) && lift.serves(z)) {
                bool access=false;
                f.pixels(grid,1.1,[&](int cell,XY d) {
                    if ((d.x>f.half.x+.31 || d.y>f.half.y+.31) && grid.open(cell,z)) access=true;
                });
                if (!access || missing_floor(key,f)) {
                    lift.closed.insert(z);
                    report["isolated"].push_back({{"shaft",id},{"level",key}});
                }
            }
            if (lift.serves(z)) open.push_back(z);
            auto at=Landing{f.center,z,region(w,b,key,f.center)};
            if (imported && !moved) for (auto& old:w.lifts[car].stops) if (old.z==z) at=old;
            lift.stops.push_back(at);
        }
        if (imported) {
            if (!physical) lift.rest=w.lifts[car].rest;
            w.lifts[car]=lift;
        } else w.lifts.push_back(lift);
        const auto closure=[&](double z){
            return std::ranges::find(open,z)==open.end();
        };
        if (physical && imported) {
            for (auto i:index.items.at(id).indices) {
                remember(w,i); w.parts[i].hidden=true;
            }
            const auto prior=b.ordered(src);
            Footprint old(src);
            if (moved) {
                old.half+=.32;
                cut(w,{old,b.z(prior.front())-.42,b.z(prior.back())+3.1},length,index);
            }
            for (auto& k:prior) if (moved || b.z(k)<low || b.z(k)>high) {
                const auto z=b.z(k);
                auto& mask=floor(z);
                FrameMesh plug(old);
                plug.box(0,0,z-.28,old.half.x*2,old.half.y*2,.28,6);
                plug_floor(w,k,plug,z,mask);
            }
        }
        if (physical) {
            auto aperture=f;
            if (imported && !moved) aperture.half+=.16;
            cut(w,{aperture,bottom,high+3.01},w.parts.size(),index);
            FrameMesh frame(f); frame.shaft(low,high,open); append(w,frame);
            // The camera places the platform at base + (altitude - rest).
            // Keep its mesh local, including when the first landing is above ground.
            FrameMesh cabin(f); cabin.cabin(0); append(w,cabin,car,low);
        } else if (slabs>length) {
            // A new intermediate slab must be cut even when the existing
            // shaft and all its old landings are untouched.
            for (std::size_t i=length;i<slabs;++i) {
                auto& o=w.scene.objects[i]; auto mesh=std::make_shared<Mesh>();
                if (Opening{f,bottom,high+3.01}.trim(o,*mesh)) {
                    ++clips;
                    if (mesh->indices.empty()) w.parts[i].hidden=true;
                    else o.mesh=std::move(mesh);
                }
            }
        }
        for (auto& [k,deckItem]:b.items.items()) if (deckItem.at("type")=="level") {
            const double z=b.z(k);
            if (z<low || z>high) continue;
            const bool served=WalkBuilding::has(item.at("levels"),k);
            const bool shut=closure(z);
            bool touched=touches_wall(z,f);
            if (auto it=outlines.find(k);it!=outlines.end()) {
                for (auto& strip:it->second.strips)
                    if (strip.volume(z).frame.contains(f.center,glm::length(f.half)+.35)) { touched=true; break; }
            }
            if (!physical && b.source.contains(k) && (!served || !shut) && !touched) continue;
            if (!b.source.contains(k)) {
                Footprint outline(deckItem);
                bool touches=false;
                f.pixels(grid,0,[&](int cell,XY){touches|=outline.contains(grid.center(cell));});
                if (!touches) continue;
            }
            auto& mask=floor(z);
            const double sourceZ=b.source.contains(k)?value(b.source.at(k),"z"):z;
            if (!physical && shut) {
                FrameMesh gate(f);
                if (served && !missing_floor(k,f)) gate.box(0,0,z,2*f.half.x,2*f.half.y,2.52,1);
                else for (double s:{-1.,1.}) {
                    gate.box(s*(f.half.x-.05),0,z,.1,2*f.half.y,2.7,0);
                    gate.box(0,s*(f.half.y-.05),z,2*f.half.x,.1,2.7,0);
                }
                append(w,gate);
            }
            int cells=0;
            f.pixels(grid,.28,[&](int cell,XY d) {
                bool free=!shut && !(d.x>f.half.x-.51 && d.y>f.half.y-.51) && !blocked(furniture,cell,grid.w,z);
                // Keep independently placed furniture and modelling obstacles.
                if (free) {
                    const Tile tile{sourceZ,(cell%grid.w)/side,(cell/grid.w)/side};
                    if (auto t=index.occupancy.find(tile);t!=index.occupancy.end()) for (auto& [key,stamp]:t->second) {
                        if (w.layout->catalogue->at(key).at("kind")=="furniture" &&
                            (stamp->obstacle[(cell/grid.w)%side]&(std::uint64_t(1)<<(cell%side)))) { free=false; break; }
                    }
                    for (auto& [_,layer]:objects) if (layer.name.starts_with("#") && blocked(layer,cell,grid.w,sourceZ)) {
                        free=false; break;
                    }
                }
                set(mask,cell,free); ++cells;
            });
            report["openings"].push_back({{"shaft",id},{"level",k},{"z",z},{"served",served},{"open",!shut},
                                           {"cells",cells},{"area",4*f.half.x*f.half.y}});
        }
    }

#include "walk_wall_sync.inl"
#include "walk_seal_sync.inl"

    void rebuild(Walk& w,const LayoutIndex& index,const std::map<std::uint64_t,Layer>& objects,
                 const std::map<double,Mask>& fixed,
                 std::set<double>& affected,std::vector<std::string>& changed,bool& network,bool& goal_changed,
                 std::size_t& changed_cells) {
        if (!w.layout || !w.layout->building) return;
        auto current=w.layout->building;
        auto& b=*current;
        auto edits=b.edits();
        bool contoursOnly=!network;
        if (previous && previous!=current) {
            auto delta=[&](auto& a,auto& other) {
                for (auto& [id,v]:a.items.items()) if (!other.items.contains(id) || v!=other.items.at(id)) modified.insert(id);
            };
            delta(*previous,b); delta(b,*previous);
            for (auto& id:modified) {
                changed.push_back(id);
                bool infrastructure=true;
                if (previous->items.contains(id) && b.items.contains(id)) {
                    auto a=previous->items.at(id),c=b.items.at(id);
                    a.erase("speed"); c.erase("speed");
                    infrastructure=a!=c;
                }
                if (!infrastructure) continue;
                contoursOnly&=b.items.contains(id) && b.items.at(id).contains("contours")
                    && previous->z(id)==b.z(id);
                if (b.source.contains(id) && b.source.at(id).at("type")=="shaft") {
                    const auto car=w.parts.at(index.items.at(id).indices.front()).lift;
                    auto connected=[&](const Landing& p){return lifts_region(w.lifts.at(car),p);};
                    network|=w.blocked || w.leg.lift==car || w.ride.lift==car || connected(w.here) ||
                        std::ranges::any_of(w.future,[&](auto& s){return s.transfer.lift==car || connected(s.from);});
                } else network=true;
                if (previous->items.contains(id) && previous->items.at(id).at("type")=="level") affected.insert(previous->z(id));
                if (b.items.contains(id) && b.items.at(id).at("type")=="level") affected.insert(b.z(id));
            }
        }
        if (previous && previous!=current && !deck.empty()) {
            if (b.items.contains(deck)) {
                if (w.here.z!=b.z(deck)) {
                    w.here.z=b.z(deck); w.altitude=w.here.z; goal_changed=true;
                }
            } else {
                w.here=w.start; w.altitude=w.here.z; goal_changed=true;
            }
        }
        if (w.ride.lift>=0 && network && !contoursOnly) {
            w.ride={}; w.altitude=w.here.z; w.future.clear();
        }
        const bool loading=!previous;
        if (previous && previous->envelope && b.envelope && previous->envelope!=b.envelope) {
            auto compare=[&](auto& before,auto& after) {
                for (auto& [id,v]:before.items()) if (!after.contains(id) || v!=after.at(id))
                    if (modified.insert(id).second) changed.push_back(id);
            };
            compare(previous->envelope->edits,b.envelope->edits);
            compare(b.envelope->edits,previous->envelope->edits);
        }
        std::set<double> wallLevels;
        auto lined=barrier.decks;
        for (auto& [z,_]:wallZones) wallLevels.insert(z);
        wallZones.clear(); partitions.clear();
        previous=current;
        const auto walls=b.envelope ? b.envelope->edits.size() : 0;
        active=!edits.empty() || walls || (b.envelope && b.envelope->seal);
        report={{"openings",Json::array()},{"isolated",Json::array()},{"edits",edits.size()}};
        if (b.envelope) {
            report["wall_edits"]=walls; report["walls"]=Json::object(); report["modules"]=Json::object();
        }
        std::set<std::string> changed_outline;
        for (auto& [id,_]:outlines) changed_outline.insert(id);
        outlines.clear();
        report["contours"]=Json::array();
        clips=0;
        if (active) {
            length=w.parts.size(); lifts=w.lifts; places=w.places; start=w.start;
            std::size_t pos=length-objects.size();
            for (auto& [_,layer]:objects) {
                if (layer.name.starts_with("#")) loose.insert(pos);
                ++pos;
            }
            if (std::ranges::find(w.zones,"Extensions")==w.zones.end()) w.zones.push_back("Extensions");
            if (std::ranges::find(w.kinds,"Niveau")==w.kinds.end()) w.kinds.push_back("Niveau");
            shift_levels(w,b,index);
            if (b.envelope) {
                for (auto& [id,item]:edits.items()) if (item.contains("contours") && item.at("contours")!=b.source.at(id).at("contours"))
                    outlines.try_emplace(id,b.source.at(id).at("contours"),item.at("contours"));
                prepare_walls(w,b,edits);
            }
            if (loading) { w.here=w.start; w.altitude=w.start.z; }
            for (auto& [id,item]:edits.items()) if (item.contains("contours"))
                reshape(w,b,id,index,objects,fixed);
            for (auto& [id,item]:edits.items()) if (item.at("type")=="level" && !b.source.contains(id))
                add_deck(w,id,item);
            finish_walls(w,b,index);
            const auto slabs=w.parts.size();
            for (auto& [id,item]:b.items.items()) if (item.at("type")=="shaft" && (edits.contains(id) || slabs>length || !outlines.empty() || !wallZones.empty()))
                install(w,index,objects,b,slabs,id,item);
            if (b.envelope && b.envelope->seal) {
                line_hull(w,b,edits);
                lined.insert(barrier.decks.begin(),barrier.decks.end());
            }
            for (std::size_t i=length;i<w.scene.objects.size();++i) w.scene.objects[i].id=i+1;
            for (std::size_t i=places.size();i<w.places.size();++i) {
                auto& p=w.places[i];
                auto& item=b.items.at(destinations[i-places.size()]);
                Footprint f(item);
                auto inside=[&](XY xy) {
                    return w.map.open(w.map.cell(xy),p.at.z) &&
                        !std::ranges::any_of(w.lifts,[&](const auto& lift){
                            return std::ranges::any_of(lift.stops,[&](auto& stop){
                                return stop.z==p.at.z && glm::distance(stop.xy,xy)<2.5;
                            });
                        });
                };
                if (!inside(p.at.xy)) {
                    p.active=false;
                    for (double x:{-.65,.65,0.}) for (double y:{-.65,.65,0.}) {
                        auto xy=f.world(f.half.x*x,f.half.y*y);
                        if (!p.active && inside(xy)) {p.active=true; p.at.xy=xy;}
                    }
                }
            }
        }
        for (auto& [id,_]:outlines) changed_outline.insert(id);
        for (auto& id:changed_outline) {
            if (outlines.contains(id)) connect(w,b.z(id));
            else if (w.here.z==b.z(id)) w.here.region=region(w,b,id,w.here.xy);
        }
        for (auto& [z,_]:wallZones) {
            wallLevels.insert(z);
            if (std::ranges::none_of(outlines,[&](auto& it){return b.z(it.first)==z;})) connect(w,z);
        }
        if (wallLevels.contains(w.here.z) && !wallZones.contains(w.here.z) && !deck.empty() && b.items.contains(deck) && !outlines.contains(deck))
            w.here.region=region(w,b,deck,w.here.xy);
        if (w.ride.lift>=0 && contoursOnly && (!changed_outline.empty() || !wallLevels.empty())) {
            const auto& car=w.lifts.at(w.ride.lift);
            const auto& to=car.stops.at(w.ride.stop);
            if (!car.serves(w.here.z) || !car.serves(to.z) || !w.map.open(w.map.cell(to.xy),to.z)) {
                w.ride={}; w.altitude=w.here.z; w.future.clear(); goal_changed=true;
            }
        }
        // Compare the actual old and new deck masks, not the temporarily
        // restored source. This includes furniture moved on to an added deck.
        std::set<double> touched;
        for (auto& [z,m]:prior_masks) touched.insert(z);
        for (auto& [z,m]:saved) touched.insert(z);
        const Mask empty;
        for (double z:touched) {
            const auto& before=prior_masks.contains(z)?prior_masks.at(z):saved.at(z);
            const auto& after=w.map.levels.contains(z)?w.map.levels.at(z):empty;
            if (before==after) continue;
            affected.insert(z);
            for (std::size_t i=0;i<std::max(before.size(),after.size());i+=8) {
                std::uint64_t a=0,c=0;
                if (!before.empty()) std::memcpy(&a,before.data()+i,8);
                if (!after.empty()) std::memcpy(&c,after.data()+i,8);
                changed_cells+=std::popcount(a^c);
            }
            const bool added=std::ranges::any_of(destinations,[&](auto& id){return b.z(id)==z;});
            if ((added || wallLevels.contains(z) || lined.contains(z)) && w.target>=0 && (w.blocked || w.here.z==z ||
                std::ranges::any_of(w.future,[&](auto& step){return step.from.z==z;}))) goal_changed=true;
        }
        prior_masks.clear();
        if (!goal.empty()) {
            auto it=std::ranges::find(destinations,goal);
            if (it==destinations.end()) {
                w.cancel(); w.status="Le niveau de destination a été supprimé.";
            } else w.target=int(places.size()+(it-destinations.begin()));
        }
        if (network && w.target>=0) goal_changed=true;
        report["clipped_parts"]=clips; report["levels"]=w.map.levels.size();
        report["shafts"]=w.lifts.size(); report["destinations"]=w.places.size();
        int n=0;
        for (auto& lift:w.lifts) n+=int(lift.stops.size());
        report["stops"]=n;
    }
    static bool lifts_region(const Walk::Lift& l,const Landing& p) {
        return std::ranges::any_of(l.stops,[&](auto& stop){return stop.region==p.region;});
    }
};
} // namespace
