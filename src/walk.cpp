// SPDX-License-Identifier: GPL-3.0-or-later
#include "walk.hpp"
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>
#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <fstream>
#include <limits>
#include <set>

namespace meshshade {
using cymcp::Json;
using XY = Walk::XY;

namespace {
void require(bool ok, const char* message) {
    if (!ok) throw std::runtime_error(message);
}
double number(const Json& value) {
    const double n = value.get<double>();
    require(std::isfinite(n) && std::abs(n) <= 100000, "Invalid walk coordinate");
    return n;
}
int index_of(const Json& j, int low, int high) {
    const double n = number(j);
    require(n >= low && n <= high && n == std::floor(n), "Invalid walk index");
    return int(n);
}
void append_unique(std::vector<std::string>& values, const std::string& s) {
    if (std::ranges::find(values, s) == values.end()) values.push_back(s);
}
} // namespace

int Walk::Lift::find(const std::string& region) const {
    for (int i=0; i<int(stops.size()); ++i) if (stops[i].region == region && serves(stops[i].z)) return i;
    return -1;
}

Walk::Walk(const std::filesystem::path& file) {
    std::ifstream input(file, std::ios::binary);
    auto read = [&](void* dest, std::size_t bytes) {
        require(bool(input.read(static_cast<char*>(dest), bytes)), "Fichier de visite absent ou incomplet");
    };
    char magic[8];
    read(magic, 8);
    const bool linked=std::string_view(magic,8)=="MSWALK02" || std::string_view(magic,8)=="MSWALK03";
    require(linked || std::string_view(magic,8) == "MSWALK01", "Unknown walk format");
    std::uint32_t length;
    read(&length, 4);
    require(length && length <= 8*1024*1024, "Invalid walk header");
    std::string header(length, ' ');
    read(header.data(), length);
    const auto doc = Json::parse(header);
    name = doc.at("name").get<std::string>(); source = doc.at("source").get<std::string>();
    const auto& g = doc.at("grid");
    map.w = index_of(g.at(0), 2, 8192);
    map.h = index_of(g.at(1), 2, 8192);
    map.scale = index_of(g.at(2), 1, 32);
    map.origin = {number(g.at(3)), number(g.at(4))};
    const auto bytes = (map.w*map.h+7)/8;
    require(doc.at("levels").size() <= 128 && bytes*doc.at("levels").size() <= 128*1024*1024, "Excessive walk masks");
    for (auto& level : doc.at("levels")) {
        auto& mask = map.levels[number(level)];
        require(mask.empty(), "Duplicate level");
        mask.resize(bytes);
        read(mask.data(), mask.size());
    }
    if (linked) read_layers(doc.at("layers"),input);
    const auto landing = [&](const Json& at, const Json& region) {
        Landing p{{number(at.at(0)),number(at.at(1))},number(at.at(2)),region.get<std::string>()};
        require(map.levels.contains(p.z) && map.cell(p.xy)>=0 && (linked || map.open(map.cell(p.xy),p.z)) &&
                !p.region.empty(), "Landing outside walkable floor");
        return p;
    };
    const auto& initial = doc.at("start");
    start = landing(initial, initial.at(3));
    start_yaw = number(initial.at(4));
    require(doc.at("lifts").size() <= 256 && doc.at("points").size() <= 8192, "Excessive walk graph");
    for (auto& item : doc.at("lifts")) {
        Lift l{item.at("name"), item.at("zone"), {}, 100001};
        require(item.at("access").size() <= 128, "Excessive lift stops");
        for (auto& stop : item.at("access")) {
            auto p = landing(stop.at(2), stop.at(1));
            require(l.find(p.region)<0 && p.z == number(stop.at(0)), "Invalid lift stop");
            if (!l.stops.empty()) require(glm::distance(p.xy,l.stops.front().xy)<.5, "Misaligned lift");
            l.stops.push_back(p);
            if (l.rest != 0) l.rest = p.z == 0 ? 0 : std::min(p.z, l.rest);
        }
        require(!l.stops.empty(), "Empty lift");
        lifts.push_back(std::move(l));
    }
    for (auto& item : doc.at("points")) {
        places.push_back({landing(item.at("at"),item.at("region")), item.at("name"), item.at("zone"),
                          item.at("kind"), glm::radians(number(item.at("yaw"))), item.value("area",false)});
        append_unique(zones, places.back().zone);
        append_unique(kinds, places.back().kind);
    }
    require(!places.empty(), "Empty walk");
    std::ranges::sort(kinds);

    // One copy per mesh part, shared across placements. UV + mask carry linear RGB, wear the finish.
    struct Packed { float x,y,z; unsigned char r,g,b,mode; };
    static_assert(sizeof(Packed)==16);
    struct Model { std::shared_ptr<Mesh> mesh; glm::vec3 center; float radius; int mode; };
    std::vector<Model> models;
    std::size_t total = 0;
    require(doc.at("meshes").size() <= 16384 && doc.at("instances").size() <= 32768, "Excessive walk geometry");
    for (auto& count : doc.at("meshes")) {
        const auto n = count.get<std::uint32_t>();
        total += n;
        require(n && !(n%3) && total<=8000000, "Invalid walk triangles");
        std::vector<Packed> data(n);
        read(data.data(), n*sizeof(Packed));
        auto mesh = std::make_shared<Mesh>();
        mesh->vertices.reserve(n);
        mesh->indices.reserve(n);
        glm::vec3 lo(1e6f), hi(-1e6f);
        for (auto v : data) {
            glm::vec3 p(v.x,v.y,v.z);
            require(glm::all(glm::lessThan(glm::abs(p),glm::vec3(1e5f))) && (v.mode<=4 || v.mode==6) && v.mode==data[0].mode, "Invalid walk vertex");
            lo = glm::min(lo,p); hi = glm::max(hi,p);
            mesh->indices.push_back(std::uint32_t(mesh->vertices.size()));
            mesh->vertices.push_back({p,{0,0,1},{v.r/255.f,v.g/255.f},v.b/255.f,float(v.mode)});
        }
        // Compute flat normals locally. Screen derivatives of metre-scale world
        // coordinates cause flickering panel seams close to walls far from zero.
        auto& v=mesh->vertices;
        for (std::size_t i=0;i<v.size();i+=3) {
            const auto face=glm::cross(v[i+1].position-v[i].position,v[i+2].position-v[i].position);
            if (glm::dot(face,face)>1e-18f)
                v[i].normal=v[i+1].normal=v[i+2].normal=glm::normalize(face);
        }
        models.push_back({mesh,(lo+hi)*.5f,glm::length(hi-lo)*.5f,data[0].mode});
    }
    require(input.peek()==std::char_traits<char>::eof(), "Trailing walk data");
    for (auto& item : doc.at("instances")) {
        const auto& m = models.at(index_of(item.at(0),0,int(models.size())-1));
        Object o;
        o.id = scene.objects.size()+1;
        o.mesh = m.mesh;
        o.position = glm::vec3(number(item.at(1)),number(item.at(2)),number(item.at(3)));
        o.rotation.z = float(number(item.at(4)));
        const auto angle = glm::radians(o.rotation.z);
        const auto c=std::cos(angle), s=std::sin(angle);
        const int lift = index_of(item.at(5),-1,int(lifts.size())-1);
        if (m.mode==1) o.decal.emplace(); // Transparent pass, depth tested after opaque surfaces.
        auto p = m.center;
        parts.push_back({{c*p.x-s*p.y,s*p.x+c*p.y,p.z},m.radius,lift,o.position.z,m.mode==4 || m.mode==3});
        scene.objects.push_back(std::move(o));
    }
    sky=doc.value("sky","")=="orbital";
    if (sky) {
        auto cube=std::make_shared<Mesh>(make_primitive({"box",{1400,1400,1400}}));
        for (auto& vertex:cube->vertices) vertex.wear=5;
        auto& background=scene.objects.emplace_back();
        background.id=scene.objects.size();
        background.mesh=cube;
    }
    scene.objects.emplace_back().id = parts.size()+1+int(sky); // Dynamic ground arrows.
    reset();
}

int Walk::Map::cell(XY p) const {
    auto q = glm::floor((p+origin)*scale+.5);
    return q.x>=0 && q.y>=0 && q.x<w && q.y<h ? int(q.y)*w+int(q.x) : -1;
}
XY Walk::Map::center(int i) const { return XY(i%w,i/w)/scale-origin; }
bool Walk::Map::open(int i, double z) const {
    const auto it=levels.find(z);
    return i>=0 && i<w*h && it!=levels.end() && (it->second[i/8] & (1<<(i%8)));
}

// Traverse every grid boundary, checking both neighbours at a diagonal corner.
bool Walk::Map::clear(XY a, XY b, double z) const {
    int i=cell(a), last=cell(b);
    if (!open(i,z) || !open(last,z)) return false;
    const XY d=b-a;
    const int sx=d.x<0 ? -1 : 1, sy=d.y<0 ? -1 : 1;
    const auto delta=glm::abs(d);
    const XY offset=center(i)-a;
    const double unit=1./scale;
    double x=(unit*.5+sx*offset.x)*delta.y, y=(unit*.5+sy*offset.y)*delta.x;
    while (i!=last) {
        const bool horizontal=i/w==last/w, vertical=i%w==last%w;
        if (!horizontal && !vertical && std::abs(x-y)<1e-9 &&
            (!open(i+sx,z) || !open(i+sy*w,z))) return false;
        if (horizontal || (!vertical && x<y)) { i+=sx; x+=unit*delta.y; }
        else { i+=sy*w; y+=unit*delta.x; }
        if (!open(i,z)) return false;
    }
    return true;
}

std::deque<XY> Walk::Map::route(XY a, XY b, double z) {
    if (clear(a,b,z)) return {b};
    int from=cell(a), goal=cell(b);
    if (!open(from,z) || !open(goal,z)) return {};
    if (queue.empty() || floor!=z || queue.front()!=goal) {
        parent.resize(w*h);
        for (auto i:queue) parent[i]=0;
        queue.assign(1,goal);
        floor=z; next=0; parent[goal]=5;
    }
    const auto& mask=levels.at(z);
    const int dirs[]={1,-1,w,-w};
    while (!parent[from] && next<queue.size()) {
        const int i=queue[next++];
        for (int k=0;k<4;++k) {
            const int j=i+dirs[k];
            if (j<0 || j>=w*h || (k<2 && i/w!=j/w) || parent[j] || !(mask[j/8] & (1<<(j%8)))) continue;
            parent[j]=static_cast<signed char>(k+1);
            queue.push_back(j);
        }
    }
    if (!parent[from]) return {};
    std::vector<XY> raw{a,center(from)};
    for (int i=from;i!=goal;) {
        i-=dirs[parent[i]-1];
        raw.push_back(center(i));
    }
    raw.push_back(b);
    std::deque<XY> out;
    // String-pull only across unobstructed segments, including the fractional first step.
    for (std::size_t i=0;i+1<raw.size();) {
        auto j=i+1;
        while (j+1<raw.size() && clear(raw[i],raw[j+1],z)) ++j;
        if (raw[j]!=raw[i]) out.push_back(raw[j]);
        i=j;
    }
    return out;
}

// Minimize transfers, then estimate walking distance to choose between equivalent shafts.
Walk::Leg Walk::next_leg(const Landing& end) const {
    struct Node { const Landing* at; int changes; double distance; Leg first; };
    std::vector<Node> queue{{&here,0,0,{}}};
    std::set<const Landing*> visited;
    while (!queue.empty()) {
        const auto best=std::ranges::min_element(queue,{},[&](const Node& n) {
            return std::pair{n.changes,n.distance+glm::distance(n.at->xy,end.xy)};
        });
        auto node=*best;
        queue.erase(best);
        if (!visited.insert(node.at).second) continue;
        if (node.at->region==end.region) return node.first;
        for (int i=0;i<int(lifts.size());++i) {
            const auto& lift=lifts[i];
            const int entrance=lift.find(node.at->region);
            if (entrance<0) continue;
            const auto distance=node.distance+glm::distance(node.at->xy,lift.stops[entrance].xy);
            for (int j=0;j<int(lift.stops.size());++j) {
                if (j==entrance || visited.contains(&lift.stops[j])) continue;
                queue.push_back({&lift.stops[j],node.changes+1,distance,node.changes ? node.first : Leg{i,j}});
            }
        }
    }
    throw std::runtime_error("Aucune liaison entre ces secteurs");
}

// Plan all pedestrian sections, including transfers that have not yet been reached.
// Test the preferred sequence first. When a corridor is sealed, remove that
// walking connection for this search and try the other lifts on the same deck.
void Walk::itinerary(const Landing& end) {
    struct Node { const Landing* at; std::vector<Leg> legs; double cost; };
    using Pair=std::pair<const Landing*,const Landing*>;
    std::set<Pair> unavailable;
    const auto free=[&](const Landing& p){return map.open(map.cell(p.xy),p.z);};
    if (!free(here) || !free(end)) {
        if (!free(here)) interrupted.emplace_back(here,here);
        if (!free(end)) interrupted.emplace_back(end,end);
        throw std::runtime_error("Départ ou destination obstrué");
    }
    for (;;) {
        std::vector<Node> queue{{&here,{},0}};
        std::set<const Landing*> visited;
        std::vector<Leg> sequence;
        while (!queue.empty()) {
            auto best=std::ranges::min_element(queue,{},[&](const Node& n) {
                return std::pair{n.legs.size(),n.cost+glm::distance(n.at->xy,end.xy)};
            });
            auto node=std::move(*best);
            queue.erase(best);
            if (!visited.insert(node.at).second) continue;
            if (node.at->region==end.region && !unavailable.contains({node.at,&end})) {
                sequence=std::move(node.legs); sequence.push_back({}); break;
            }
            for (int i=0;i<int(lifts.size());++i) {
                auto& lift=lifts[i];
                const int k=lift.find(node.at->region);
                if (k<0 || unavailable.contains({node.at,&lift.stops[k]})) continue;
                if (!free(lift.stops[k])) { interrupted.emplace_back(lift.stops[k],lift.stops[k]); continue; }
                for (int j=0;j<int(lift.stops.size());++j) {
                    const auto* to=&lift.stops[j];
                    if (k==j || !lift.serves(to->z) || visited.contains(to)) continue;
                    if (!free(*to)) { interrupted.emplace_back(*to,*to); continue; }
                    auto steps=node.legs;
                    steps.push_back({i,j});
                    queue.push_back({to,std::move(steps),node.cost+glm::distance(lift.stops[k].xy,node.at->xy)});
                }
            }
        }
        if (sequence.empty()) throw std::runtime_error("Aucun passage libre vers cette destination");
        const auto* from=static_cast<const Landing*>(&here);
        future.clear();
        for (auto step:sequence) {
            const auto* to=&end;
            if (step.lift>=0) {
                auto& l=lifts[step.lift];
                to=&l.stops.at(l.find(from->region));
            }
            auto points=map.route(from->xy,to->xy,from->z);
            if (points.empty()) {
                interrupted.emplace_back(*from,*to);
                unavailable.emplace(from,to);
                break;
            }
            future.push_back({*from,*to,step,std::move(points)});
            if (step.lift<0) {
                path=std::move(future.front().points);
                leg=future.front().transfer;
                future.pop_front();
                return;
            }
            from=&lifts[step.lift].stops[step.stop];
        }
    }
}

void Walk::cancel() {
    blocked=resume=false; future.clear(); interrupted.clear();
    following=false; arrived=false; target=-1; leg={};
    path.clear(); meters=0; status.clear(); ++route_version;
}
void Walk::reset() {
    cancel(); ride={}; here=start; altitude=here.z; yaw=start_yaw; pitch=-.07;
    stranded=layers && synced_revision!=UINT64_MAX && !safe_position(here);
    if (stranded) status="Départ bloqué. Choisir une destination libre.";
    picker=false; hud=true;
}
void Walk::jump(int index) {
    if (ride.lift>=0) return;
    cancel();
    const auto& place=places.at(index);
    if (!place.active || !map.open(map.cell(place.at.xy),place.at.z)) {
        status="Cette destination est obstruée"; return;
    }
    stranded=false;
    here=place.at; altitude=here.z; yaw=place.yaw; pitch=-.12;
}
void Walk::guide(int index, bool follow) {
    if (ride.lift>=0) return;
    cancel();
    try {
        const auto& end=places.at(index).at;
        require(places.at(index).active,"Destination indisponible sur ce pont");
        if (layers) itinerary(end);
        else {
            leg=next_leg(end);
            const auto& dest=leg.lift<0 ? end : lifts[leg.lift].stops.at(lifts[leg.lift].find(here.region));
            path=map.route(here.xy,dest.xy,here.z);
        }
        require(!path.empty(),"Passage inaccessible depuis cette position");
        target=index;
        last_route=here.xy;
        following=follow;
        refresh();
    } catch (const std::exception& e) {
        auto gaps=std::move(interrupted);
        cancel(); interrupted=std::move(gaps); status=e.what();
        if (layers) { target=index; blocked=true; resume=follow; last_route=here.xy; }
    }
}
void Walk::refresh() {
    auto p=here.xy;
    meters=0;
    for (auto q:path) { meters+=glm::distance(p,q); p=q; }
    if (leg.lift<0 && meters<=(following ? .001 : .65)) {
        if (following) yaw=places[target].yaw;
        following=false; arrived=true;
        path.clear(); meters=0;
    }
    ++route_version;
}
int Walk::nearby() const {
    if (ride.lift<0) for (int i=0;i<int(lifts.size());++i) {
        const int stop=lifts[i].find(here.region);
        if (stop<0) continue;
        auto& landing=lifts[i].stops[stop];
        if (landing.z==here.z && glm::distance(landing.xy,here.xy)<=2.2 && map.clear(here.xy,landing.xy,here.z)) return i;
    }
    return -1;
}
bool Walk::board(int index, int stop) {
    if (index<0 || index!=nearby() || stop<0 || stop>=int(lifts[index].stops.size())) return false;
    const auto& lift=lifts[index];
    const auto z=lift.stops[stop].z;
    if (!lift.serves(z)) { status="Arrêt hors service"; return false; }
    if (!map.open(map.cell(lift.stops[stop].xy),z)) { status="Arrêt obstrué"; return false; }
    if (z==here.z) return false;
    here.xy=lift.stops[lift.find(here.region)].xy;
    ride={index,stop,0,std::min(5.,.85+std::abs(z-here.z)*.048)/lift.speed};
    path.clear(); ++route_version;
    return true;
}

void Walk::tick(double dt, XY movement, bool fast) {
    if (ride.lift>=0) {
        const auto& next=lifts[ride.lift].stops[ride.stop];
        ride.elapsed+=dt;
        const double t=std::min(1.,ride.elapsed/ride.seconds);
        altitude=here.z+(next.z-here.z)*t*t*(3-2*t);
        if (t>=1) {
            if (!lifts[ride.lift].serves(next.z) || !map.open(map.cell(next.xy),next.z)) {
                altitude=here.z; ride={}; future.clear();
                if (!safe_position(here)) reset();
                status="Arrêt obstrué. Retour au palier.";
                if (target>=0) guide(target,following);
                return;
            }
            here=next; altitude=here.z; ride={}; ++rides;
            if (target>=0) {
                if (!future.empty() && future.front().from.xy==here.xy && future.front().from.z==here.z) {
                    path=std::move(future.front().points);
                    leg=future.front().transfer;
                    future.pop_front(); last_route=here.xy; refresh();
                } else guide(target,following);
                // Face the next leg after a guided transfer. Free visits retain their heading.
                if (!path.empty()) {
                    const auto bearing=path.front()-here.xy;
                    if (glm::length(bearing)>.01) {
                        yaw=std::atan2(bearing.y,bearing.x);
                        pitch=-.12;
                    }
                }
            }
        }
        return;
    }
    if (stranded) return;
    if (movement!=XY{}) {
        following=false;
        resume=false;
        const XY front(std::cos(yaw),std::sin(yaw));
        auto delta=(front*movement.x+XY(front.y,-front.x)*movement.y)*(dt*(fast ? 7.5 : 2.25)/std::max(1.,glm::length(movement)));
        const int n=std::max(1,int(std::ceil(glm::length(delta)*map.scale*2)));
        delta/=double(n);
        auto before=here.xy;
        for (int step=0;step<n;++step) {
            if (map.clear(here.xy,here.xy+delta,here.z)) here.xy+=delta;
            else {
                ++collisions;
                for (auto slide:{XY(delta.x,0),XY(0,delta.y)})
                    if (map.clear(here.xy,here.xy+slide,here.z)) here.xy+=slide;
            }
        }
        walked+=glm::distance(before,here.xy);
        if (target>=0 && before!=here.xy) {
            if (blocked) {
                if (glm::distance(last_route,here.xy)>2.) guide(target,false);
            } else if (arrived) {
                if (glm::distance(here.xy,places[target].at.xy)>.9) guide(target,false);
            } else if (path.empty() || glm::distance(last_route,here.xy)>2. || !map.clear(here.xy,path.front(),here.z)) guide(target,false);
            else {
                while (path.size()>1 && map.clear(here.xy,path[1],here.z)) path.pop_front();
                refresh();
            }
        }
    } else if (following) {
        double remaining=dt*(fast ? 14. : 5.5);
        while (remaining>0 && !path.empty()) {
            const XY delta=path.front()-here.xy;
            const double length=glm::length(delta), step=std::min(length,remaining);
            const auto next=length<=remaining ? path.front() : here.xy+delta*(step/length);
            if (!map.clear(here.xy,next,here.z)) { guide(target,false); status="Trajet à reprendre"; return; }
            if (length>.001) {
                const double turn=std::atan2(delta.y,delta.x)-yaw;
                yaw+=std::atan2(std::sin(turn),std::cos(turn))*std::min(1.,dt*9.);
                pitch+=(-.12-pitch)*std::min(1.,dt*7.);
            }
            here.xy=next; remaining-=step; walked+=step;
            if (step==length) path.pop_front();
        }
        refresh();
        if (path.empty() && leg.lift>=0 && !board(leg.lift,leg.stop)) {
            following=false; status="Rejoindre le centre de la cabine";
        }
    }
}

// World-space markings share the depth buffer with the architecture.
void Walk::trail() {
    if (drawn_version==route_version) return;
    drawn_version=route_version;
    auto mesh=std::make_shared<Mesh>();
    auto a=here.xy;
    double budget=70;
    for (auto b:path) {
        const double length=glm::distance(a,b);
        if (length<.001) continue;
        auto tangent=(b-a)/length;
        auto point=[&](double x,double y) {
            return glm::vec3(a+tangent*x+XY(-tangent.y,tangent.x)*y,here.z+.263);
        };
        auto add=[&](glm::vec3 p) {
            mesh->indices.push_back(std::uint32_t(mesh->vertices.size()));
            mesh->vertices.push_back({p,{0,0,1},{1,.74f},.23f,3});
        };
        auto quad=[&](auto p,auto q,auto r,auto s) { add(p); add(q); add(r); add(p); add(r); add(s); };
        const double len=std::min(budget,length);
        quad(point(0,-.045),point(len,-.045),point(len,.045),point(0,.045));
        for (double t=.7;t<len;t+=2.5) for (double k:{-1.,1.})
            quad(point(t,0),point(t-.31,k*.28),point(t-.45,k*.28),point(t-.14,0));
        a=b;
        if ((budget-=length)<=0) break;
    }
    auto& o=scene.objects.back();
    o.mesh=mesh; o.visible=!mesh->indices.empty();
}

// A small separable blur of the nearby mask supplies soft contact shadows.
// Refresh only when crossing to another deck or approaching the edge of the patch.
void Walk::light_floor() {
    constexpr int n=256;
    if (!lighting.empty() && light_level==here.z && glm::distance(light_center,here.xy)*map.scale<32) return;
    light_center=map.center(map.cell(here.xy));
    light_level=here.z;
    const int origin=map.cell(light_center);
    const auto& mask=map.levels.at(here.z);
    lighting.assign(1+n*n/4,{});
    lighting[0]=glm::vec4(light_center-XY(n/2)/map.scale,map.scale,n);
    std::vector<float> grid(n*n), temp(n*n);
    for (int j=0;j<n;++j) for (int i=0;i<n;++i) {
        const int x=origin%map.w+i-n/2, y=origin/map.w+j-n/2;
        if (x<0 || y<0 || x>=map.w || y>=map.h) continue;
        const int id=y*map.w+x;
        grid[j*n+i]=(mask[id/8] & (1<<(id%8))) ? 1.f : 0.f;
    }
    auto blur=[](const float* a,int step) {
        return (a[0]*20+(a[-step]+a[step])*15+(a[-2*step]+a[2*step])*6+a[-3*step]+a[3*step])/64;
    };
    for (int i=3;i<n*n-3;++i) temp[i]=blur(&grid[i],1);
    for (int i=3*n;i<n*n-3*n;++i) lighting[1+i/4][i%4]=blur(&temp[i],n);
    // The renderer reserves UINT64_MAX for uninitialized frame and material buffers.
    static std::atomic_uint64_t revision{UINT64_MAX-1};
    scene.revision=scene.display_revision=revision--;
}

ViewCamera Walk::camera(float aspect) {
    trail();
    light_floor();
    const glm::vec3 eye(here.xy,altitude+eyes);
    if (sky) scene.objects[parts.size()].position=eye;
    const glm::vec3 forward(std::cos(yaw)*std::cos(pitch),std::sin(yaw)*std::cos(pitch),std::sin(pitch));
    const auto side=glm::normalize(glm::cross(forward,glm::vec3(0,0,1)));
    const auto up=glm::cross(side,forward);
    auto projection=glm::perspectiveRH_ZO(glm::radians(68.f),aspect,1250.f,.045f);
    projection[1][1]*=-1;
    for (std::size_t i=0;i<parts.size();++i) {
        auto& o=scene.objects[i];
        const auto& part=parts[i];
        if (part.hidden) { o.visible=false; continue; }
        if (part.lift>=0) {
            auto& lift=lifts[part.lift];
            const bool moving=part.lift==ride.lift;
            if (!moving && !lift.serves(here.z)) { o.visible=false; continue; }
            const auto z=moving ? altitude : lift.find(here.region)>=0 ? here.z : lift.rest;
            o.position.z=part.base+float(z-lift.rest);
        }
        const auto d=o.position+part.center-eye;
        const float depth=glm::dot(d,forward), r=part.radius;
        const float half=std::max(0.f,depth+r)*.675f;
        o.visible=depth>=-r && depth<=550+r && std::abs(glm::dot(d,side))<=half*aspect+r &&
            std::abs(glm::dot(d,up))<=half+r && (!part.detail || glm::length(d)<75+r);
        if (o.visible && o.decal) o.decal->order=-int(glm::length(d)*100);
    }
    return {eye,projection*glm::lookAtRH(eye,eye+forward,up),false,lighting};
}

// Sample static slabs and moving platforms separately so an open landing
// never disguises an uncut slab or an incorrectly placed cabin.
bool Walk::slab_at(XY point,double z,bool platform) const {
    for (std::size_t i=0;i<parts.size();++i) {
        const auto& part=parts[i]; const auto& o=scene.objects[i];
        if (part.hidden || part.detail || (part.lift>=0)!=platform || !o.mesh ||
            glm::distance(glm::dvec3(point,z),glm::dvec3(o.position+part.center))>part.radius+.2) continue;
        auto rot=object_orientation(o.rotation);
        for (std::size_t j=0;j+2<o.mesh->indices.size();j+=3) {
            XY q[3];
            bool horizontal=true;
            for (int k=0;k<3;++k) {
                auto p=rot*(o.scale*o.mesh->vertices[o.mesh->indices[j+k]].position)+o.position;
                if (std::abs(p.z-z)>.075) { horizontal=false; break; }
                q[k]=XY(p)-point;
            }
            if (!horizontal) continue;
            const auto cross=[](XY a,XY b){return a.x*b.y-a.y*b.x;};
            double a=cross(q[0],q[1]),b=cross(q[1],q[2]),c=cross(q[2],q[0]);
            if (std::abs(a+b+c)>1e-8 && (std::min({a,b,c})>=-1e-6 || std::max({a,b,c})<=1e-6)) return true;
        }
    }
    return false;
}

// Independent geometry probe. Intersect the actual scene triangles with the
// requested height, then look for a face within five centimetres of the point.
bool Walk::wall_at(XY point,double z) const {
    for (std::size_t i=0;i<parts.size();++i) {
        const auto& part=parts[i]; const auto& o=scene.objects[i];
        if (part.hidden || part.detail || part.lift>=0 || !o.mesh ||
            glm::distance(glm::dvec3(point,z),glm::dvec3(o.position+part.center))>part.radius+.1) continue;
        auto rot=object_orientation(o.rotation);
        for (std::size_t j=0;j+2<o.mesh->indices.size();j+=3) {
            glm::dvec3 v[3];
            for (int k=0;k<3;++k) v[k]=rot*(o.scale*o.mesh->vertices[o.mesh->indices[j+k]].position)+o.position;
            XY hit[2];
            int n=0;
            for (int k=0;k<3;++k) {
                const auto a=v[k],b=v[(k+1)%3];
                if ((a.z>z)!=(b.z>z)) hit[n++]=XY(a+(b-a)*((z-a.z)/(b.z-a.z)));
            }
            if (n==2) {
                auto d=hit[1]-hit[0];
                if (glm::distance(point,hit[0]+d*std::clamp(glm::dot(point-hit[0],d)/std::max(glm::dot(d,d),1.e-16),0.,1.))<.05) return true;
            }
        }
    }
    return false;
}

Json Walk::report() const {
    return {{"sync",sync_report()},{"blocked",blocked},{"stranded",stranded},
        {"destination",target<0 ? Json(nullptr) : Json::array({places[target].at.xy.x,places[target].at.xy.y,places[target].at.z})},
        {"layout_open",furnishing},{"selected_item",chosen},{"ride_seconds",ride.seconds},
        {"levels_open",building_panel},{"structure_key",structure_key},{"edit_error",edit_error},
        {"contour_level",outline.level},{"contour_ring",outline.ring},{"contour_vertex",outline.vertex},
        {"walls_open",outline.walls},{"wall_selected",outline.selection},{"hull_tab",outline.hull},
        {"profile_open",outline.shaping},{"curve",outline.curve},{"knot",outline.knot},
        {"sculpt_open",outline.sculpture.show},{"sculpt_vertex",outline.sculpture.vertex},
            {"topology_mode",outline.sculpture.mode},{"topology_face",outline.sculpture.face},
            {"integrity_issue",outline.sculpture.issue},
            {"integrity",outline.sculpture.mode==4 && outline.sculpture.audit.contains("summary")?
                outline.sculpture.audit.at("summary"):Json(nullptr)},
            {"topology_vertices",{outline.sculpture.points[0],outline.sculpture.points[1],outline.sculpture.points[2]}},
        {"x",here.xy.x},{"y",here.xy.y},{"level",here.z},{"altitude",altitude},{"eye",altitude+eyes},
        {"region",here.region},{"yaw",yaw},{"pitch",pitch},{"nearby",nearby()},{"riding",ride.lift},
        {"target",target<0 ? "" : places[target].name},{"following",following},{"arrived",arrived},
        {"picker",picker},{"hud",hud},{"leg",leg.lift},{"left",meters},{"walked",walked},
        {"rides",rides},{"collisions",collisions},{"status",status},{"free",map.open(map.cell(here.xy),here.z)}};
}

Json Walk::verify() {
    std::set<std::string> regions;
    int pairs=0, segments=0, barriers=0;
    for (int i=0;i<int(lifts.size());++i) {
        const auto& lift=lifts[i];
        for (auto& p:lift.stops) {
            if (!lift.serves(p.z)) continue;
            regions.insert(p.region);
            for (int j=0;j<int(lift.stops.size());++j) {
                here=p; altitude=p.z;
                const auto& q=lift.stops[j];
                if (!lift.serves(q.z)) { require(!board(i,j),"Closed stop accepted"); continue; }
                if (q.z==p.z) { require(!board(i,j),"Stationary lift accepted"); continue; }
                require(board(i,j),"Boarding failed");
                tick(ride.seconds*.5,{1,0});
                require(std::abs(altitude-(q.z+p.z)*.5)<.001 && here.xy==p.xy,"Invalid lift motion");
                tick(ride.seconds);
                require(here.region==q.region && here.z==q.z && here.xy==q.xy,"Invalid landing");
                ++pairs;
            }
        }
    }
    rides=0;
    for (int i=0;i<int(places.size());++i) {
        reset();
        require(!board(nearby(),-1),"Invalid stop accepted");
        guide(i,true);
        int limit=30000;
        while (following && --limit>0) {
            if (ride.lift<0) {
                auto p=here.xy;
                for (auto q:path) {
                    require(map.clear(p,q,here.z),"Path crossed a barrier");
                    p=q;
                }
                ++segments;
            }
            do {
                tick(.08,{},true);
                require(map.open(map.cell(here.xy),here.z),"Walk outside grid");
            } while (following && ride.lift<0 && --limit>0);
            while (ride.lift>=0) tick(.08);
        }
        const auto& p=places[i].at;
        if (!arrived || here.region!=p.region || here.z!=p.z || glm::distance(here.xy,p.xy)>.002)
            throw std::runtime_error("Unreachable destination: "+places[i].zone+" / "+places[i].name+" "+status);
        // Deliberately drive through the nearest barrier, including with a long time step.
        cancel();
        const auto before=collisions;
        for (int j=0;j<600 && collisions==before;++j) tick(.12,{1,0},true);
        require(map.open(map.cell(here.xy),here.z),"Free walk breached floor");
        if (collisions>before) ++barriers;
    }
    require(barriers==int(places.size()),"Collision test did not reach a barrier");
    return {{"name",name},{"source",source},{"levels",map.levels.size()},{"regions",regions.size()},
        {"destinations",places.size()},{"lifts",lifts.size()},{"pairs",pairs},{"segments",segments},
        {"rides",rides},{"collision_tests",barriers},{"eye_height_m",eyes},{"grid_m",1./map.scale}};
}
} // namespace meshshade
