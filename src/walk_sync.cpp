// SPDX-License-Identifier: GPL-3.0-or-later
#include "walk.hpp"
#include "walk_layout.hpp"
#include "walk_lining.hpp"
#include <glm/gtc/quaternion.hpp>
#include "meshshade/facility.hpp"
#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstring>
#include <istream>
#include <set>

namespace meshshade {
using cymcp::Json;
namespace {
using XY=Walk::XY;
using Point=glm::dvec3;
using Mask=std::vector<unsigned char>;
constexpr int side=64;
struct Tile {
    double z;
    int x,y;
    auto operator<=>(const Tile&) const=default;
};
struct Stamp {
    std::array<std::uint64_t,side> obstacle{}, support{};
};
struct Layer {
    std::shared_ptr<const Mesh> original,geometry,display;
    glm::vec3 offset{},step{},color{};
    glm::quat rotation{1,0,0,0};
    glm::vec3 size{1};
    unsigned count{};
    glm::vec3 center{};
    float radius{};
    std::map<Tile,Stamp> tiles;
    std::string name;
};

// Coverage is computed once per changed object. Projection of the clipped triangles
// covers rails, head-height obstructions and even panels thinner than one sample.
// A horizontal section fills the inside of closed solids, including tall boxes.
struct Raster {
    const Walk::Map& grid;
    Layer& layer;
    std::map<int,std::vector<double>> spans;
    double z{};

    void span(int row,double a,double b,bool floor) {
        const int border=floor?0:1;
        const int first=std::max(0,int(std::floor(std::clamp(a,-2.,double(grid.w)+2)+.5))-border);
        const int last=std::min(grid.w-1,int(std::floor(std::clamp(b,-2.,double(grid.w)+2)+.5))+border);
        for (int y=std::max(0,row-border);y<=std::min(grid.h-1,row+border);++y) {
            for (int x=first;x<=last;) {
                const int end=std::min(last,x|63);
                auto& tile=layer.tiles[{z,x/side,y/side}];
                auto& bits=(floor?tile.support:tile.obstacle)[y%side];
                bits|=(UINT64_MAX<<(x%side)) & (UINT64_MAX>>(63-end%side));
                x=end+1;
            }
        }
    }

    void polygon(std::array<Point,8> points,int n,bool floor) {
        double low=grid.h+2.,high=-2.;
        for (int j=0;j<n;++j) {
            low=std::min(low,points[j].y);
            high=std::max(high,points[j].y);
        }
        if (high<-1 || low>grid.h) return;
        for (int y=int(std::max(-1.,std::floor(low+.5)));y<=std::min(double(grid.h),std::floor(high+.5));++y) {
            double left=1e30,right=-1e30;
            const auto add=[&](double x){left=std::min(left,x);right=std::max(right,x);};
            for (int k=0;k<n;++k) {
                auto p=points[k],q=points[(k+1)%n];
                if (std::abs(p.y-y)<=.5) add(p.x);
                if (p.y==q.y) continue;
                for (double edge:{y-.5,y+.5}) {
                    const double t=(edge-p.y)/(q.y-p.y);
                    if (t>=0 && t<=1) add(p.x+t*(q.x-p.x));
                }
            }
            if (left<=right) span(y,left,right,floor);
        }
    }

    static int clip(std::array<Point,8>& points,int n,double cut,bool lower) {
        auto src=points;
        int k=0;
        for (int j=0;j<n;++j) {
            auto a=src[j],b=src[(j+1)%n];
            const bool inside=lower?a.z>=cut:a.z<=cut;
            if (inside) points[k++]=a;
            if (inside!=(lower?b.z>=cut:b.z<=cut)) points[k++]=a+(b-a)*((cut-a.z)/(b.z-a.z));
        }
        return k;
    }

    void slice(const std::array<Point,8>& tri) {
        XY cut[2];
        int n=0;
        for (int i=0;i<3;++i) {
            const auto a=tri[i],b=tri[(i+1)%3];
            if ((a.z>z+1)!=(b.z>z+1)) cut[n++]=XY(a+(b-a)*((z+1-a.z)/(b.z-a.z)));
        }
        if (n!=2) return;
        auto [p,q]=cut;
        if (p.y>q.y) std::swap(p,q);
        if (q.y<=0 || p.y>=grid.h || p.y==q.y) return;
        for (int y=int(std::max(0.,std::ceil(p.y)));y<std::min(double(grid.h),q.y);++y)
            spans[y].push_back(p.x+(q.x-p.x)*(y-p.y)/(q.y-p.y));
    }

    void apply(const std::vector<double>& floors,bool loose,bool surface=false,
               std::optional<double> only=std::nullopt,const LiningSurface::Display* lining=nullptr) {
        const auto& mesh=*layer.geometry;
        if (mesh.vertices.empty()) return;
        std::vector<Point> positions(mesh.vertices.size());
        for (unsigned copy=0;copy<layer.count;++copy) {
            Point lo(1e30),hi(-1e30);
            const Point offset=Point(layer.offset)+Point(layer.step)*double(copy);
            for (std::size_t i=0;i<positions.size();++i) {
                Point p=lining?lining->at(i/3)[i%3]:
                    Point(layer.rotation*(layer.size*mesh.vertices[i].position))+offset;
                p.x=(p.x+grid.origin.x)*grid.scale;
                p.y=(p.y+grid.origin.y)*grid.scale;
                if (!std::isfinite(p.x+p.y+p.z)) throw std::runtime_error("Invalid walk transform");
                positions[i]=p; lo=glm::min(lo,p); hi=glm::max(hi,p);
            }
            if (lo.x>grid.w+1 || hi.x<-2 || lo.y>grid.h+1 || hi.y<-2) continue;
            for (const auto& [height,mask]:grid.levels) {
                if (only && height!=*only) continue;
                z=height;
                if (hi.z<z-.18 || lo.z>z+1.98) continue;
                const bool floor=std::ranges::find(floors,z)!=floors.end();
                // Some architectural thresholds sit above the nominal walking datum.
                const double foot=z+(floor?.45:.285);
                spans.clear();
                for (std::size_t i=0;i+2<mesh.indices.size();i+=3) {
                    std::array<Point,8> p{positions[mesh.indices[i]],positions[mesh.indices[i+1]],positions[mesh.indices[i+2]]};
                    const double a=std::min({p[0].z,p[1].z,p[2].z}),b=std::max({p[0].z,p[1].z,p[2].z});
                    if ((floor || loose) && a>=z-.18 && b<foot && b-a<.047) polygon(p,3,true);
                    if (b<=foot || a>=z+1.98) continue;
                    if (!surface && a<=z+1 && b>z+1) slice(p);
                    int n=clip(p,3,foot,true);
                    n=clip(p,n,z+1.98,false);
                    if (n) polygon(p,n,false);
                }
                for (auto& [y,xs]:spans) {
                    std::ranges::sort(xs);
                    if (xs.size()%2) continue; // Open surface, already covered by its actual triangles.
                    for (std::size_t i=0;i<xs.size();i+=2) span(y,xs[i],xs[i+1],false);
                }
            }
        }
    }
};

bool same_shape(const Mesh& a,const Mesh& b) {
    return a.indices==b.indices && std::ranges::equal(a.vertices,b.vertices,[](const auto& v,const auto& w) {
        return v.position==w.position && v.normal==w.normal;
    });
}
void colorize(Layer& layer) {
    auto part=std::make_shared<Mesh>();
    part->indices=layer.geometry->indices;
    part->vertices=layer.geometry->vertices;
    glm::vec3 low(1e30f),high(-1e30f);
    for (auto& v:part->vertices) {
        low=glm::min(low,v.position);
        high=glm::max(high,v.position);
        v.uv=glm::vec2(layer.color);
        v.mask=layer.color.z;
        v.wear=0;
    }
    const auto copies=layer.step*float(layer.count-1);
    layer.center=(low+high+copies)*.5f;
    layer.radius=glm::length(high-low+glm::abs(copies))*.5f;
    layer.display=std::move(part);
}
} // namespace

#include "walk_fittings.inl"
#include "walk_slabs.inl"
#include "walk_contours.inl"
#include "walk_levels.inl"

struct WalkLayers {
    LayoutIndex fittings;
    VerticalFrame vertical;
    std::map<std::string,std::vector<double>> components;
    std::map<std::string,std::array<std::size_t,2>> triangles;
    std::vector<std::string> required;
    std::map<double,Mask> fixed,base;
    std::map<std::uint64_t,Layer> objects;
    std::size_t scenery{};
    Json last;
    std::uint64_t stamp{};
    int updates{},routes{};
};

std::string Walk::pick(double x,double y,double aspect) const {
    // Match the camera's vertical field of view. Respect the hull and the other
    // opaque solids in front of a selectable placement.
    const glm::vec3 origin(here.xy,altitude+eyes);
    const glm::vec3 front(std::cos(yaw)*std::cos(pitch),std::sin(yaw)*std::cos(pitch),std::sin(pitch));
    const auto right=glm::normalize(glm::cross(front,glm::vec3(0,0,1)));
    const auto dir=glm::normalize(front+float(std::tan(glm::radians(34.)))*(float(x*aspect)*right+float(y)*glm::cross(right,front)));
    float nearest=180;
    std::string choice;
    for (std::size_t i=0;i<parts.size();++i) {
        const auto& o=scene.objects[i];
        if (!o.visible || !o.mesh) continue;
        auto d=o.position+parts[i].center-origin;
        float t=glm::dot(d,dir),r=parts[i].radius;
        if (t<-r || t>nearest+r || glm::dot(d,d)-t*t>r*r) continue;
        const auto inv=glm::conjugate(object_orientation(o.rotation));
        const auto delta=(inv*dir)/o.scale;
        const auto& vertices=o.mesh->vertices;
        const auto& indices=o.mesh->indices;
        for (unsigned copy=0;copy<o.array_count;++copy) {
            const auto eye=(inv*(origin-o.position-o.array_step*float(copy)))/o.scale;
            for (std::size_t j=0;j+2<indices.size();j+=3) {
                auto p=vertices[indices[j]].position;
                auto a=vertices[indices[j+1]].position-p,b=vertices[indices[j+2]].position-p;
                auto n=glm::cross(delta,b);
                float det=glm::dot(a,n);
                if (std::abs(det)<1e-8f) continue;
                float u=glm::dot(eye-p,n)/det;
                if (u<0 || u>1) continue;
                auto q=glm::cross(eye-p,a);
                float v=glm::dot(delta,q)/det;
                if (v<0 || u+v>1) continue;
                float z=glm::dot(b,q)/det;
                if (z<.045f || z>=nearest) continue;
                nearest=z;
                auto& owners=layers->fittings.owners;
                choice=owners.contains(i)?owners.at(i):"";
            }
        }
    }
    return choice;
}

void Walk::read_layers(const Json& data,std::istream& input) {
    layers=std::make_shared<WalkLayers>();
    if (data.contains("layout")) layers->fittings.read(data.at("layout"));
    if (data.contains("anchors")) {
        std::set<std::size_t> unique;
        for (auto& [id,anchors]:data.at("anchors").items()) for (auto& place:anchors) {
            auto k=place.get<std::size_t>();
            if (!unique.insert(k).second) throw std::runtime_error("Duplicate interior destination");
            layers->fittings.items.at(id).destinations.push_back(k);
        }
        layers->fittings.anchor_count=unique.size();
    }
    if (map.w%side || map.h%side) throw std::runtime_error("Unaligned walk grid");
    layers->required=data.at("required").get<std::vector<std::string>>();
    layers->components=data.at("components").get<decltype(layers->components)>();
    if (data.contains("triangles")) layers->triangles=data.at("triangles").get<decltype(layers->triangles)>();
    for (double z:data.at("fixed")) {
        auto& mask=layers->fixed[z];
        if (!mask.empty()) throw std::runtime_error("Duplicate static layer");
        mask.resize(map.levels.at(z).size());
        if (!input.read(reinterpret_cast<char*>(mask.data()),mask.size())) throw std::runtime_error("Missing static layer");
    }
}

void Walk::Map::invalidate(double z) {
    if (queue.empty() || floor!=z) return;
    for (auto i:queue) parent[i]=0;
    queue.clear(); next=0;
}

Json Walk::structure_report() const {
    return layers ? layers->vertical.report : Json::object();
}

Json Walk::sync_report() const {
    if (!layers) return nullptr;
    auto info=layers->last;
    info["revision"]=synced_revision;
    info["updates"]=layers->updates;
    info["reroutes"]=layers->routes;
    info["objects"]=layers->objects.size();
    info["placements"]=layers->fittings.items.size();
    info["anchors"]=layers->fittings.anchor_count;
    if (layout) info["overrides"]=layout->changes.size()+(layout->building ?
        layers->vertical.report.value("edits",std::size_t{})+layers->vertical.report.value("wall_edits",std::size_t{}) : 0);
    if (layout && layout->building) info["building"]=layers->vertical.report;
    return info;
}

bool Walk::safe_position(Landing& p) const {
    if (map.open(map.cell(p.xy),p.z)) return true;
    const auto q=p.xy;
    double best=1e9;
    // Search near the previous location before offering a fallback to the departure point.
    for (int y=-16;y<=16;++y) for (int x=-16;x<=16;++x) {
        int i=map.cell(q+XY(x,y)/map.scale);
        if (!map.open(i,p.z)) continue;
        double dist=glm::distance(q,map.center(i));
        if (dist<best) { best=dist; p.xy=map.center(i); }
    }
    return best<1e9;
}

void Walk::synchronize(const Scene& source_scene) {
    if (!layers || synced_revision==source_scene.revision) return;
    auto& live=*layers;
    if (live.updates && live.stamp==source_scene.document_stamp) {
        synced_revision=source_scene.revision;
        return;
    }
    if (!source_scene.plan || !source_scene.plan->facility)
        throw std::runtime_error("Le fichier de visite nécessite un projet de construction associé.");
    const auto& ids=source_scene.plan->facility->ids;
    if (ids.size()!=live.required.size() || !std::ranges::all_of(live.required,[&](auto& key){return ids.contains(key);}))
        throw std::runtime_error("Les composants du projet ne correspondent pas au fichier de visite.");
    const bool initial=!live.updates;
    live.vertical.detach(*this);
    live.stamp=source_scene.document_stamp;
    doors.clear();
    for (auto& trip:source_scene.plan->facility->deliveries) {
        const auto& bay=trip.bay;
        doors.push_back({bay.opening,trip.name,bay.world(bay.centre,0,0),bay.width,trip.open});
    }
    if (door_index>=int(doors.size())) door_index=-1;
    if (initial) live.scenery=parts.size();
    std::map<std::uint64_t,std::string> bound;
    for (auto& [key,id]:ids) bound.emplace(id,key);
    std::set<std::uint64_t> present;
    std::set<Tile> dirty;
    std::vector<std::string> changed;
    bool network=false,goal_changed=false;
    live.fittings.update(*this,source_scene.layout,dirty,changed,network,goal_changed);
    const auto mark=[&](const Layer& entry) {
        for (auto& [tile,bits]:entry.tiles) dirty.insert(tile);
    };
    for (const auto& o:source_scene.objects) {
        auto key=bound.find(o.id);
        const bool extra=key==bound.end();
        if (!o.visible || o.lod_of || (!extra && !live.components.contains(key->second))) continue;
        const auto& mesh=effective_mesh(o);
        if (!mesh || mesh->indices.empty()) continue;
        present.insert(o.id);
        const auto tint=o.material.render_color();
        auto& current=live.objects[o.id];
        const bool shape=!current.original || (mesh!=current.original && !same_shape(*mesh,*current.original));
        const bool moved=shape || current.offset!=o.position || current.step!=o.array_step || current.count!=o.array_count;
        const bool repaint=shape || current.color!=tint;
        current.original=mesh;
        if (!moved && !repaint) continue;
        current.name=extra ? "#"+std::to_string(o.id) : key->second;
        if (shape) {
            current.geometry=mesh;
            if (auto range=live.triangles.find(current.name);range!=live.triangles.end()) {
                const auto [start_triangle,count]=range->second;
                const auto size=mesh->indices.size()/3;
                if (start_triangle>size || count>size-start_triangle) throw std::runtime_error("Mismatched component topology");
                auto subset=std::make_shared<Mesh>();
                subset->vertices=mesh->vertices;
                const auto first=mesh->indices.begin()+start_triangle*3;
                subset->indices.assign(first,first+count*3);
                current.geometry=std::move(subset);
            }
        }
        current.offset=o.position; current.step=o.array_step; current.count=o.array_count;
        current.color=tint;
        if (moved) {
            mark(current);
            current.tiles.clear();
            static const std::vector<double> none;
            Raster{map,current,{}}.apply(extra?none:live.components.at(key->second),extra);
            mark(current);
        }
        if (repaint || moved) colorize(current);
        changed.push_back(current.name);
    }
    std::erase_if(live.objects,[&](const auto& pair) {
        if (present.contains(pair.first)) return false;
        mark(pair.second); changed.push_back(pair.second.name);
        return true;
    });

    if (initial || !changed.empty()) {
        // Keep the backdrop, sky and route mesh. Dynamic instances only reference
        // persistent display meshes, so unchanged geometry stays resident on the GPU.
        auto trail_object=std::move(scene.objects.back());
        Object background;
        if (sky) background=std::move(scene.objects[parts.size()]);
        parts.resize(live.scenery);
        scene.objects.resize(live.scenery);
        for (auto& [id,entry]:live.objects) {
            auto& o=scene.objects.emplace_back();
            o.id=scene.objects.size();
            o.position=entry.offset; o.array_step=entry.step; o.array_count=entry.count;
            o.mesh=entry.display;
            parts.push_back({entry.center,entry.radius,-1,0,false});
        }
        if (sky) { background.id=parts.size()+1; scene.objects.push_back(std::move(background)); }
        trail_object.id=scene.objects.size()+1;
        scene.objects.push_back(std::move(trail_object));
        // Material slots follow instance order, even if no floor changed.
        lighting.clear();
    }
    std::set<double> affected;
    std::size_t changed_cells=0,changed_tiles=0;
    std::set<Tile> opened;
    for (auto tile:dirty) {
        auto& mask=map.levels.at(tile.z);
        auto& base=live.base[tile.z];
        if (base.empty()) base=mask;
        const auto solid=live.fixed.find(tile.z);
        Stamp combined;
        if (auto owned=live.fittings.occupancy.find(tile);owned!=live.fittings.occupancy.end())
            for (auto& [id,stamp]:owned->second) for (int j=0;j<side;++j) {
                combined.support[j]|=stamp->support[j];
                combined.obstacle[j]|=stamp->obstacle[j];
            }
        for (auto& [id,entry]:live.objects) {
            auto match=entry.tiles.find(tile);
            if (match==entry.tiles.end()) continue;
            for (int j=0;j<side;++j) {
                combined.support[j]|=match->second.support[j];
                combined.obstacle[j]|=match->second.obstacle[j];
            }
        }
        bool different=false;
        for (int j=0;j<side;++j) {
            const int pos=((tile.y*side+j)*map.w+tile.x*side)/8;
            std::uint64_t before,floor,permanent=0;
            std::memcpy(&before,mask.data()+pos,8);
            std::memcpy(&floor,base.data()+pos,8);
            if (solid!=live.fixed.end()) std::memcpy(&permanent,solid->second.data()+pos,8);
            const auto after=(floor|(combined.support[j]&~permanent))&~combined.obstacle[j];
            if (after==before) continue;
            changed_cells+=std::popcount(before^after);
            different=true;
            if (after&~before) opened.insert(tile);
            std::memcpy(mask.data()+pos,&after,8);
        }
        if (different) { affected.insert(tile.z); ++changed_tiles; }
    }
    live.vertical.rebuild(*this,live.fittings,live.objects,live.fixed,affected,changed,network,goal_changed,changed_cells);
    if (!live.vertical.modified.empty() || (live.vertical.active && !changed.empty())) lighting.clear();
    for (auto z:affected) map.invalidate(z);
    synced_revision=source_scene.revision;
    ++live.updates;
    bool reroute=false,relocated=false;
    if (ride.lift<0 && (stranded || !map.open(map.cell(here.xy),here.z))) {
        relocated=true;
        const auto old=here;
        stranded=!safe_position(here);
        if (stranded) {
            auto home=start;
            if (safe_position(home)) { here=home; altitude=here.z; stranded=false; }
            else here=old;
        }
    }
    if (target>=0 && (goal_changed || network || !affected.empty())) {
        const auto reopened=[&](const Landing& from,const Landing& to,bool region) {
            if (!affected.contains(from.z) || opened.empty()) return false;
            auto a=glm::min(from.xy,to.xy),b=glm::max(from.xy,to.xy);
            if (region) {
                // When no route existed there was no polyline to intersect. Cover
                // the affected connected sector, including its access landings.
                for (auto& p:places) if (p.at.region==from.region) {
                    a=glm::min(a,p.at.xy); b=glm::max(b,p.at.xy);
                }
                for (auto& l:lifts) if (auto i=l.find(from.region);i>=0) {
                    a=glm::min(a,l.stops[i].xy); b=glm::max(b,l.stops[i].xy);
                }
            }
            const auto pad=region ? 16. : 1.;
            for (auto tile:opened) if (tile.z==from.z) {
                const auto p=XY(tile.x*side,tile.y*side)/map.scale-map.origin;
                if (glm::all(glm::lessThanEqual(p,b+pad)) &&
                    glm::all(glm::greaterThanEqual(p+side/map.scale,a-pad))) return true;
            }
            return false;
        };
        const auto obstructed=[&](Landing from,const auto& line) {
            if (!affected.contains(from.z)) return false;
            if (line.size()>1 && reopened(from,Landing{line.back(),from.z,from.region},false)) return true;
            for (auto q:line) {
                if (!map.clear(from.xy,q,from.z)) return true;
                from.xy=q;
            }
            return false;
        };
        reroute=goal_changed || relocated || obstructed(here,path) || (network && (blocked || leg.lift>=0 || ride.lift>=0));
        for (auto& [a,b]:interrupted) if (reopened(a,b,true)) { reroute=true; break; }
        if (!reroute) for (auto& section:future)
            if (obstructed(section.from,section.points)) { reroute=true; break; }
        if (!reroute && leg.lift>=0 && !map.open(map.cell(lifts[leg.lift].stops[leg.stop].xy),lifts[leg.lift].stops[leg.stop].z))
            reroute=true;
        if (reroute) {
            ++live.routes;
            if (ride.lift>=0) future.clear(); // Recalculate on landing, never in mid-shaft.
            else guide(target,following || resume);
        }
    }
    if (stranded) status="Position bloquée. Choisir une destination libre.";
    live.last={{"changed",changed},{"network",network},{"tiles_tested",dirty.size()},{"tiles_changed",changed_tiles},
        {"levels",affected},{"cells",changed_cells},{"rerouted",reroute},{"relocated",relocated}};
    sync_note=initial ? "Projet lié  ·  "+std::to_string(changed.size()+live.fittings.items.size())+" pièces" :
        changed.empty() ? "Géométrie inchangée" :
        std::to_string(changed.size())+(changed.size()>1?" pièces modifiées":" pièce modifiée");
    if (relocated) sync_note+="   /   Position ajustée";
    else if (reroute) sync_note+=blocked?"   /   Trajet bloqué":"   /   Trajet actualisé";
}
#include "walk_hull_check.inl"
const std::vector<glm::dvec3>& Walk::seal_nodes() const {
    return layers->vertical.barrier.nodes;
}
#include "walk_seal_check.inl"
} // namespace meshshade
