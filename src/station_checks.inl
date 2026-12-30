// SPDX-License-Identifier: GPL-3.0-or-later
// Conservative angular sweep. A point at radius r moves at most r*dtheta.
// Reject a whole interval against its enlarged middle box, refine possible
// contacts in chronological order down to 0.5 mm of corner travel.
Hit pivot(const Space& shapes,dvec3 centre,dvec3 half,double start,double turn,
          std::uint64_t skip=0,double lo=0.,double hi=1.) {
    const double mid=(lo+hi)*.5;
    const double pad=std::hypot(half.x,half.y)*std::abs(turn)*(hi-lo)*.5;
    auto h=sweep(shapes,centre,centre,half+dvec3(pad,pad,0),0,skip,false,start+mid*turn);
    if (!h.solid) return {};
    if (pad<=.0005) return {lo,h.solid};
    auto first=pivot(shapes,centre,half,start,turn,skip,lo,mid);
    if (first.solid) return first;
    return pivot(shapes,centre,half,start,turn,skip,mid,hi);
}

Json check_flight(const Flight& f,const Space& world,std::uint64_t revision) {
    const auto a=flight_pose(f,0),b=flight_pose(f,1),mid=flight_pose(f,.5);
    const auto half=f.size*.5;
    Json out{{"id",f.id},{"entry_deg",f.entry},{"exit_deg",f.exit},{"size",xyz(f.size)},
             {"pivot_radius",std::hypot(half.x,half.y)},{"turn_deg",glm::degrees(b.heading-a.heading)},
             {"seconds",f.seconds},{"clear",true},{"stages",Json::array()}};
    for (int i=0;i<3;i++) {
        const auto start=i==0?a:mid,end=i==2?b:mid;
        const double lo=i==0?0:i==1?.4:.6,hi=i==0?.4:i==1?.6:1.;
        const auto hit=i==1 ? pivot(world,mid.origin,half,a.heading,b.heading-a.heading) :
            sweep(world,start.origin,end.origin,half,0,0,false,i==0?a.heading:b.heading);
        const char* kind=i==0?"entry":i==1?"pivot":"exit";
        Json stage{{"kind",kind},{"begin_s",lo*f.seconds},{"end_s",hi*f.seconds},
                   {"start",xyz(start.origin)},{"end",xyz(end.origin)},{"clear",!hit.solid}};
        if (hit.solid) {
            double progress=lo+(hi-lo)*hit.t;
            const auto pose=flight_pose(f,progress);
            Json fault{{"code",i==1?"flight.pivot":"flight.obstacle"},{"link",kind},
                       {"obstacle",hit.solid->name},{"object",hit.solid->id},{"route",f.id},
                       {"position",xyz(pose.origin)},{"yaw_deg",glm::degrees(pose.heading)},
                       {"progress",progress},{"revision",revision},{"frame","core"},{"severity","error"}};
            stage["fault"]=fault;
            if (out.at("clear")==true) out["first"]=fault;
            out["clear"]=false;
        }
        out["stages"].push_back(std::move(stage));
    }
    return out;
}

// Floor contact along a line is the union of intervals cut through horizontal
// triangles. Test both edges and the centre, including polygon junctions.
double floor_gap(const WalkLeg& leg,const Space& world) {
    const auto x=glm::normalize(leg.b-leg.a);
    const dvec3 y{-x.y,x.x,0};
    const auto length=glm::distance(leg.a,leg.b);
    double gap=0;
    for (double offset:{-.47,0.,.47}) {
        const auto start=leg.a+y*(leg.width*offset);
        const auto finish=leg.b+y*(leg.width*offset);
        const auto lo=glm::min(start,finish)-dvec3(.0011),hi=glm::max(start,finish)+dvec3(.0011);
        world.watch(lo,hi);
        if (leg.platform_delta) world.watch(lo-dvec3(0,0,leg.platform_delta),hi-dvec3(0,0,leg.platform_delta));
        std::vector<std::pair<double,double>> spans;
        for (const auto& s:world) {
            // Check the cabin at its destination when leaving an elevator.
            const auto dz=s.role==leg.platform ? leg.platform_delta : 0.;
            const double level=start.z-dz;
            if (s.low.z>level+.001 || s.high.z<level-.001) continue;
            const auto low=lo-dvec3(0,0,dz),high=hi-dvec3(0,0,dz);
            if (separate(low,high,s.low,s.high)) continue;
            for (const auto& tri:s.surface->triangles) {
                if (outside(tri,low,high)) continue;
                if (std::abs(tri.a.z-level)>.001 || std::abs(tri.b.z-level)>.001 ||
                    std::abs(tri.c.z-level)>.001 || glm::cross(tri.b-tri.a,tri.c-tri.a).z<=0) continue;
                std::vector<dvec3> face{tri.a-start,tri.b-start,tri.c-start};
                clip(face,y,.00001);
                clip(face,-y,.00001);
                double l=1e30,h=-1e30;
                for (auto v:face) {double u=glm::dot(v,x);l=std::min(l,u);h=std::max(h,u);}
                if (l<h && h>0 && l<length) spans.emplace_back(l,h);
            }
        }
        std::ranges::sort(spans);
        spans.emplace_back(length,length);
        double cursor=0;
        for (auto [l,h]:spans) {gap=std::max(gap,l-cursor);cursor=std::max(cursor,h);}
    }
    return gap;
}

void check_station(const Station& station,const Space& world,Json& result,const std::string& only,Evaluation& eval) {
    result["arms"]=station.arms;
    result["flights"]=Json::array();
    result["coverage"]=only.empty()?"freight_walks_flights":"selected_route";
    for (const auto& flight:station.flights) if (only.empty() || only==flight.id) {
        auto check=eval.check("flights",flight.id,flight,[&]{
            return check_flight(flight,world,result.at("revision"));
        });
        if (check.at("clear")==false) result["clear"]=false;
        result["flights"].push_back(std::move(check));
    }
    if (!only.empty()) return;
    Json walking{{"clear",true},{"ring",true},{"access",true},{"lookout",true},{"branches",true},
                 {"stages",Json::array()},{"paths",Json::object()}};
    for (const auto& arm:station.arms) walking["paths"][arm.at("id").get<std::string>()]=true;
    for (const auto& leg:station.walks) {
        auto check=eval.check("walking",leg.id,leg,[&]{
            const auto d=leg.b-leg.a;
            const bool lift=leg.kind=="elevator";
            const double yaw=lift?0.:std::atan2(d.y,d.x);
            const dvec3 above{0,0,1.22};
            const auto hit=sweep(world,leg.a+above,leg.b+above,{lift?leg.width*.5:.03,leg.width*.5,1.06},0,0,false,yaw);
            const auto gap=lift?0.:floor_gap(leg,world);
            Json stage{{"id",leg.id},{"kind",leg.kind},{"arm",leg.arm},{"start",xyz(leg.a)},{"end",xyz(leg.b)},
                       {"width",leg.width},{"max_gap",gap},{"clear",true}};
            if (hit.solid || gap>.001) {
                stage["clear"]=false;
                stage["code"]=hit.solid?"walk.obstacle":"walk.floor";
                if (hit.solid) {
                    stage["obstacle"]=hit.solid->name;
                    stage["object"]=hit.solid->id;
                    stage["position"]=xyz(leg.a+d*hit.t);
                }
            }
            return stage;
        });
        if (check.at("clear")==false) {
            if (walking["clear"]==true) walking["first"]=check;
            result["clear"]=walking["clear"]=false;
            if (leg.kind=="ring" || leg.kind=="access") walking[leg.kind]=false;
            else if (leg.kind=="branch") walking["branches"]=false;
            else {
                walking["lookout"]=false;
                for (auto& [key,ok]:walking["paths"].items()) if (leg.arm.empty() || leg.arm==key) ok=false;
            }
        }
        walking["stages"].push_back(std::move(check));
    }
    result["walking"]=std::move(walking);
}
