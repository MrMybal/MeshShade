// SPDX-License-Identifier: GPL-3.0-or-later
// Included after the walk tile rasterizer, in namespace meshshade.
namespace {
struct Bounds {
    glm::vec3 lo{1e10f},hi{-1e10f};
    explicit Bounds(const Mesh& mesh) {
        for (auto& v:mesh.vertices) {
            lo=glm::min(lo,v.position);
            hi=glm::max(hi,v.position);
        }
    }
};

struct Fitting {
    std::vector<std::size_t> indices;
    std::vector<std::size_t> destinations;
    Layer footprint;
};
struct LayoutIndex {
    std::map<std::string,Fitting> items;
    std::map<Tile,std::map<std::string,const Stamp*>> occupancy;
    std::map<const Mesh*,Bounds> bounds;
    std::vector<Walk::Lift> original;
    std::vector<Walk::Place> places;
    std::size_t anchor_count{};
    std::map<std::size_t,std::string> owners;
    void read(const Json& refs) {
        if (!refs.is_object() || refs.size()>32768) throw std::runtime_error("Invalid layout");
        for (auto& [id,indices]:refs.items()) {
            if (!indices.is_array() || indices.empty()) throw std::runtime_error("Missing layout part");
            auto& target=items[id].indices;
            for (auto& value:indices) {
                auto i=value.get<std::size_t>();
                if (!owners.emplace(i,id).second) throw std::runtime_error("Duplicate layout part");
                target.push_back(i);
            }
        }
    }

    // One collision stamp per placement, regardless of how many material passes it has.
    void update(Walk& w,const std::shared_ptr<const WalkLayout>& next,
                std::set<Tile>& dirty,std::vector<std::string>& changed,bool& network,bool& goal_changed) {
        if (items.empty() && !next) return;
        if (!next || next->catalogue->size()!=items.size())
            throw std::runtime_error("Catalogue d'aménagement incompatible avec la visite.");
        if (w.layout==next) return;
        const bool initial=!w.layout;
        if (initial) { original=w.lifts; places=w.places; }
        const auto& base=*next->catalogue;
        std::set<std::string> pending;
        if (initial || w.layout->catalogue!=next->catalogue) {
            for (auto& [key,entry]:items) pending.insert(key);
        } else {
            auto diff=[&](const Json& a,const Json& b) {
                for (auto& [id,value]:a.items()) if (!b.contains(id) || b.at(id)!=value) pending.insert(id);
            };
            diff(w.layout->changes,next->changes);
            diff(next->changes,w.layout->changes);
        }
        for (auto& id:pending) {
            auto& entry=items.at(id);
            auto& layer=entry.footprint;
            const auto& src=base.at(id);
            auto item=next->inspect(id);
            const auto& type=src.at("kind");
            const glm::vec3 size(item.value("sx",1.f),item.value("sy",1.f),item.value("sz",1.f));
            const glm::vec3 pivot(item.at("x").get<float>(),item.at("y").get<float>(),item.at("z").get<float>());
            const float yaw=item.at("yaw").get<float>(), delta=yaw-src.at("yaw").get<float>();
            const auto orient=object_orientation({0,0,yaw});
            for (auto k:entry.destinations) {
                auto& dest=w.places.at(k);
                dest=places.at(k);
                dest.active=item.value("visible",true);
                if (int(k)==w.target) goal_changed=true;
                if (!next->changes.contains(id)) continue;
                // Use the original local coordinate on every revision. Never
                // accumulate drift across moves, undo, or project reloads.
                const Point center(src.at("x").get<double>(),src.at("y").get<double>(),src.at("z").get<double>());
                auto rel=Point(dest.at.xy,dest.at.z)-center;
                rel=glm::conjugate(glm::dquat(object_orientation({0,0,yaw-delta})))*rel;
                const auto p=Point(pivot)+glm::dquat(orient)*(Point(size)*rel);
                dest.at.xy=XY(p);
                dest.yaw+=glm::radians(double(delta));
                if (std::abs(p.z-dest.at.z)>.27) {
                    // Snap to an existing deck only when the floor actually reaches it.
                    double best=1e20;
                    for (auto& lift:original) for (auto& at:lift.stops) if (std::abs(at.z-p.z)<=.27) {
                        auto distance=glm::distance(at.xy,dest.at.xy);
                        if (distance<best) { best=distance; dest.at.z=at.z; dest.at.region=at.region; }
                    }
                    if (best==1e20) dest.active=false;
                }
            }
            const int car=w.parts.at(entry.indices.front()).lift;
            if ((car>=0)!=(type=="lift")) throw std::runtime_error("Invalid lift binding");
            if (car>=0) {
                auto& lift=w.lifts.at(car);
                const auto& model=original.at(car);
                const auto& stops=src.at("stops");
                if (stops.size()!=model.stops.size()) throw std::runtime_error("Invalid lift schedule");
                lift.speed=item.value("speed",1.);
                if (!initial) {
                    auto prev=w.layout->inspect(id);
                    prev.erase("speed");
                    item.erase("speed");
                    if (prev==item) {
                        changed.push_back(id);
                        continue;
                    }
                    const auto closed=item.value("closed",std::set<double>{});
                    const bool moved=std::ranges::any_of(std::array{"x","y","yaw","sx","sy"},[&](const char* name){
                        return prev.value(name,1.)!=item.value(name,1.);
                    });
                    if (w.ride.lift==car && (moved || !item.value("enabled",true) ||
                        closed.contains(lift.stops[w.ride.stop].z) || closed.contains(w.here.z))) {
                        // Never teleport the rider into a moved or closed shaft.
                        w.ride={}; w.altitude=w.here.z; w.future.clear();
                    }
                    const bool used=w.leg.lift==car || std::ranges::any_of(w.future,[&](auto& step) {
                        return step.transfer.lift==car;
                    });
                    // Reconsider an alternative only if it can serve a current
                    // section. Other arms keep their existing guidance.
                    const auto connects=[&](auto& at) {
                        return std::ranges::any_of(model.stops,[&](auto& stop){return stop.region==at.region;});
                    };
                    const bool relevant=connects(w.here) || std::ranges::any_of(w.future,[&](auto& s){return connects(s.from);});
                    const bool reopened=std::ranges::any_of(lift.closed,[&](double z){return !closed.contains(z);});
                    network|=used || w.blocked || (relevant && (moved || !lift.enabled || reopened));
                }
                lift.enabled=item.value("enabled",true);
                lift.closed=item.value("closed",std::set<double>{});
                for (std::size_t j=0;j<lift.stops.size();++j) {
                    if (stops.at(j)!=model.stops[j].z) throw std::runtime_error("Unknown lift stop");
                    lift.stops[j].xy=model.stops[j].xy+XY(item.at("x").get<double>()-src.at("x").get<double>(),
                                                        item.at("y").get<double>()-src.at("y").get<double>());
                }
            }
            if (!initial) changed.push_back(id);
            for (auto& [tile,bits]:layer.tiles) {
                dirty.insert(tile);
                auto it=occupancy.find(tile);
                it->second.erase(id);
                if (it->second.empty()) occupancy.erase(it);
            }
            layer.tiles.clear();
            layer.count=1;
            layer.size=size;
            Raster raster{w.map,layer,{}};
            for (const auto i:entry.indices) {
                auto& part=w.parts.at(i);
                auto& o=w.scene.objects.at(i);
                if (part.lift!=car) throw std::runtime_error("Inconsistent layout part");
                auto& b=bounds.try_emplace(o.mesh.get(),*o.mesh).first->second;
                // Platform and cabin share a shaft pivot and local axes.
                const bool platform=car>=0 && i==entry.indices.back();
                o.rotation.z=yaw;
                o.scale=size;
                o.position=pivot;
                if (car>=0) o.position.z=part.base;
                layer.offset=o.position;
                layer.rotation=object_orientation(o.rotation);
                part.center=layer.rotation*((b.lo+b.hi)*.5f*size);
                part.radius=glm::length((b.hi-b.lo)*size)*.5f;
                part.hidden=!item.value("visible",true);
                if (part.hidden) continue;
                if (type=="furniture" || platform) {
                    const auto half=(b.hi-b.lo)*size*.5f;
                    const auto center=platform ? Point(pivot) : Point(pivot+part.center);
                    std::array<Point,8> rect{};
                    for (int k=0;k<4;++k) {
                        auto v=Point(orient*glm::vec3((k==0 || k==3)?-half.x:half.x,k<2?-half.y:half.y,0))+center;
                        v.x=(v.x+w.map.origin.x)*w.map.scale;
                        v.y=(v.y+w.map.origin.y)*w.map.scale;
                        rect[k]=v;
                    }
                    if (platform) {
                        for (auto& stop:w.lifts[car].stops) {
                            raster.z=stop.z;
                            raster.polygon(rect,4,w.lifts[car].serves(stop.z));
                        }
                    } else for (auto& [z,mask]:w.map.levels) {
                        if (center.z+half.z<=z+.285 || center.z-half.z>=z+1.98) continue;
                        raster.z=z;
                        raster.polygon(rect,4,false);
                    }
                } else {
                    layer.geometry=o.mesh;
                    if (car<0) raster.apply({},type=="interior",true);
                    else for (auto& stop:w.lifts[car].stops) if (w.lifts[car].serves(stop.z)) {
                        layer.offset.z=part.base+float(stop.z-w.lifts[car].rest);
                        raster.apply({},false,true,stop.z);
                    }
                }
            }
            for (auto& [tile,bits]:layer.tiles) {
                dirty.insert(tile);
                occupancy[tile].emplace(id,&bits);
            }
        }
        w.layout=next;
        w.nearby_items.clear();
    }
};
} // namespace
