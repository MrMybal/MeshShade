// SPDX-License-Identifier: GPL-3.0-or-later
#include "meshshade/construction.hpp"
#include "meshshade/session.hpp"
#include "meshshade/bim.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <set>
#include <numbers>
#include <glm/geometric.hpp>

namespace meshshade {
namespace {
using namespace construction;
using Bindings = std::map<std::string,std::uint64_t>;
struct Builder final : Layout {
    Scene& scene;
    std::atomic<std::uint64_t>* allocate;
    const Bindings& bindings;
    Builder(Scene& target, const Json& definition, std::atomic<std::uint64_t>* next,
            const Bindings& ids, Facility& data)
        : Layout(definition,data), scene(target), allocate(next), bindings(ids) {}
    std::map<std::string, const Json*> elements;
    std::map<std::string, FreightLeg> links;

    const Json& element(const std::string& key) const {
        auto i = elements.find(key);
        need(i != elements.end(), "Missing plan reference: " + key);
        return *i->second;
    }
    double level(const std::string& key) const {
        auto i = f.levels.find(key);
        need(i != f.levels.end(), "Missing level: " + key);
        return i->second;
    }

    Object& put(const std::string& key, const std::string& group, const std::string& role, Mesh mesh,
                dvec3 position, vec3 tint, Json design = Json::object()) override {
        need(!mesh.vertices.empty() && !f.ids.contains(key), "Duplicate or empty component: " + key);
        auto it = bindings.find(key);
        if (!allocate) need(it != bindings.end(), "Missing binding: " + key);
        const auto id = allocate ? (*allocate)++ : it->second;
        need(id && id <= 9007199254740991ULL, "Bad binding");
        f.ids.emplace(key,id);
        auto found = std::ranges::find(scene.objects, id, &Object::id);
        if (found == scene.objects.end()) {
            need(scene.objects.size() < 512, "Construction exceeds the scene object limit");
            auto& obj = scene.objects.emplace_back();
            obj.name = key;
            obj.group = group;
            obj.material.color = tint;
            obj.material.metallic = .16f;
            obj.material.roughness = .62f;
            obj.id = id;
            found = scene.objects.end()-1;
        }
        auto& obj = *found;
        obj.source = "bim";
        obj.position = vec3(position);
        vec3 lo = mesh.vertices.front().position, hi = lo;
        for (const auto& v : mesh.vertices) {
            lo = glm::min(lo, v.position);
            hi = glm::max(hi, v.position);
        }
        obj.dimensions = hi - lo;
        design["component"] = key;
        design["role"] = role;
        if (!design.contains("class")) design["class"] = role == "wall" ? "IfcWall" : "IfcBuildingElementProxy";
        if (!design.contains("parametric")) design["parametric"] = false;
        obj.sockets.clear();
        // Keep shared meshes on unaffected branches, including while dragging a jamb.
        if (!obj.mesh || obj.mesh->indices != mesh.indices ||
            !std::ranges::equal(obj.mesh->vertices, mesh.vertices, [](const auto& a, const auto& b) {
                return a.position == b.position && a.normal == b.normal && a.uv == b.uv;
            })) {
            obj.mesh = std::make_shared<const Mesh>(std::move(mesh));
            obj.pose_mesh.reset();
        }
        if (!obj.design || *obj.design != design) obj.design = std::make_shared<const Json>(std::move(design));
        return obj;
    }

    void slab(const std::string& key, const std::string& group, Rect b, double base, double thick, bool ceiling) {
        Json holes = Json::array();
        for (const auto& r : spec.at("reservations")) {
            const auto v = rect(r.at("bounds"));
            if (level(r.at("lower")) >= base + thick - 1e-6 ||
                level(r.at("upper")) + number(r.at("clear_above"),0) <= base + 1e-6) continue;
            const double x = std::max(b.x,v.x), y = std::max(b.y,v.y);
            const double w = std::min(b.z,v.z)-x, h = std::min(b.w,v.w)-y;
            if (w <= 1e-6 || h <= 1e-6) continue;
            holes.push_back({{"id",holes.size()+1},{"offset",x-b.x},{"sill",y-b.y},{"width",w},{"height",h}});
            f.cuts.push_back({{"slab",key},{"reservation",r.at("id")},{"bounds",{x,y,x+w,y+h}},{"z",{base,base+thick}}});
        }
        auto m = *wall_mesh(vec3(b.z-b.x, thick, b.w-b.y), holes);
        horizontal(m);
        put(key,group,ceiling ? "ceiling" : "floor",std::move(m),{(b.x+b.z)*.5,(b.y+b.w)*.5,base+thick*.5},
            ceiling ? ivory : steel, {{"class","IfcSlab"},{"holes",holes}});
    }

    double span(const Json& item, double minimum, double maximum) const {
        if (!item.contains("upper")) return number(item.at("height"),minimum,maximum);
        need(!item.contains("height"),"Use a fixed height or an upper level, not both");
        return number(level(item.at("upper"))-level(item.at("level"))-number(item.value("top_inset",0.),0),
                      minimum,maximum);
    }

    // Ordinary partitions and facades can host multiple openings with no transport network.
    void partitions(const std::set<std::string>& docks) {
        std::set<std::string> hosts;
        for (const auto& w:spec.at("walls")) {
            const auto key=w.at("id").get<std::string>();
            hosts.insert(key);
            if (docks.contains(key)) continue;
            const auto& a=w.at("start_xy");
            const auto& b=w.at("end_xy");
            need(a.is_array() && b.is_array() && a.size()==2 && b.size()==2,"Invalid wall ends");
            const auto x=number(a[0]),y=number(a[1]),dx=number(b[0])-x,dy=number(b[1])-y;
            const bool along_y=dx==0;
            need((along_y && dy>0) || (!dy && dx>0),"Wall axis must run along positive X or Y");
            const double length=number(dx+dy,.05,10000),z=level(w.at("level"));
            const double h=span(w,.1,300),t=number(w.at("thickness"),.02,3);
            const auto size=along_y ? vec3(t,length,h) : vec3(length,t,h);
            Json holes=Json::array();
            for (const auto& o:spec.at("openings")) if (o.at("host")==key) {
                const double width=number(o.at("width"),.001,length),centre=number(o.at("center_from_start"),0,length);
                need(!o.contains("open"),"A clear opening has no shutter");
                holes.push_back({{"id",holes.size()+1},{"name",o.at("id")},{"offset",centre-width*.5},
                    {"width",width},{"sill",number(o.at("sill"),0,h)},{"height",number(o.at("height"),.001,h)}});
            }
            auto& obj=put(key,"Walls/"+w.at("level").get<std::string>(),"wall",*wall_mesh(size,holes,along_y),
                {x+dx*.5,y+dy*.5,z+h*.5},ivory,{{"axis",along_y?"y":"x"},{"parametric",true},{"openings",holes},
                {"storey",{{"name",w.at("level")},{"elevation",z}}}});
            for (const auto& hole:holes) {
                const auto offset=hole.at("offset").get<double>()+(hole.at("width").get<double>()-length)*.5;
                const auto sill=hole.at("sill").get<double>()-h*.5;
                obj.sockets.push_back({hole.at("name"),"opening","neutral",
                    along_y?vec3(0,offset,sill):vec3(offset,0,sill),along_y?vec3(-1,0,0):vec3(0,1,0),{0,0,1}});
            }
        }
        for (const auto& o:spec.at("openings")) {
            const std::string id=o.at("id"),host=o.at("host");
            need(hosts.contains(host),"Unbound opening "+id);
            if (docks.contains(host))
                need(std::ranges::any_of(f.deliveries,[&](const Delivery& d){return d.bay.opening==id && d.bay.wall==host;}),
                     "Extra opening on a freight wall");
        }
    }

    void circulation() {
        if (!spec.contains("walks")) return;
        for (const auto& item:spec.at("walks")) {
            auto& path=f.walks.emplace_back();
            path.id=item.at("id");
            path.name=item.value("name",path.id);
            path.width=number(item.at("width"),.2,20);
            path.height=number(item.at("height"),.5,10);
            const auto& points=item.at("points");
            need(points.is_array() && points.size()>=2 && points.size()<=128 &&
                 points.front().is_array() && points.back().is_array(),"Expected a walking route between two landings");
            std::string storey;
            dvec3 pos{};
            auto advance=[&](dvec3 to) {
                if (!storey.empty() && glm::distance(pos,to)>.0001)
                    path.legs.push_back({path.id+"."+std::to_string(path.legs.size()),"walk","",pos,to,path.width});
                pos=to;
            };
            for (const auto& pt:points) {
                if (pt.is_array()) {
                    need(pt.size()==3,"Walk point requires X, Y and level ID");
                    const std::string name=pt.at(2);
                    need(storey.empty() || storey==name,"Use a stair to change walking levels");
                    advance({number(pt[0]),number(pt[1]),level(name)});
                    storey=name;
                } else {
                    const std::string key=pt.at("stair");
                    const auto stair=std::ranges::find(f.stairs,key,&Stair::id);
                    need(stair!=f.stairs.end(),"Unknown stair "+key);
                    const auto& ref=element(key);
                    const bool up=ref.at("lower")==storey;
                    need(up || ref.at("upper")==storey,"Stair does not serve this level");
                    const auto bottom=stair->first-dvec3(.1,0,0);
                    const auto top=stair->first+dvec3(stair->steps*stair->tread+.1,0,stair->steps*stair->rise);
                    advance(up?bottom:top);
                    storey=ref.at(up?"upper":"lower");
                    path.legs.push_back({key,"stair","",pos,up?top:bottom,path.width});
                    pos=path.legs.back().b;
                }
            }
            need(!path.legs.empty(),"Empty walking route");
        }
    }

    void construction() {
        for (const auto& l : spec.at("levels")) f.levels.emplace(l.at("id"),number(l.at("elevation")));
        for (const auto& r : spec.at("reservations")) {
            const auto id = r.at("id").get<std::string>();
            const auto b = rect(r.at("bounds"));
            const double low = level(r.at("lower")), high = level(r.at("upper"));
            need(high > low, "Reservation levels out of order");
            if (r.at("kind") == "shaft") continue;
            need(r.at("kind") == "stair" && r.at("steps").is_number_integer(), "Expected a shaft or a stair");
            const auto count = static_cast<int>(number(r.at("steps"),2,128));
            const double run = (b.z-b.x)/count, rise = (high-low)/count, width = b.w-b.y;
            need(run >= .05 && rise >= .01 && width > .5, "Invalid stair pitch or width");
            f.stairs.push_back({id,{b.x,(b.y+b.w)*.5,low},width,run,rise,number(r.at("headroom"),.5,10),count});
            // Triangulate on the integer lattice first. Rounding the rise before
            // clipping ears can turn collinear stair corners into sliver triangles.
            std::vector<vec2> profile{{0,0}};
            for (int i=0;i<count;++i) {
                profile.emplace_back(i,i+1);
                profile.emplace_back(i+1,i+1);
            }
            profile.emplace_back(count,0);
            auto mesh = extrude(std::move(profile),width);
            for (auto& v : mesh.vertices) {
                v.position=vec3(v.position.x*run,-v.position.z,v.position.y*rise);
                v.normal=glm::normalize(vec3(v.normal.x/run,-v.normal.z,v.normal.y/rise));
            }
            const std::string group = "Access/" + id;
            put(id,group,"stair",std::move(mesh),{b.x,(b.y+b.w)*.5,low},ivory,
                {{"class","IfcStairFlight"},{"steps",count},{"rise",rise},{"tread",run}});
            Mesh guard;
            for (double y : {.045,width-.045}) {
                for (int i=0;i<count;i+=2)
                    add_box(guard,{.055,.055,1.05},{(i+.5)*run,y,(i+1)*rise+.525});
                auto rail = box({b.z-b.x,.065,.075});
                const auto first = static_cast<unsigned>(guard.vertices.size());
                for (auto v : rail.vertices) {
                    v.position.x += static_cast<float>((b.z-b.x)*.5);
                    v.position.y += static_cast<float>(y);
                    v.position.z += static_cast<float>(1.05 + rise*(v.position.x/run+.5));
                    v.normal = glm::normalize(v.normal - vec3(static_cast<float>(rise/run)*v.normal.z,0,0));
                    guard.vertices.push_back(v);
                }
                for (auto n : rail.indices) guard.indices.push_back(first+n);
            }
            put(id+".guards",group,"guard",std::move(guard),{b.x,b.y,low},saffron);
            Mesh rim;
            const auto length=b.z-b.x;
            const int bays=std::clamp(static_cast<int>(std::ceil(length/1.1)),1,128);
            for (double y : {-.055,width+.055}) {
                for (int i=0;i<=bays;++i)
                    add_box(rim,{.065,.065,1.05},{length*i/bays,y,.525});
                for (double z : {.55,1.05}) add_box(rim,{length,.065,.065},{length*.5,y,z});
            }
            for (double z : {.55,1.05}) add_box(rim,{.065,width+.11,.065},{-.055,width*.5,z});
            put(id+".rim",group,"rim",std::move(rim),{b.x,b.y,high},saffron);
        }
        for (const auto& room : spec.at("rooms")) {
            const auto id = room.at("id").get<std::string>();
            const auto b = rect(room.at("bounds"));
            const double z = level(room.at("level")), h = span(room,.5,300);
            const double t = number(room.at("thickness"),.02,3);
            const auto group = "Rooms/" + id;
            if (room.value("floor",true)) slab(id+".floor",group,b,z-t,t,false);
            if (room.value("ceiling",true)) slab(id+".ceiling",group,b,z+h,t,true);
            for (const auto& side : room.at("sides")) {
                const bool along = side == "north" || side == "south";
                need(along || side == "east" || side == "west", "Unknown room side");
                const double x = along ? (b.x+b.z)*.5 : side == "west" ? b.x-t*.5 : b.z+t*.5;
                const double y = !along ? (b.y+b.w)*.5 : side == "south" ? b.y-t*.5 : b.w+t*.5;
                put(id+"."+side.get<std::string>(),group,"wall",
                    box(along ? dvec3{b.z-b.x,t,h} : dvec3{t,b.w-b.y,h}),{x,y,z+h*.5},ivory);
            }
        }
        for (const auto& s : spec.at("slabs")) {
            const double t = number(s.at("thickness"),.02,10);
            slab(s.at("id"),"Decks",rect(s.at("bounds")),level(s.at("level"))-t,t,false);
        }
        for (const auto& p : spec.at("profiles")) {
            std::vector<vec2> outline;
            const auto& points = p.at("outline");
            need(points.is_array() && points.size() <= 256, "Invalid outline");
            for (const auto& v : points) {
                need(v.is_array() && v.size()==2, "Expected profile XY");
                outline.emplace_back(number(v[0]),number(v[1]));
            }
            const std::string axis=p.value("axis","z"),role=p.value("role","profile");
            need(axis=="x" || axis=="y" || axis=="z","Invalid profile extrusion axis");
            need(role=="profile" || role=="cladding" || role=="fixture" || role=="roof","Invalid profile role");
            need(axis=="z" || !p.contains("upper"),"Horizontal extrusion requires a length");
            const double h=span(p,.005,300);
            auto mesh=extrude(std::move(outline),h);
            auto orient=[&](vec3 v) {
                return axis=="x"?vec3(v.z,v.x,v.y):axis=="y"?vec3(v.x,-v.z,v.y):v;
            };
            for (auto& v:mesh.vertices) {
                v.position=orient(v.position);
                v.normal=orient(v.normal);
            }
            vec3 tint=steel;
            if (p.contains("color")) {
                const auto& rgb=p.at("color");
                need(rgb.is_array() && rgb.size()==3,"Expected linear RGB");
                for (int j=0;j<3;++j) tint[j]=static_cast<float>(number(rgb[j],0,1));
            }
            const auto pos=dvec3(number(p.at("x")),number(p.at("y")),level(p.at("level"))+number(p.value("z",0.)));
            auto& member=put(p.at("id"),p.contains("role")?"Structure/"+p.at("level").get<std::string>():"Structure",role,std::move(mesh),
                pos+(axis=="z"?dvec3(0,0,h*.5):axis=="y"?dvec3(0,h*.5,0):dvec3(h*.5,0,0)),tint);
            if (p.contains("repeat")) {
                const auto& repeat=p.at("repeat");
                const auto& step=repeat.at("step");
                need(repeat.at("count").is_number_integer() && step.is_array() && step.size()==3,"Invalid profile array");
                member.array_count=static_cast<unsigned>(number(repeat.at("count"),2,32));
                for (int i=0;i<3;++i) member.array_step[i]=static_cast<float>(number(step[i]));
                need(glm::length(member.array_step)>.001f,"Zero profile spacing");
            }
        }
    }

    dvec3 node(const std::string& key) const {
        const auto& n = element(key);
        return {number(n.at("x")),number(n.at("y")),level(n.at("level"))};
    }

    void conveyor(const FreightLeg& seg) {
        const auto delta = seg.b-seg.a;
        const auto& id = seg.id;
        const double w = seg.width;
        const std::string group = "Freight/" + id;
        if (seg.kind == "align") return;
        if (seg.kind == "lift") {
            std::vector<vec2> rim;
            for (int i=0;i<48;++i) rim.emplace_back(w*.5*std::cos(i*std::numbers::pi/24), w*.5*std::sin(i*std::numbers::pi/24));
            auto& platform = put(id,group,"lift",extrude(std::move(rim),.8),seg.a+dvec3(0,0,seg.offset-.30),saffron);
            platform.sockets.push_back({"deck","freight","neutral",{0,0,.4f},{0,0,1},{0,1,0}});
            return;
        }
        const bool longitudinal = delta.x != 0;
        const auto& source = element(seg.from);
        const auto& target = element(seg.to);
        const auto trim=[&](const Json& n) {
            return number(n.value(longitudinal ? "trim_x" : "trim_y",0.),0)
                - number(n.value("extension",0.),0,20);
        };
        const double trim0=trim(source),trim1=trim(target);
        const double length = std::abs(longitudinal ? delta.x : delta.y)-trim0-trim1;
        const double slope = delta.z / (longitudinal ? delta.x : delta.y);
        need(length > .1 && std::abs(slope) < .3, "Unsupported conveyor grade");
        const auto size = [&](double along, double across, double height) {
            return longitudinal ? dvec3(along,across,height) : dvec3(across,along,height);
        };
        Mesh body, rollers, edges;
        add_box(body,size(length,w,.38),{0,0,-.178});
        const int count = std::clamp(static_cast<int>(std::ceil(length/1.35)),1,512);
        for (int i=0;i<count;++i)
            add_box(rollers,size(.56*length/count,w-.40,.088),size((i+.5)*length/count-length*.5,0,.056));
        for (double sign : {-1.,1.}) add_box(edges,size(length,.13,.09),size(0,sign*(w*.5-.09),.045));
        const auto mid = (seg.a+seg.b)*.5 + delta*((trim0-trim1)*.5/(length+trim0+trim1)) + dvec3(0,0,seg.offset);
        for (auto* mesh : {&body,&rollers,&edges}) {
            for (auto& v : mesh->vertices) {
                v.position.z += static_cast<float>(slope * v.position[longitudinal ? 0 : 1]);
                v.normal = glm::normalize(v.normal-vec3(size(slope*v.normal.z,0,0)));
            }
        }
        auto& track = put(id,group,"conveyor",std::move(body),mid,dark);
        // All horizontal tracks are axis-aligned. Exact unit normals survive
        // socket normalisation when a project is read back, even for decimal runs.
        const auto forward = longitudinal ? vec3(1,0,0) : vec3(0,delta.y>0?1.f:-1.f,0);
        for (bool end : {false,true})
            track.sockets.push_back({end?"out":"in","freight",end?"plug":"socket",vec3((end ? seg.b : seg.a) + dvec3(0,0,seg.offset) - mid),
                                     end?forward:-forward,{0,0,1}});
        put(id+".rollers",group,"rollers",std::move(rollers),mid,{.55f,.61f,.64f});
        put(id+".edges",group,"edge",std::move(edges),mid,saffron);
    }

    void network() {
        for (const auto& n : spec.at("nodes")) {
            const auto key = n.at("id").get<std::string>();
            const auto pos = node(key);
            if (!n.value("table",false)) continue;
            const auto x = number(n.at("trim_x"),.5,20), y = number(n.at("trim_y"),.5,20);
            auto mesh = box({2*x,2*y,.40});
            put(key,"Transfers","table",std::move(mesh),pos+dvec3(0,0,-.188),steel);
            Mesh drive;
            for (int i=0;i<8;++i)
                add_box(drive,{x*.16,2*y-.2,.088},{(i-3.5)*x*.25,0,.056});
            put(key+".drive","Transfers","drive",std::move(drive),pos,saffron);
        }
        for (const auto& item : spec.at("links")) {
            FreightLeg e;
            e.id=item.at("id"); e.name=item.at("name"); e.kind=item.at("kind");
            e.from=item.at("from"); e.to=item.at("to"); e.a=node(e.from); e.b=node(e.to);
            e.offset=number(item.value("offset",0.),-10,10);
            e.width=number(item.at("width"),.5,100);
            e.enabled=item.value("enabled",true);
            e.ease=item.value("ease",false);
            const auto d=e.b-e.a;
            const bool valid = e.kind=="lift" ? !d.x && !d.y && d.z<0 :
                e.kind=="align" ? d == dvec3(0) :
                e.kind=="ramp" ? d.x>0 && !d.y && d.z<0 :
                e.kind=="line" ? d.x>0 && !d.y && !d.z :
                (e.kind=="shift" || e.kind=="receive") && !d.x && d.y && !d.z;
            need(valid,"Invalid freight movement: "+e.id);
            links.emplace(e.id,e);
            conveyor(e);
        }
        std::set<std::string> used;
        for (const auto& route : spec.at("routes")) {
            Delivery trip;
            trip.duration=number(route.at("seconds"),.1,10000);
            trip.name=route.at("name");
            need(route.at("path").is_array() && route.at("path").size() <= 128,"Invalid path");
            double total=0;
            for (const auto& key : route.at("path")) {
                auto i = links.find(key.get<std::string>());
                need(i!=links.end(),"Missing freight link");
                auto e=i->second;
                if (!trip.legs.empty()) need(trip.legs.back().to==e.from,"Disconnected route at "+e.id);
                e.begin=total;
                total += e.kind=="lift" ? 49 : e.kind=="align" ? 5 : trip.legs.empty() ? 41 : glm::distance(e.a,e.b)+7;
                e.end=total;
                trip.legs.push_back(e);
            }
            need(trip.legs.size()>=2,"Missing threshold and reception legs");
            for (auto& e : trip.legs) {
                e.begin*=trip.duration/total;
                e.end*=trip.duration/total;
            }
            trip.legs.back().end=trip.duration;
            const auto& approach=trip.legs[trip.legs.size()-2];
            const auto& drop=trip.legs.back();
            const auto& door=element(route.at("via_opening"));
            const auto& wall=element(door.at("host"));
            const auto& load=element(route.at("load"));
            const auto& level_spec=element(wall.at("level"));
            need(approach.kind=="shift" && drop.kind=="receive" && approach.a.x==drop.b.x &&
                approach.b.y==wall.at("start_xy").at(1) && approach.b.z==level(wall.at("level")),
                "Fixed route must pass the named wall at its storey");
            auto local=route;
            local["points"]={{approach.a.x,approach.a.y,approach.a.z},{drop.b.x,drop.b.y,drop.b.z}};
            const auto id=wall.at("id").get<std::string>();
            need(used.insert(id).second,"Only one route per host wall is supported");
            Json bay{{"schema","meshshade.plan"},{"version",1},{"unit","m"},{"up","Z"},
                {"frames",spec.at("frames")},{"levels",Json::array({level_spec})},{"walls",Json::array({wall})},
                {"openings",Json::array({door})},{"loads",Json::array({load})},{"routes",Json::array({local})}};
            const auto gate=read_plan(std::move(bay),1);
            trip.bay=*gate;
            trip.open=door.value("open",true);
            const auto& p=trip.bay;
            const auto& cargo=load.at("cargo");
            need(cargo.is_array() && cargo.size()==3,"Missing container dimensions");
            trip.pallet={load.at("size_xy")[0].get<double>(),load.at("size_xy")[1].get<double>()};
            trip.roller=number(load.at("roller"),.10,.10);
            trip.deck=number(load.at("deck"),.01,.5);
            trip.cargo={number(cargo[0],.1,trip.pallet.x),number(cargo[1],.1,trip.pallet.y),
                        number(cargo[2],.1,p.top-trip.roller-trip.deck)};
            need(trip.roller+trip.deck >= p.bottom && trip.roller <= p.bottom,"Invalid roller or pallet clearance");
            const auto& frame = spec.at("frames")[0];
            need(frame.at("origin")==Json::array({0,0,0}) && p.yaw==0,"Expected a world-aligned network");
            const auto wall_size=vec3(p.length,p.thickness,p.height);
            const auto centre=p.world(p.length*.5,0,p.height*.5);
            const std::string group="Docks/"+id;
            Json openings=Json::array({{{"id",1},{"name",p.opening},{"offset",p.left()},
                {"sill",p.sill},{"width",p.width},{"height",p.head-p.sill}}});
            auto& obj=put(id,group,"wall",*wall_mesh(wall_size,openings),centre,ivory,
                {{"class","IfcWall"},{"axis","x"},{"parametric",true},{"openings",openings},
                 {"storey",{{"name",p.level},{"elevation",p.start.z}}}});
            trip.bay.object=obj.id;
            for (float sign : {-1.f,1.f})
                obj.sockets.push_back({sign<0?"outside":"inside","freight.door","neutral",
                    vec3(p.centre-p.length*.5,sign*p.thickness*.5,p.sill-p.height*.5),{0,sign,0},{0,0,1}});
            Mesh trim;
            for (double s : {-1.,1.}) add_box(trim,{.22,p.thickness+.22,p.head-p.sill},
                {s*(p.width*.5+.11),0,(p.head-p.sill)*.5});
            add_box(trim,{p.width+.44,p.thickness+.22,.18},{0,0,p.head-p.sill+.09});
            put(id+".frame",group,"frame",std::move(trim),p.world(p.centre,0,p.sill),saffron);
            put(id+".shutter",group,"shutter",box({p.width,.08,p.head-p.sill}),
                p.world(p.centre,p.thickness*.5+.15, (p.sill+p.head)*.5+(trip.open?p.head-p.sill+.01:0)),dark);
            f.deliveries.push_back(std::move(trip));
        }
        partitions(used);
        circulation();
    }
};

bool same_component(const Object& a,const Object& b) {
    return a.position==b.position && a.rotation==b.rotation && a.scale==b.scale && a.source==b.source &&
        a.dimensions==b.dimensions && a.array_count==b.array_count && a.array_step==b.array_step && a.sockets==b.sockets &&
        a.design && b.design && (a.design==b.design || *a.design==*b.design) &&
        (a.mesh==b.mesh || (a.mesh->indices==b.mesh->indices &&
         std::ranges::equal(a.mesh->vertices,b.mesh->vertices,[](const auto& v,const auto& w){return v.position==w.position;})));
}
} // namespace

void construct_facility(Scene& scene,const Json& definition,std::atomic<std::uint64_t>* allocate,
                        const Bindings& bindings) try {
    need(definition.at("schema")=="meshshade.plan" && (definition.at("version")==2 || definition.at("version")==3) &&
         definition.at("unit")=="m" && definition.at("up")=="Z","Expected meshshade.plan v2 in metres, Z up");
    // A building with no transport network needs no freight placeholders.
    // Normalise only absent collections. A malformed supplied value still fails validation.
    if (definition.at("version")==2) {
        Json defaults;
        for (const char* key:{"rooms","reservations","slabs","profiles","nodes","links","walls","openings","loads","routes"})
            if (!definition.contains(key)) defaults[key]=Json::array();
        if (!defaults.empty()) {
            defaults.update(definition);
            return construct_facility(scene,defaults,allocate,bindings);
        }
    }
    auto data=std::make_shared<Facility>();
    Builder b{scene,definition,allocate,bindings,*data};
    if (!allocate && scene.plan && scene.plan->facility) {
        b.previous=scene.plan.get();
        data->validation=scene.plan->facility->validation;
    }
    if (definition.at("version")==3) {
        need(station_layout!=nullptr,"This host has no v3 layout provider");
        station_layout->build(b);
    } else {
    for (const char* collection : {"frames","levels","rooms","reservations","slabs","profiles","nodes",
                                    "links","walls","openings","loads","routes","walks"}) {
        if (std::string_view(collection)=="walks" && !definition.contains(collection)) continue;
        const auto& items=definition.at(collection);
        need(items.is_array() && items.size()<=128,"Invalid facility collection");
        for (const auto& item : items) {
            const auto key=item.at("id").get<std::string>();
            need(!key.empty() && key.size()<=48 && key.find_first_of("./\\") == std::string::npos &&
                 key.find('\0')==std::string::npos && b.elements.emplace(key,&item).second,"Invalid or duplicate ID: "+key);
        }
    }
    need(definition.at("frames").size()==1,"Expected a single frame");
    const auto& frame=definition.at("frames")[0];
    need(frame.at("origin")==Json::array({0,0,0}) && frame.at("yaw_deg")==0,"Use the world frame");
    for (const auto& l : definition.at("levels")) need(l.at("frame")==frame.at("id"),"Wrong storey frame");
    b.construction();
    b.network();
    }
    need(!data->ids.empty() && (allocate || data->ids==bindings),"Inconsistent plan bindings");
    auto plan=std::make_shared<Plan>();
    if (!data->deliveries.empty()) *plan=data->deliveries.front().bay;
    else plan->object=data->stairs.empty() ? data->ids.begin()->second : data->ids.at(data->stairs.front().id);
    plan->definition=definition;
    plan->facility=std::move(data);
    if (allocate) scene.selected=plan->object;
    scene.plan=std::move(plan);
} catch (const Json::exception& e) {
    throw Error("InvalidPlan",std::string("Bad construction field: ")+e.what());
} catch (const std::invalid_argument& e) {
    throw Error("InvalidPlan",e.what());
}

void change_facility(Scene& scene,const Json& changes) {
    auto def=scene.plan->definition;
    const auto data=scene.plan->facility;
    if (data->station) {
        need(station_layout!=nullptr,"This host has no v3 layout provider");
        station_layout->edit(def,changes);
        construct_facility(scene,def,nullptr,data->ids);
        return;
    }
    const std::map<std::string,std::set<std::string>> editable{
        {"openings",{"width","center_from_start","height","sill","open"}},
        {"levels",{"elevation"}},{"rooms",{"bounds","height","thickness"}},
        {"reservations",{"bounds","steps","headroom","clear_above"}},
        {"slabs",{"bounds","thickness"}},{"profiles",{"x","y","z","height","outline"}},
        {"walks",{"width","height"}},
        {"links",{"width","offset","enabled"}},{"nodes",{"x","y","extension","trim_x","trim_y"}},
        {"walls",{"height","thickness"}},{"routes",{"seconds"}}};
    for (const auto& change : changes) {
        bool found=false;
        for (const auto& [collection,keys] : editable) if (def.contains(collection)) for (auto& item : def.at(collection)) {
            if (item.at("id")!=change.at("id")) continue;
            need(change.size()>1,"Empty plan edit");
            for (const auto& [key,v] : change.items()) if (key!="id") {
                need(keys.contains(key),"Unsupported field for "+collection+": "+key);
                item[key]=v;
            }
            found=true;
        }
        need(found,"Unknown plan element");
    }
    construct_facility(scene,def,nullptr,data->ids);
}

void check_facility(const Scene& scene,const Scene* previous) {
    const auto& f=*scene.plan->facility;
    if (previous && previous->plan!=scene.plan) return; // Built from validated inputs in this transaction.
    Scene regenerated;
    if (!previous) construct_facility(regenerated,scene.plan->definition,nullptr,f.ids);
    const auto& reference=previous ? *previous : regenerated;
    for (const auto& [key,id] : f.ids) {
        auto actual=std::ranges::find(scene.objects,id,&Object::id);
        auto expected=std::ranges::find(reference.objects,id,&Object::id);
        if (actual==scene.objects.end() || expected==reference.objects.end() || !same_component(*actual,*expected))
            throw Error("PlanOwner","Edit the construction parameter for "+key);
    }
}

const Plan& active_bay(const Scene& scene,std::size_t index) {
    if (scene.plan->facility && index<scene.plan->facility->deliveries.size())
        return scene.plan->facility->deliveries[index].bay;
    return *scene.plan;
}

const Plan* bound_bay(const Scene& scene,std::uint64_t object) {
    if (!scene.plan) return nullptr;
    if (!scene.plan->facility) return scene.plan->object==object ? scene.plan.get() : nullptr;
    for (const auto& route : scene.plan->facility->deliveries) if (route.bay.object==object) return &route.bay;
    return nullptr;
}
} // namespace meshshade
