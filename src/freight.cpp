// SPDX-License-Identifier: GPL-3.0-or-later
#include "meshshade/facility.hpp"
#include "meshshade/session.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>
#include <optional>
#include <mutex>
#include <set>
#include <variant>
#include <unordered_map>
#include <glm/geometric.hpp>
#include <glm/trigonometric.hpp>

namespace meshshade {
glm::dvec3 rotate_z(glm::dvec3 p,double a) {
    const double c=std::cos(a),s=std::sin(a);
    return {c*p.x-s*p.y,s*p.x+c*p.y,p.z};
}

glm::dvec3 leg_point(const Delivery& route,std::size_t k,glm::dvec3 point) {
    return !route.legs[k].local_frame ? point : rotate_z(point,glm::radians(route.bay.yaw));
}

LoadPose flight_pose(const Flight& flight,double progress) {
    const double t=std::clamp(progress,0.,1.);
    const double entry=glm::radians(flight.entry),out=glm::radians(flight.exit);
    const double direction=entry+std::numbers::pi;
    const double turn=std::remainder(out-direction,2*std::numbers::pi);
    const double fraction=std::clamp((t-.4)*5,0.,1.);
    const auto distance=flight.distance*std::max(0.,(std::abs(t-.5)-.1)/.4);
    return {rotate_z({distance,0,flight.height},t<.5?entry:out),0.,0.,
            t<.4?0u:t<.6?1u:2u,direction+turn*fraction};
}

namespace {
using glm::dvec3;
using glm::vec3;
using cymcp::Error;
using cymcp::Json;

Json xyz(dvec3 v) { return Json::array({v.x,v.y,v.z}); }

// Use distance for collision tests and time for playback. The inverse of
// smoothstep puts the playhead at the same first contact as the sweep.
double time_at_distance(const FreightLeg& e,double u) {
    u=std::clamp(u,0.,1.);
    const double t=e.ease && u>0 && u<1 ? .5-std::sin(std::asin(1.-2.*u)/3.) : u;
    return e.begin+(e.end-e.begin)*t;
}

LoadPose pose(const Delivery& route,std::size_t k,double t) {
    const auto& e=route.legs[k];
    LoadPose p{e.a+(e.b-e.a)*t,0,0,k};
    for (std::size_t i=0;i<route.legs.size();++i) {
        const auto& link=route.legs[i];
        if (link.kind=="lift")
            p.lift=(link.b.z-link.a.z)*(i<k ? 1. : i==k ? t : 0.);
        if (link.kind!="ramp" || e.a.y!=link.a.y || e.b.y!=link.a.y) continue;
        const double half=route.pallet.x*.5, x=p.origin.x;
        if (x<link.a.x-half || x>link.b.x+half) continue;
        const double grade=(link.b.z-link.a.z)/(link.b.x-link.a.x);
        const auto surface=[&](double u){return link.a.z+grade*(std::clamp(u,link.a.x,link.b.x)-link.a.x);};
        // Rigid pallet on the two end rollers. At the convex break the middle
        // roller, not the chord between the ends, establishes the limiting pose.
        const double l=surface(x-half),r=surface(x+half);
        p.pitch=std::atan2(r-l,2*half);
        p.origin.z=std::max(surface(x),(l+r)*.5);
        if (std::abs(x-link.a.x)<=half)
            p.origin.z=std::max(p.origin.z,link.a.z+(x-link.a.x)*std::tan(p.pitch));
    }
    return p;
}

struct Triangle { dvec3 a,b,c; };
struct TriangleBlock {
    dvec3 lo{1e30},hi{-1e30};
    std::size_t begin{},end{};
};
struct Surface {
    std::vector<Triangle> triangles;
    std::vector<TriangleBlock> blocks;
};
struct Solid {
    std::uint64_t id;
    std::string name,role;
    dvec3 low{1e30}, high{-1e30};
    bool external{};
    dvec3 base{};
    std::shared_ptr<const Mesh> mesh;
    std::shared_ptr<const Surface> surface;
};

bool separate(dvec3 lo,dvec3 hi,dvec3 l,dvec3 h) {
    return glm::any(glm::greaterThan(lo,h)) || glm::any(glm::greaterThan(l,hi));
}

struct Region {
    double frame;
    dvec3 lo,hi;
    bool bearing{};
    std::uint64_t lift{};
    dvec3 normal{};
    double offset{},width{};
};
struct Dependencies {
    std::vector<Region> regions;
    std::vector<std::string> tables;
};

// A view borrows an immutable frame and logs the actual queries made on it.
// A failed check may stop early: removing that blocker invalidates its query.
struct Space {
    const std::vector<Solid>& data;
    double frame{};
    Dependencies* trace{};
    auto begin() const { return data.begin(); }
    auto end() const { return data.end(); }
    void watch(dvec3 lo,dvec3 hi,bool bearing=false,std::uint64_t lift=0) const {
        if (trace) trace->regions.push_back({frame,lo,hi,bearing,lift});
    }
    void sweep_region(dvec3 a,dvec3 b,dvec3 h) const {
        if (!trace) return;
        watch(glm::min(a,b)-h,glm::max(a,b)+h);
        // Tighten diagonal sweeps by testing the slab parallel to the path.
        if (a.x!=b.x && a.y!=b.y) {
            auto& box=trace->regions.back();
            box.normal=glm::normalize(dvec3(a.y-b.y,b.x-a.x,0));
            box.offset=glm::dot(a,box.normal);
            box.width=glm::dot(h,glm::abs(box.normal))+.00001;
        }
    }
};

bool outside(const Triangle& t,dvec3 lo,dvec3 hi);
struct Changes {
    std::vector<std::pair<double,Solid>> boxes;
    std::set<std::string> names;
    bool reordered{};
    void include(const Solid& s,double frame) {
        boxes.emplace_back(frame,s);
        if (!frame) names.insert(s.name);
    }
    bool affects(const Dependencies& deps) const {
        if (reordered) return true;
        for (const auto& name:deps.tables) if (names.contains(name)) return true;
        for (const auto& [frame,s]:boxes) for (const auto& r:deps.regions) {
            if (frame!=r.frame || separate(s.low,s.high,r.lo,r.hi)) continue;
            if (r.bearing && s.role!="rollers" && s.role!="drive" && s.id!=r.lift) continue;
            if (r.width && std::abs(glm::dot((s.low+s.high)*.5,r.normal)-r.offset)>
                r.width+glm::dot((s.high-s.low)*.5,glm::abs(r.normal))) continue;
            // A whole concourse or bank of portals can be a single object.
            // Imported solids can also enclose the entire test volume.
            if (s.external || std::ranges::any_of(s.surface->triangles,[&](const Triangle& t){
                return !outside(t,r.lo-dvec3(.00001),r.hi+dvec3(.00001));
            })) return true;
        }
        return false;
    }
};

// The order of solids and triangles determines ties at first contact. Match
// by object ID and array slot across insertion/deletion, never by revision.
std::vector<Solid> solids(const Scene& scene,const std::string& component={},double frame=0.,
                          const std::vector<Solid>* previous=nullptr,Changes* changes=nullptr) {
    std::vector<Solid> out;
    out.reserve(scene.objects.size());
    const double cosine=std::cos(-frame),sine=std::sin(-frame);
    std::unordered_map<std::uint64_t,std::size_t> first;
    std::vector<bool> used;
    if (previous) {
        used.resize(previous->size());
        for (std::size_t i=0;i<previous->size();++i) first.try_emplace((*previous)[i].id,i);
    }
    std::size_t cursor=0;
    for (const auto& obj : scene.objects) {
        const auto key=obj.design ? obj.design->value("component",obj.name) : obj.name;
        if (!component.empty() && component!=key) continue;
        const auto role=obj.design?obj.design->value("role",""):std::string{};
        const bool external=!obj.design || !obj.design->contains("component");
        const auto& mesh=effective_mesh(obj);
        const auto old=first.find(obj.id);
        for (unsigned j=0;j<obj.array_count;++j) {
            const auto base=dvec3(obj.position)+dvec3(obj.array_step)*static_cast<double>(j);
            if (old!=first.end()) {
                const auto i=old->second+j;
                if (i<previous->size() && (*previous)[i].id==obj.id) {
                    const auto& prior=(*previous)[i];
                    if (i<cursor) changes->reordered=true;
                    cursor=i+1;
                    if (prior.mesh==mesh && prior.base==base && prior.name==key &&
                        prior.role==role && prior.external==external) {
                        used[i]=true;
                        out.push_back(prior);
                        continue;
                    }
                }
            }
            auto& shape=out.emplace_back();
            shape.id=obj.id;
            shape.name=key;
            shape.role=role;
            shape.external=external;
            shape.base=base;
            shape.mesh=mesh;
            auto surface=std::make_shared<Surface>();
            surface->triangles.reserve(mesh->indices.size()/3);
            surface->blocks.reserve((mesh->indices.size()+35)/36);
            const auto vertex=[&](unsigned i){
                const auto p=base+dvec3(mesh->vertices[i].position);
                return dvec3(cosine*p.x-sine*p.y,sine*p.x+cosine*p.y,p.z);
            };
            for (std::size_t i=0;i<mesh->indices.size();i+=3) {
                const auto a=vertex(mesh->indices[i]),b=vertex(mesh->indices[i+1]),c=vertex(mesh->indices[i+2]);
                // Twelve consecutive triangles form a typical roller. Keep
                // original order for deterministic tie breaks at contact.
                if (i%36==0) surface->blocks.emplace_back().begin=i/3;
                auto& block=surface->blocks.back();
                surface->triangles.push_back({a,b,c});
                block.end=i/3+1;
                block.lo=glm::min(block.lo,glm::min(a,glm::min(b,c)));
                block.hi=glm::max(block.hi,glm::max(a,glm::max(b,c)));
            }
            for (const auto& block:surface->blocks) {
                shape.low=glm::min(shape.low,block.lo);
                shape.high=glm::max(shape.high,block.hi);
            }
            shape.surface=std::move(surface);
            if (changes) changes->include(shape,frame);
        }
    }
    for (std::size_t i=0;i<used.size();++i) if (!used[i]) changes->include((*previous)[i],frame);
    return out;
}

bool outside(const Triangle& t,dvec3 lo,dvec3 hi) {
    return separate(lo,hi,glm::min(t.a,glm::min(t.b,t.c)),glm::max(t.a,glm::max(t.b,t.c)));
}

// Continuous SAT. Intersect the interval of overlap on all 13 separating
// axes to find the earliest contact, including obstacles between two poses.
std::optional<double> swept_triangle(dvec3 a,dvec3 b,dvec3 c,dvec3 v,dvec3 half) {
    double start=0,end=1;
    const auto overlap=[&](dvec3 axis) {
        const double p=glm::dot(a,axis),q=glm::dot(b,axis),r=glm::dot(c,axis);
        const double radius=glm::dot(half,glm::abs(axis)),speed=glm::dot(v,axis);
        double lo=std::min({p,q,r})-radius,hi=std::max({p,q,r})+radius;
        if (std::abs(speed)<1e-14) return lo<=0 && hi>=0;
        lo/=speed; hi/=speed;
        start=std::max(start,std::min(lo,hi));
        end=std::min(end,std::max(lo,hi));
        return start<=end;
    };
    if (!overlap(glm::cross(b-a,c-a))) return {};
    for (int i=0;i<3;++i) {
        dvec3 axis(0); axis[i]=1;
        if (!overlap(axis) || !overlap(glm::cross(axis,b-a)) ||
            !overlap(glm::cross(axis,c-b)) || !overlap(glm::cross(axis,a-c))) return {};
    }
    return start;
}

// Winding of a closed mesh also detects a box wholly inside a solid.
bool contains(const Solid& s,dvec3 point) {
    if (separate(s.low,s.high,point,point)) return false;
    double angle=0;
    for (const auto& t : s.surface->triangles) {
        const auto a=t.a-point,b=t.b-point,c=t.c-point;
        const double x=glm::length(a),y=glm::length(b),z=glm::length(c);
        angle+=2*std::atan2(glm::dot(a,glm::cross(b,c)),x*y*z+glm::dot(a,b)*z+glm::dot(a,c)*y+glm::dot(b,c)*x);
    }
    return std::abs(angle)>6.28;
}

struct Hit {
    double t=2;
    const Solid* solid=nullptr;
};

Hit sweep(const Space& shapes,dvec3 a,dvec3 b,dvec3 half,double pitch,
          std::uint64_t skip=0,bool below_envelope=false,double yaw=0) {
    const auto x=rotate_z({std::cos(pitch),0,std::sin(pitch)},yaw);
    const auto y=rotate_z({0,1,0},yaw),z=glm::cross(x,y);
    const auto local=[&](dvec3 d){return dvec3(glm::dot(d,x),glm::dot(d,y),glm::dot(d,z));};
    const auto h=glm::abs(x)*half.x+glm::abs(y)*half.y+glm::abs(z)*half.z;
    const auto low=glm::min(a,b)-h,high=glm::max(a,b)+h;
    shapes.sweep_region(a,b,h);
    const auto velocity=local(b-a);
    Hit hit;
    for (const auto& s : shapes) {
        if (s.id==skip || separate(low,high,s.low,s.high)) continue;
        if (below_envelope && (s.role=="rollers" || s.role=="drive")) continue;
        if (s.external && contains(s,a)) return {0,&s};
        for (const auto& block:s.surface->blocks) {
            if (separate(low,high,block.lo,block.hi)) continue;
            for (std::size_t i=block.begin;i<block.end;++i) {
                const auto& tri=s.surface->triangles[i];
                if (outside(tri,low,high)) continue;
                const auto t=swept_triangle(local(tri.a-a),local(tri.b-a),local(tri.c-a),velocity,half);
                if (t && *t<hit.t) hit={*t,&s};
            }
        }
    }
    return hit;
}

bool landing(const Space& shapes,dvec3 probe) {
    shapes.watch(probe-dvec3(.0011),probe+dvec3(.0011));
    for (const auto& s : shapes) {
        if (s.high.z<probe.z-.001 || s.low.z>probe.z+.001) continue;
        for (const auto& tri : s.surface->triangles) {
            if (std::abs(tri.a.z-probe.z)>.001 || std::abs(tri.b.z-probe.z)>.001 || std::abs(tri.c.z-probe.z)>.001) continue;
            if (glm::cross(tri.b-tri.a,tri.c-tri.a).z<=0) continue;
            if (swept_triangle(tri.a-probe,tri.b-probe,tri.c-probe,dvec3(0),dvec3(.001))) return true;
        }
    }
    return false;
}

Json check_stair(const Stair& stair,const Facility& f,const Space& shapes) {
    const auto end=stair.first+dvec3(stair.tread*stair.steps,0,stair.rise*stair.steps);
    Json report{{"id",stair.id},{"steps",stair.steps},{"rise",stair.rise},{"tread",stair.tread},
                {"headroom",stair.headroom},{"arrival",xyz(end)},{"clear",true}};
    if (!landing(shapes,stair.first-dvec3(.1,0,0)) || !landing(shapes,end+dvec3(.1,0,0))) {
        report["clear"]=false;
        report["code"]="stair.landing";
    }
    for (int i=0;i<stair.steps;++i) {
        const auto at=stair.first+dvec3((i+.5)*stair.tread,0,(i+1)*stair.rise+.5*stair.headroom+.001);
        const auto hit=sweep(shapes,at,at,{stair.tread*.5-.001,stair.width*.5-.12,stair.headroom*.5},0,f.ids.at(stair.id));
        if (hit.solid) {
            report.update(Json{{"clear",false},{"code","stair.headroom"},{"step",i+1},
                         {"obstacle",hit.solid->name},{"object",hit.solid->id},{"position",xyz(at)}});
            break;
        }
    }
    return report;
}

// Clip a triangle to a half-space, retaining the inside of a bearing strip
// or a face of the polygonal lift. Vertices remain in world units.
void clip(std::vector<dvec3>& points,dvec3 normal,double limit) {
    if (points.empty()) return;
    auto prev=points.back();
    double a=glm::dot(prev,normal)-limit;
    std::vector<dvec3> polygon;
    polygon.reserve(points.size()+1);
    for (auto v : points) {
        double b=glm::dot(v,normal)-limit;
        if ((a>0)!=(b>0)) polygon.push_back(prev+(v-prev)*(a/(a-b)));
        if (b<=0) polygon.push_back(v);
        prev=v;
        a=b;
    }
    points.swap(polygon);
}

// The descending platform extends past the pallet. Clip to its actual 48
// sides before comparing heights, so a clear corner in the shaft stays clear.
Hit lift_sweep(const Space& shapes,const FreightLeg& e,std::uint64_t id) {
    Hit hit;
    const double r=e.width*.5, travel=e.a.z-e.b.z;
    constexpr double step=std::numbers::pi/24;
    const auto low=e.b-dvec3(r,r,.70),high=e.a+dvec3(r,r,.10);
    shapes.watch(low,high);
    for (const auto& s : shapes) {
        if (s.id==id || separate(low,high,s.low,s.high)) continue;
        if (s.external && contains(s,e.a-dvec3(0,0,.3))) return {0,&s};
        for (const auto& tri : s.surface->triangles) {
            if (outside(tri,low-dvec3(.00001),high+dvec3(.00001))) continue;
            std::vector<dvec3> poly{tri.a-e.a,tri.b-e.a,tri.c-e.a};
            for (int j=0;j<48 && !poly.empty();++j) {
                const double a=(j+.5)*step;
                clip(poly,{std::cos(a),std::sin(a),0},r*std::cos(step*.5)+Plan::tolerance);
            }
            double bottom=1e30,top=-1e30;
            for (auto v : poly) {bottom=std::min(bottom,v.z);top=std::max(top,v.z);}
            if (bottom>.10 || top < -travel-.70) continue;
            const double t=std::max(0.,(-.70-top)/travel);
            if (t<hit.t) hit={t,&s};
        }
    }
    return hit;
}

struct Bearing { double gap{},limit{},at{}; };

// Project real load-bearing faces into two strips under the pallet. A gap
// longer than half the pallet can leave its centre beyond the last support.
// At pickup and delivery require support beyond the stationary centre too.
Bearing bearings(const Space& shapes,const Delivery& route,std::size_t k,std::uint64_t lift) {
    const auto& e=route.legs[k];
    const auto d=e.b-e.a;
    const double length=std::hypot(d.x,d.y);
    const auto axis=dvec3(d.x,d.y,0)/length,across=dvec3(-axis.y,axis.x,0);
    const double half=(d.x ? route.pallet.x : route.pallet.y)*.5;
    const double width=(d.x ? route.pallet.y : route.pallet.x)*.5;
    const double start=k==0 ? -half : 0.,end=k+1==route.legs.size() ? length+half : length;
    const auto deck=pose(route,k,0).lift;
    // Bound the two bearing strips, including the end overhangs. The lift
    // can provide contact at another altitude, so keep the full Z range.
    const auto from=e.a+axis*start,to=e.a+axis*end;
    const auto margin=glm::abs(across)*width+dvec3(.001,.001,1e20);
    const auto lo=glm::min(from,to)-margin,hi=glm::max(from,to)+margin;
    shapes.watch(lo,hi,true,lift);
    Bearing result{0,half,0};
    for (double side : {-1.,1.}) {
        std::vector<std::pair<double,double>> spans;
        for (const auto& s : shapes) {
            if (s.role!="rollers" && s.role!="drive" && s.id!=lift) continue;
            if (separate(lo,hi,s.low,s.high)) continue;
            const dvec3 base=e.a+dvec3(0,0,route.roller-(s.id==lift?deck:0));
            for (const auto& tri : s.surface->triangles) {
                if (glm::cross(tri.b-tri.a,tri.c-tri.a).z<=0) continue;
                if (outside(tri,lo,hi)) continue;
                const auto on_grade=[&](dvec3 p) {
                    const auto v=p-base;
                    return std::abs(v.z-glm::dot(v,axis)*d.z/length)<=.00101;
                };
                if (!on_grade(tri.a) || !on_grade(tri.b) || !on_grade(tri.c)) continue;
                std::vector<dvec3> poly{tri.a-base,tri.b-base,tri.c-base};
                clip(poly,across*side,width*.95);
                clip(poly,across*(-side),-width*.2);
                double l=1e30,h=-1e30;
                for (auto v : poly) {auto u=glm::dot(v,axis);l=std::min(l,u);h=std::max(h,u);}
                if (l<h && h>start && l<end) spans.emplace_back(l,h);
            }
        }
        std::ranges::sort(spans);
        spans.emplace_back(end,end);
        double cursor=start;
        for (auto [l,h] : spans) {
            if (l-cursor>result.gap) {
                result.gap=l-cursor;
                result.at=std::clamp(cursor/length,0.,1.);
            }
            cursor=std::max(cursor,h);
        }
    }
    return result;
}

using Inputs=std::variant<Delivery,Flight,WalkLeg,Stair,std::pair<Footpath,std::vector<Stair>>>;
struct Record {
    Inputs inputs;
    Dependencies deps;
    Json report;
};
struct ValidationData {
    std::uint64_t revision{};
    std::map<double,std::vector<Solid>> frames;
    std::map<std::pair<std::string,std::string>,std::shared_ptr<const Record>> checks;
    std::map<std::string,std::uint64_t> bindings;
};

void stamp_report(Json& value,std::uint64_t revision) {
    if (value.is_array()) for (auto& v:value) stamp_report(v,revision);
    if (value.is_object()) for (auto& [key,v]:value.items()) {
        if (key=="revision") v=revision;
        else stamp_report(v,revision);
    }
}

// One private evaluation per caller. Only immutable snapshots cross threads.
struct Evaluation {
    std::shared_ptr<const ValidationData> prior;
    std::shared_ptr<ValidationData> next=std::make_shared<ValidationData>();
    Changes changed;
    Dependencies trace;
    Json stats;
    bool metrics;

    Evaluation(const Scene& scene,std::shared_ptr<const ValidationData> base,bool measure,const std::string& only)
        : prior(std::move(base)), metrics(measure) {
        const auto& f=*scene.plan->facility;
        next->revision=scene.revision;
        next->bindings=f.ids;
        if (prior && prior->bindings!=f.ids) prior.reset();
        const auto build=[&](double angle) {
            if (next->frames.contains(angle)) return;
            const std::vector<Solid>* previous=nullptr;
            if (prior && prior->frames.contains(angle)) previous=&prior->frames.at(angle);
            next->frames.emplace(angle,solids(scene,{},angle,previous,&changed));
        };
        build(0.);
        for (const auto& route:f.deliveries)
            if (route.bay.yaw && (only.empty() || only==route.bay.route)) build(glm::radians(route.bay.yaw));
        if (metrics) {
            stats={{"changed",changed.names},{"reused",0},{"computed",0}};
            for (const char* k:{"routes","flights","walking","stairs","walks"}) stats[k]=Json::array();
        }
    }

    Space space(double angle=0.) { return {next->frames.at(angle),angle,&trace}; }

    template<class T,class Compute>
    Json check(const std::string& kind,const std::string& id,const T& inputs,Compute compute) {
        const auto key=std::pair{kind,id};
        if (prior) {
            const auto found=prior->checks.find(key);
            if (found!=prior->checks.end()) {
                const auto& record=*found->second;
                if (std::get<T>(record.inputs)==inputs && !changed.affects(record.deps)) {
                    next->checks.emplace(key,found->second);
                    if (metrics) ++stats["reused"].get_ref<Json::number_integer_t&>();
                    auto report=record.report;
                    stamp_report(report,next->revision);
                    return report;
                }
            }
        }
        if (metrics) {
            stats[kind].push_back(id);
            ++stats["computed"].get_ref<Json::number_integer_t&>();
        }
        trace={};
        auto report=compute();
        next->checks.emplace(key,std::make_shared<const Record>(Record{inputs,std::move(trace),report}));
        return report;
    }
};

#include "station_checks.inl"

const Stair& stair_for(const Facility& f,const WalkLeg& leg) {
    return *std::ranges::find(f.stairs,leg.id,&Stair::id);
}

// The centre follows the landing planes and then the actual treads. A slope
// between the end points would put the inspector inside the stair.
dvec3 foot_position(const Facility& f,const WalkLeg& leg,double u) {
    auto p=leg.a+(leg.b-leg.a)*u;
    if (leg.kind=="stair") {
        const auto& stair=stair_for(f,leg);
        const int n=std::clamp(int(std::floor((p.x-stair.first.x)/stair.tread))+1,0,stair.steps);
        p.z=stair.first.z+n*stair.rise;
    }
    return p;
}

Json check_path(const Footpath& path,const Facility& f,const Space& shapes) {
    Json result{{"id",path.id},{"name",path.name},{"width",path.width},{"height",path.height},
                {"clear",true},{"stages",Json::array()}};
    double length=0.;
    for (const auto& leg:path.legs) {
        const auto d=leg.b-leg.a;
        Json stage{{"id",leg.id},{"kind",leg.kind},{"start",xyz(leg.a)},{"end",xyz(leg.b)},{"clear",true}};
        if (leg.kind=="stair") {
            auto stair=stair_for(f,leg);
            stair.headroom=std::max(stair.headroom,path.height);
            stage.update(check_stair(stair,f,shapes));
            if (path.width>stair.width-.24) {
                stage.update(Json{{"clear",false},{"code","stair.width"},{"obstacle",stair.id+".guards"},
                                  {"object",f.ids.at(stair.id+".guards")},{"position",xyz(leg.a)}});
            }
        } else {
            const dvec3 up{0,0,(path.height+.001)*.5};
            const auto hit=sweep(shapes,leg.a+up,leg.b+up,{.02,path.width*.5,(path.height-.001)*.5},
                                 0,0,false,std::atan2(d.y,d.x));
            const double gap=floor_gap(leg,shapes);
            stage["max_gap"]=gap;
            if (hit.solid) {
                stage.update(Json{{"clear",false},{"code","walk.obstacle"},{"obstacle",hit.solid->name},
                                  {"object",hit.solid->id},{"position",xyz(leg.a+hit.t*d)}});
            } else if (gap>.001) {
                stage.update(Json{{"clear",false},{"code","walk.floor"}});
            }
        }
        if (stage.at("clear")==false) {
            if (result.at("clear")==true) result["first"]=stage;
            result["clear"]=false;
        }
        length+=glm::length(d);
        stage["end_m"]=length;
        result["stages"].push_back(std::move(stage));
    }
    result["length_m"]=length;
    return result;
}

Json check_route(const Delivery& route,const Facility& f,const Space& world,
                 const Space& local,std::uint64_t revision) {
    const auto& p=route.bay;
    Json result{{"id",p.route},{"name",route.name},{"seconds",route.duration},{"passage",p.report(revision)},
                {"stages",Json::array()},{"clear",true},{"state","clear"},{"conflicts",Json::array()}};
    std::uint64_t lift=0;
    for (const auto& e : route.legs) if (e.kind=="lift") lift=f.ids.at(e.id);
    for (std::size_t k=0;k<route.legs.size();++k) {
        const auto& e=route.legs[k];
        const auto& shapes=e.local_frame?local:world;
        Json stage{{"id",e.id},{"name",e.name},{"kind",e.kind},{"from",e.from},{"to",e.to},
                   {"start",xyz(leg_point(route,k,e.a))},{"end",xyz(leg_point(route,k,e.b))},{"begin_s",e.begin},{"end_s",e.end},
                   {"interpolation",e.ease?"smoothstep":"linear"},{"clear",true}};
        const auto fail=[&](const char* code,const std::string& obstacle,std::uint64_t id,double t,dvec3 point) {
            Json error{{"code",code},{"severity","error"},{"route",p.route},{"link",e.id},{"frame",p.frame},
                       {"obstacle",obstacle},{"object",id},{"position",xyz(leg_point(route,k,point))},{"revision",revision},
                       {"progress",time_at_distance(e,t)/route.duration}};
            stage["clear"]=false;
            stage["fault"]=error;
            if (result["clear"]==true) result["first"]=error;
            result["clear"]=false;
            result["state"]="conflict";
            result["conflicts"].push_back(error);
        };
        const auto support=e.kind=="align"?lift:f.ids.at(e.id);
        const double minimum=e.kind=="lift" ? 2*std::hypot(p.half_width,p.half_depth) :
            e.a.y!=e.b.y ? 2*p.half_width : 2*p.half_depth;
        if (!e.enabled) fail("link.unavailable",e.id,support,0,e.a);
        else if (e.width<minimum) fail("support.width",e.id,support,0,e.a);
        else if (std::abs(e.offset)>.001) fail("support.step",e.id,support,0,e.a);
        else if (k && e.kind!="align" && e.kind!="lift" &&
                 (route.legs[k-1].a.x!=e.a.x ? e.a.y!=e.b.y : route.legs[k-1].a.y!=e.a.y && e.a.x!=e.b.x)) {
            // Orthogonal transfer without yaw needs a complete supporting table.
            if (shapes.trace) shapes.trace->tables.push_back(e.from);
            const auto table=std::ranges::find(shapes,e.from,&Solid::name);
            if (table==shapes.end() || table->role!="table")
                fail("support.missing",e.from,support,0,e.a);
            else if (table->high.x-table->low.x<route.pallet.x || table->high.y-table->low.y<route.pallet.y)
                fail("support.table",e.from,table->id,0,e.a);
        }
        if (stage.at("clear")==true && e.kind=="lift") {
            const auto hit=lift_sweep(shapes,e,lift);
            if (hit.solid) fail("lift.obstacle",hit.solid->name,hit.solid->id,hit.t,pose(route,k,hit.t).origin);
        } else if (stage.at("clear")==true && e.kind!="align") {
            const auto bearing=bearings(shapes,route,k,lift);
            stage["support"]={{"max_gap",bearing.gap},{"limit",bearing.limit},{"offset",e.offset}};
            if (bearing.gap>=bearing.limit)
                fail("support.gap",e.id,support,bearing.at,pose(route,k,bearing.at).origin);
        }
        if (stage.at("clear")==true && e.kind=="align" && p.yaw) {
            const auto angle=std::remainder(glm::radians(p.yaw),2*std::numbers::pi);
            stage["turn_deg"]=glm::degrees(angle);
            const auto hit=pivot(world,e.a+dvec3(0,0,(p.top+route.roller)*.5),
                {p.half_width,p.half_depth,(p.top-route.roller)*.5},0,angle,lift);
            if (hit.solid) fail("route.pivot",hit.solid->name,hit.solid->id,hit.t,e.a);
        } else if (stage.at("clear")==true) {
            // Outside the two slope transitions the sweep is exact. Subdivide only
            // changing-pitch spans. The envelope includes angular and chord error.
            std::vector<double> knots{0,1};
            const double run=e.b.x-e.a.x;
            if (run>0) for (const auto& r : route.legs) if (r.kind=="ramp" && r.a.y==e.a.y) {
                for (double joint : {r.a.x,r.b.x}) for (int j=-32;j<=32;++j) {
                    const double u=(joint+route.pallet.x*j/64.-e.a.x)/run;
                    if (u>0 && u<1) knots.push_back(u);
                }
            }
            std::ranges::sort(knots);
            const double height=(p.top+p.bottom)*.5;
            for (std::size_t i=1;i<knots.size();++i) {
                const double lo=knots[i-1],hi=knots[i];
                auto a=pose(route,k,lo), b=pose(route,k,hi);
                const double mid=(a.pitch+b.pitch)*.5;
                const dvec3 up{-std::sin(mid),0,std::cos(mid)};
                const double arc=std::abs(b.pitch-a.pitch)*.5;
                const double padding=Plan::tolerance+arc*(std::hypot(p.half_width,p.top)+glm::distance(a.origin,b.origin));
                const auto half=dvec3(p.half_width,p.half_depth,(p.top-p.bottom)*.5)+dvec3(padding);
                auto hit=sweep(shapes,a.origin+height*up,b.origin+height*up,half,mid,lift);
                // The declared clearance starts above the roller contact plane.
                // Check the underside of the actual pallet against low objects too.
                const double deck=route.roller+route.deck*.5;
                const auto pallet=dvec3(route.pallet*.5,route.deck*.5)+dvec3(padding);
                const auto low=sweep(shapes,a.origin+deck*up,b.origin+deck*up,pallet,mid,lift,true);
                if (low.t<hit.t) hit=low;
                if (hit.solid) {
                    const double t=lo+(hi-lo)*hit.t;
                    if (!route.open && hit.solid->name==p.wall+".shutter")
                        fail("opening.closed",p.opening,hit.solid->id,t,pose(route,k,t).origin);
                    else fail("route.obstacle",hit.solid->name,hit.solid->id,t,pose(route,k,t).origin);
                    break;
                }
            }
            if (stage["clear"]==true && k+2==route.legs.size() && !p.clear())
                fail("opening.clearance",p.wall,p.object,1,e.b);
        }
        result["stages"].push_back(std::move(stage));
    }
    result["destination"]=xyz(leg_point(route,route.legs.size()-1,route.legs.back().b));
    return result;
}
} // namespace

LoadPose freight_pose(const Delivery& route,double seconds) {
    seconds=std::clamp(seconds,0.,route.duration);
    std::size_t k=0;
    while (k+1<route.legs.size() && route.legs[k].end<seconds) ++k;
    const auto& e=route.legs[k];
    const double t=(seconds-e.begin)/(e.end-e.begin);
    const auto u=e.ease?t*t*(3.-2.*t):t;
    auto p=pose(route,k,u);
    p.heading=std::remainder(glm::radians(route.bay.yaw),2*std::numbers::pi)*(e.kind=="align"?u:e.local_frame?1.:0.);
    p.origin=leg_point(route,k,p.origin);
    return p;
}

Json sample_delivery(const Scene& scene,const std::string& id,double progress) {
    if (scene.plan && scene.plan->facility) for (const auto& path:scene.plan->facility->walks) {
        if (path.id!=id) continue;
        double length=0.;
        for (const auto& leg:path.legs) length+=glm::distance(leg.a,leg.b);
        double remaining=progress*length;
        for (const auto& leg:path.legs) {
            const auto d=leg.b-leg.a;
            const auto span=glm::length(d);
            if (remaining<=span || &leg==&path.legs.back()) {
                const auto p=foot_position(*scene.plan->facility,leg,std::clamp(remaining/span,0.,1.));
                return {{"route",id},{"progress",progress},{"distance_m",progress*length},{"link",leg.id},
                        {"stage",leg.kind},{"position",xyz(p)},{"yaw_deg",glm::degrees(std::atan2(d.y,d.x))},
                        {"revision",scene.revision}};
            }
            remaining-=span;
        }
    }
    if (scene.plan && scene.plan->facility && scene.plan->facility->station)
        for (const auto& flight:scene.plan->facility->station->flights) if (id==flight.id) {
            const auto p=flight_pose(flight,progress);
            return {{"route",id},{"progress",progress},{"seconds",progress*flight.seconds},{"position",xyz(p.origin)},
                {"yaw_deg",std::remainder(glm::degrees(p.heading),360.)},{"pitch_deg",0},
                {"stage",p.leg==0?"entry":p.leg==1?"pivot":"exit"},{"revision",scene.revision}};
        }
    if (scene.plan && scene.plan->facility) for (const auto& route : scene.plan->facility->deliveries) {
        if (route.bay.route!=id) continue;
        const auto p=freight_pose(route,progress*route.duration);
        const auto& e=route.legs[p.leg];
        const auto up=rotate_z({-std::sin(p.pitch),0,std::cos(p.pitch)},p.heading);
        return {{"route",id},{"progress",progress},{"seconds",progress*route.duration},{"link",e.id},{"stage",e.name},
                {"position",xyz(p.origin)},{"pitch_deg",glm::degrees(p.pitch)},{"yaw_deg",glm::degrees(p.heading)},{"lift_delta",p.lift},
                {"pallet_base",xyz(p.origin+up*route.roller)},{"cargo_base",xyz(p.origin+up*(route.roller+route.deck))},
                {"revision",scene.revision}};
    }
    throw Error("PlanId","Unknown delivery route");
}

struct ValidationCache {
    std::mutex mutex;
    std::shared_ptr<const ValidationData> snapshot;
};

Facility::Facility():validation(std::make_shared<ValidationCache>()) {}

Json check_deliveries(const Scene& scene,const std::string& only,ValidationMode mode,bool metrics) {
    const auto& f=*scene.plan->facility;
    auto& cache=*f.validation;
    std::shared_ptr<const ValidationData> base;
    if (mode!=ValidationMode::full) {
        std::lock_guard lock(cache.mutex);
        base=cache.snapshot;
    }
    Evaluation eval(scene,std::move(base),metrics,only);
    const auto world=eval.space();
    Json result{{"revision",scene.revision},{"unit","m"},{"routes",Json::array()},{"stairs",Json::array()},
                {"cuts",f.cuts},{"bindings",f.ids},{"clear",true},{"coverage","stairs_and_declared_routes"}};
    for (const auto& stair : f.stairs) {
        auto check=eval.check("stairs",stair.id,stair,[&]{return check_stair(stair,f,world);});
        if (check.at("clear")==false) result["clear"]=false;
        result["stairs"].push_back(std::move(check));
    }
    for (const auto& trip : f.deliveries) if (only.empty() || only==trip.bay.route) {
        auto r=eval.check("routes",trip.bay.route,trip,[&]{
            return check_route(trip,f,world,eval.space(glm::radians(trip.bay.yaw)),scene.revision);
        });
        if (r.at("clear")==false) result["clear"]=false;
        result["routes"].push_back(std::move(r));
    }
    bool walk_selected=false;
    if (!f.walks.empty()) {
        result["walks"]=Json::array();
        result["coverage"]="stairs_and_declared_paths";
        for (const auto& path:f.walks) if (only.empty() || only==path.id) {
            std::vector<Stair> stairs;
            for (const auto& leg:path.legs) if (leg.kind=="stair") stairs.push_back(stair_for(f,leg));
            auto check=eval.check("walks",path.id,std::pair{path,std::move(stairs)},[&]{return check_path(path,f,world);});
            if (check.at("clear")==false) result["clear"]=false;
            result["walks"].push_back(std::move(check));
            walk_selected=true;
        }
    }
    if (f.station) check_station(*f.station,world,result,only,eval);
    if (!only.empty() && !walk_selected && result["routes"].empty() && (!result.contains("flights") || result["flights"].empty()))
        throw Error("PlanId","Unknown route");
    result["state"]=result["clear"]==false ? "conflict" : "clear";
    if (f.stairs.empty() && f.deliveries.empty() && f.walks.empty()) {result["state"]="not_run";result.erase("clear");}
    if (metrics) result["metrics"]=std::move(eval.stats);
    // Neither previews nor partial results may replace the document's complete baseline.
    if (only.empty() && mode==ValidationMode::normal) {
        std::lock_guard lock(cache.mutex);
        if (!cache.snapshot || cache.snapshot->revision<=scene.revision) cache.snapshot=std::move(eval.next);
    }
    return result;
}

Json sweep_box(const Scene& scene,dvec3 start,dvec3 end,dvec3 size,std::uint64_t ignore) {
    const auto shapes=solids(scene);
    if (ignore && std::ranges::none_of(shapes,[&](const Solid& s){return s.id==ignore;}))
        throw Error("ObjectNotFound","Unknown moving object");
    const auto hit=sweep(Space{shapes},start,end,size*.5,0.,ignore);
    const auto t=hit.solid ? hit.t : 1.;
    Json result{{"revision",scene.revision},{"clear",!hit.solid},{"fraction",t},
                {"centre",xyz(start+(end-start)*t)},{"distance_m",glm::length(end-start)*t}};
    if (hit.solid) result["hit"]={{"id",hit.solid->id},{"name",hit.solid->name}};
    return result;
}

Json section_segments(const Scene& scene,int axis,double coordinate,const std::string& component) {
    Json lines=Json::array();
    const auto shapes=solids(scene,component);
    if (!component.empty() && shapes.empty()) throw Error("PlanId","Section component not found");
    for (const auto& shape : shapes) for (const auto& tri : shape.surface->triangles) {
        const std::array<dvec3,3> points{tri.a,tri.b,tri.c};
        std::array<dvec3,2> hits;
        int n=0;
        for (int i=0;i<3;++i) {
            const auto a=points[i],b=points[(i+1)%3];
            if ((a[axis]<coordinate)==(b[axis]<coordinate)) continue;
            hits[n++]=a+(b-a)*((coordinate-a[axis])/(b[axis]-a[axis]));
        }
        if (n==2 && glm::distance(hits[0],hits[1])>1e-7) {
            if (lines.size()>=50000) throw Error("SectionLimit","Isolate one component");
            lines.push_back({{"id",shape.id},{"component",shape.name},{"a",xyz(hits[0])},{"b",xyz(hits[1])}});
        }
    }
    return {{"revision",scene.revision},{"axis",std::string(1,"xyz"[axis])},{"coordinate",coordinate},{"segments",lines}};
}

void display_delivery(Scene& scene,const Delivery& route,const LoadPose& pose,bool hide_roofs) {
    const auto& f=*scene.plan->facility;
    for (auto& obj : scene.objects) {
        if (obj.design && hide_roofs) {
            const auto role=obj.design->value("role","");
            if (role=="ceiling" || role=="rim" ||
                (role=="wall" && obj.position.z>route.legs.front().a.z+5.0)) obj.visible=false;
        }
        for (const auto& e : route.legs) if (e.kind=="lift" && obj.id==f.ids.at(e.id))
            obj.position.z+=static_cast<float>(pose.lift);
    }
    const auto add=[&](dvec3 size,dvec3 offset,vec3 color) {
        Object o;
        o.source="box";
        o.dimensions=vec3(size);
        o.mesh=std::make_shared<Mesh>(make_primitive({"box",o.dimensions}));
        o.material.color=color;
        o.rotation.y=static_cast<float>(-glm::degrees(pose.pitch));
        o.rotation.z=static_cast<float>(glm::degrees(pose.heading));
        o.position=vec3(pose.origin)+local_to_object(o,vec3(offset));
        update_pose_mesh(o);
        scene.objects.push_back(std::move(o));
    };
    add({route.pallet.x,route.pallet.y,route.deck},{0,0,route.roller+route.deck*.5},{.22f,.30f,.35f});
    const auto h=route.roller+route.deck+route.cargo.z*.5;
    add(route.cargo,{0,0,h},{.94f,.42f,.07f});
    for (double sign : {-1.,1.}) {
        add({.11,route.cargo.y+.06,route.cargo.z+.06},{sign*(route.cargo.x*.5-.10),0,h},{.21f,.31f,.37f});
        add({route.cargo.x-.4,.03,.13},{0,sign*route.cargo.y*.5,h+.65},{.96f,.86f,.57f});
    }
}
} // namespace meshshade
