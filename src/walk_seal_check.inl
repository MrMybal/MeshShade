// SPDX-License-Identifier: GPL-3.0-or-later
// Included by walk_sync.cpp. Three disjoint barrier bits per axis. Mark links
// between adjacent cell centres instead of thickening every sheet to a voxel.
namespace {
struct AirGrid {
    using Tri=WalkIntegrity::Triangle;
    using Bits=std::uint16_t;
    static constexpr unsigned structure=1,cap=8,lining=64;
    static constexpr unsigned before=512,after=1024,uncovered=2048;
    Point origin;
    int nx,ny,nz,plane;
    std::vector<Bits> cells;
    explicit AirGrid(const std::vector<Point>& points) {
        Point lo(1.e20),hi(-1.e20);
        for (auto p:points) {lo=glm::min(lo,p);hi=glm::max(hi,p);}
        origin=lo-Point(4.827,4.517,4.316);
        Point size=glm::ceil(hi-origin)+Point(6);
        if (size.x*size.y*size.z>300000000) throw std::runtime_error("Volume du contrôle d’air hors limites.");
        nx=int(size.x);ny=int(size.y);nz=int(size.z);plane=nx*ny;
        cells.resize(plane*nz);
    }
    int index(glm::ivec3 p) const {return p.x+nx*p.y+plane*p.z;}
    bool outside(Point p,unsigned flag) const {
        auto q=glm::ivec3(glm::round(p-origin));
        return q.x<0 || q.y<0 || q.z<0 || q.x>=nx || q.y>=ny || q.z>=nz || (cells[index(q)]&flag);
    }
    template<class Fn> void links(const Tri& t,Fn emit) {
        const auto p=t[0]-origin,u=t[1]-t[0],v=t[2]-t[0];
        const auto low=glm::min(p,glm::min(p+u,p+v)),high=glm::max(p,glm::max(p+u,p+v));
        const int shape[]={nx,ny,nz},stride[]={1,nx,plane};
        for (int axis=0;axis<3;++axis) {
            int a=(axis+1)%3,b=(axis+2)%3;
            double det=u[a]*v[b]-u[b]*v[a];
            if (std::abs(det)<1.e-12) continue;
            const int lastA=std::min(shape[a]-2,int(std::floor(high[a])));
            const int lastB=std::min(shape[b]-2,int(std::floor(high[b])));
            for (int j=std::max(1,int(std::ceil(low[b])));j<=lastB;++j)
                for (int i=std::max(1,int(std::ceil(low[a])));i<=lastA;++i) {
                    double x=((i-p[a])*v[b]-(j-p[b])*v[a])/det;
                    double y=((j-p[b])*u[a]-(i-p[a])*u[b])/det;
                    if (x< -1.e-9 || y< -1.e-9 || x+y>1.000000001) continue;
                    double h=p[axis]+x*u[axis]+y*v[axis];
                    if (h<1 || h>=shape[axis]-2) continue;
                    int k=stride[a]*i+stride[b]*j+stride[axis]*int(std::floor(h));
                    emit(k,axis,stride[axis],t[0]+x*u+y*v);
                }
        }
    }
    void block(const Tri& tri,unsigned mask) {
        links(tri,[&](int i,int axis,int,Point){cells[i]|=Bits(mask<<axis);});
    }
    // A sub-cell opening need not intersect any of the original grid links.
    // Connect neighbouring air cells only via two unobstructed segments
    // through its measured centre. Both sides include the architectural
    // solids, the physical lining and only the declared temporary caps.
    std::pair<int,int> passage(const FineBoundary::Gap& gap,const std::vector<Tri>& geometry,
                               const std::vector<LiningSurface::Patch>& patches,double tolerance) const {
        using Vertex=FineBoundary::Vertex;
        Point at=(gap.center+gap.origin).rounded(),normal=gap.normal;
        std::vector<FineBoundary::Face> nearFaces;
        auto collect=[&](const auto& faces,Vertex offset) {
            auto mid=gap.center-offset;
            Point lower=mid.rounded()-Point(2),upper=mid.rounded()+Point(2);
            for (auto& t:faces) {
                auto p=Vertex(t[0]).rounded(),q=Vertex(t[1]).rounded(),r=Vertex(t[2]).rounded();
                auto low=glm::min(p,glm::min(q,r)),high=glm::max(p,glm::max(q,r));
                if (glm::all(glm::lessThanEqual(low,upper)) && glm::all(glm::greaterThanEqual(high,lower)))
                    nearFaces.push_back({Vertex(t[0])-mid,Vertex(t[1])-mid,Vertex(t[2])-mid});
            }
        };
        collect(geometry,-gap.origin);
        for (auto& patch:patches) collect(patch.triangles,Vertex(patch.origin)-gap.origin);
        auto blocked=[&](Point ray,double length) {
            auto direction=ray/length;
            for (auto& t:nearFaces) if (FineBoundary::blocks(t,direction,length,tolerance)) return true;
            return false;
        };
        auto center=glm::ivec3(glm::round(at-origin));
        int ids[2]={-1,-1};
        double best[2]={1.e20,1.e20};
        for (int i=-1;i<=1;++i) for (int j=-1;j<=1;++j) for (int k=-1;k<=1;++k) {
            auto p=center+glm::ivec3(i,j,k);
            if (p.x<0 || p.y<0 || p.z<0 || p.x>=nx || p.y>=ny || p.z>=nz) continue;
            Point d=origin+Point(p)-at;
            double length=glm::length(d),dot=glm::dot(normal,d);
            if (std::abs(dot)<.1 || std::abs(dot)<length*.45) continue;
            int direction=dot>0?1:0;
            double cost=length+2.*(length-std::abs(dot));
            if (cost<best[direction] && !blocked(d,length)) {ids[direction]=index(p);best[direction]=cost;}
        }
        return {ids[0],ids[1]};
    }
    Point location(int slot) const {
        return origin+Point(slot%nx,(slot/nx)%ny,slot/plane);
    }
    // Scanline flood from the exterior. The two outer x columns are padding.
    void fill(unsigned mask,unsigned flag,int start=0) {
        std::vector<int> todo;
        auto& m=cells;
        auto seed=[&](int p) {
            while (p%nx && !(m[p-1]&(flag|mask))) --p;
            todo.push_back(p);
            for (;;) {
                m[p]|=Bits(flag);
                if (m[p]&mask || p%nx==nx-1 || m[p+1]&flag) break;
                ++p;
            }
        };
        seed(start);
        while (!todo.empty()) {
            int p=todo.back();todo.pop_back();
            int y=(p/nx)%ny;
            bool left=y>0,right=y+1<ny,down=p>=plane,up=p<plane*(nz-1);
            for (int end=p-p%nx+nx;;++p) {
                if (left && !(m[p-nx]&((mask<<1)|flag))) seed(p-nx);
                if (right && !(m[p]&(mask<<1)) && !(m[p+nx]&flag)) seed(p+nx);
                if (down && !(m[p-plane]&((mask<<2)|flag))) seed(p-plane);
                if (up && !(m[p]&(mask<<2)) && !(m[p+plane]&flag)) seed(p+plane);
                if (p+1==end || m[p]&mask) break;
            }
        }
    }
};
}

cymcp::Json Walk::check_seal() const {
    using Tri=WalkIntegrity::Triangle;
    if (!layers || !layout || !layout->building || !layout->building->envelope || !layout->building->envelope->seal)
        throw std::runtime_error("Aucune peau d’étanchéité associée à cette visite.");
    const auto& env=*layout->building->envelope;
    auto& def=*env.seal;
    auto info=structure_report().at("seal");
    auto& skin=layers->vertical.barrier;
    AirGrid grid(skin.nodes);
    std::size_t solid=0;
    std::vector<Tri> geometry;
    auto block=[&](const Tri& t,unsigned mask,bool hasLocalCopy=false) {
        grid.block(t,mask);
        if (!hasLocalCopy && !skin.cracks.empty()) geometry.push_back(t);
    };
    env.each([&](const std::string&,const Json& v) {
        if (v.at("kind")!="hull") return;
        for (auto& idx:v.at("parts")) {
            auto slot=idx.get<unsigned>();
            auto& o=scene.objects.at(slot);
            if (parts.at(slot).hidden || !o.mesh) continue;
            auto& mesh=*o.mesh;
            auto rot=glm::dquat(object_orientation(o.rotation));
            for (std::size_t j=0;j+2<mesh.indices.size();j+=3) {
                Tri t;
                for (unsigned k=0;k<3;++k)
                    t[k]=Point(o.position)+rot*Point(o.scale*mesh.vertices.at(mesh.indices[j+k]).position);
                block(t,AirGrid::structure);
                ++solid;
            }
        }
    });
    info["solid_triangles"]=solid;
    info["grid_m"]=1.;
    info["crossings"]=Json::array();
    info["openings"]=Json::array();
    info["air"]=Json::array();
    info["leaks"]=Json::array();
    std::vector<Tri> test;
    std::vector<std::string> owners;
    // The test may replace *only* declared intentional cuts. A missing panel
    // stays absent, including when it borders an intentional opening.
    std::set<std::string> gaps;
    for (auto& id:info.at("missing")) gaps.insert(id.get<std::string>());
    using Edge=std::pair<unsigned,unsigned>;
    std::map<Edge,std::string> edges;
    std::map<std::string,std::set<std::string>> neighbors;
    std::map<std::string,double> seams;
    std::set<Edge> directed;
    double volume=0;
    unsigned degenerate=0;
    std::size_t i=0;
    for (auto& tri:skin.reference) {
        auto& id=skin.owners[i++];
        if (gaps.contains(id)) continue;
        test.push_back(tri);owners.push_back(id);
        if (glm::length(glm::cross(tri[1]-tri[0],tri[2]-tri[0]))<1.e-8) ++degenerate;
        volume+=glm::dot(tri[0],glm::cross(tri[1],tri[2]))/6.;

    }
    // Flood against the actual visit triangles. Only explicitly released
    // panels and the original spans of cut apertures receive temporary caps.
    const bool pico=env.picometres();
    for (auto& t:skin.physical) block(t,AirGrid::lining,pico);
    for (auto& t:skin.portCovers) block(t,AirGrid::cap,pico);
    auto physicalHits=WalkIntegrity::crossings(skin.physical);
    info["physical_intersections"]=physicalHits.size();
    info["physical_examples"]=Json::array();
    for (auto hit:physicalHits) if (info["physical_examples"].size()<12) {
        Json pair=Json::array();
        for (auto index:{hit.a,hit.b}) {
            Json tri=Json::array();
            for (auto p:skin.physical.at(index)) tri.push_back({p.x,p.y,p.z});
            pair.push_back(tri);
        }
        info["physical_examples"].push_back(pair);
    }
    for (auto& f:def.at("faces")) {
        const auto id=f[0].get<std::string>();
        unsigned a=f[3].get<unsigned>();
        for (int j=1;j<4;++j) {
            unsigned b=f[j].get<unsigned>();
            directed.emplace(a,b);
            auto [it,first]=edges.emplace(std::minmax(a,b),id);
            if (!first && it->second!=id) {
                auto& other=it->second;
                neighbors[other].insert(id);neighbors[id].insert(other);
                if (gaps.contains(id)!=gaps.contains(other))
                    seams[gaps.contains(id)?id:other]+=glm::distance(skin.nodes[a],skin.nodes[b]);
            }
            a=b;
        }
    }
    for (auto& id:gaps) {
        auto slot=std::size_t(std::ranges::find(skin.owners,id)-skin.owners.begin());
        auto& t=skin.reference.at(slot);
        auto p=(t[0]+t[1]+t[2])/3.;
        info["leaks"].push_back({{"module",id},{"neighbors",neighbors[id]},{"length_m",seams[id]},{"point",{p.x,p.y,p.z}}});
    }
    std::vector<std::pair<std::string,Point>> centers;
    for (auto& port:def.at("ports")) {
        auto& ring=port[1];
        Point center(0);
        for (auto& k:ring) center+=skin.nodes[k.get<unsigned>()];
        center/=double(ring.size());
        centers.emplace_back(port[0].get<std::string>(),center);
        auto prev=ring.back().get<unsigned>();
        for (auto& k:ring) {
            auto next=k.get<unsigned>();
            Tri t{skin.nodes[prev],skin.nodes[next],center};
            if (directed.contains({prev,next})) std::swap(t[0],t[1]);
            volume+=glm::dot(t[0],glm::cross(t[1],t[2]))/6.;
            block(t,AirGrid::cap);
            test.push_back(t);owners.push_back(port[0].get<std::string>());
            prev=next;
        }
    }
    auto hits=WalkIntegrity::crossings(test);
    for (auto hit:hits) if (info["crossings"].size()<64)
        info["crossings"].push_back({owners[hit.a],owners[hit.b],hit.a,hit.b});
    info["intersections"]=hits.size();
    info["degenerate"]=degenerate;
    grid.fill(AirGrid::structure|AirGrid::cap,AirGrid::before);
    grid.fill(AirGrid::structure|AirGrid::cap|AirGrid::lining,AirGrid::after);
    grid.fill(AirGrid::structure|AirGrid::lining,AirGrid::uncovered);
    unsigned lost=0,original=0,closed=0,coarse=0;
    for (auto& row:def.at("samples"))
        coarse+=grid.outside(Point(row[1].get<double>(),row[2].get<double>(),
            layers->vertical.warp(row[3].get<double>())),AirGrid::after);
    info["exposed_coarse"]=coarse;
    std::vector<std::pair<int,int>> links;
    for (std::size_t j=0;j<skin.cracks.size();++j) {
        auto& gap=skin.cracks[j];
        auto& row=info["fine_gaps"][j];
        row["air_link"]=false;
        // Bound diagnostic ray work on damaged imports. Every geometric
        // discrepancy still fails the check, including unprobed contours.
        if (j>=64 || !gap.closed) {row["probed"]=false;continue;}
        row["probed"]=true;
        auto [a,b]=grid.passage(gap,geometry,skin.probePatches,FineBoundary::toleranceFor(env,true));
        if (a<0 || b<0) continue;
        row["air_link"]=true;
        auto p=grid.location(a),q=grid.location(b);
        row["cells"]={{p.x,p.y,p.z},{q.x,q.y,q.z}};
        links.emplace_back(a,b);
    }
    bool expanded;
    do {
        expanded=false;
        for (auto [a,b]:links) {
            if (!((grid.cells[a]^grid.cells[b])&AirGrid::after)) continue;
            grid.fill(AirGrid::structure|AirGrid::cap|AirGrid::lining,AirGrid::after,
                      (grid.cells[a]&AirGrid::after)?b:a);
            expanded=true;
        }
    } while (expanded);
    info["air_links"]=links.size();
    for (auto& row:def.at("samples")) {
        Point q(row[1].get<double>(),row[2].get<double>(),layers->vertical.warp(row[3].get<double>()));
        bool before=grid.outside(q,AirGrid::before),after=grid.outside(q,AirGrid::after);
        original+=before;lost+=after;
        info["air"].push_back({{"sample",row[0]},{"point",{q.x,q.y,q.z}},{"before",before},{"after",after},
                              {"ports_free",grid.outside(q,AirGrid::uncovered)}});
    }
    for (auto& [portName,q]:centers) {
        bool clear=grid.outside(q,AirGrid::uncovered);
        closed+=!clear;
        info["openings"].push_back({{"port",portName},{"point",{q.x,q.y,q.z}},{"clear",clear}});
    }
    info["exposed_before"]=original;info["exposed_after"]=lost;
    info["obstructed"]=closed;
    if (gaps.empty() && skin.cracks.empty()) info["capped_volume_m3"]=std::abs(volume);
    // Links that the original geometry left open between the exposed and
    // isolated sides of the actual repair. Several can belong to one breach.
    Json evidence=Json::object();
    for (std::size_t j=0;j<skin.reference.size();++j) {
        auto& id=skin.owners[j];
        grid.links(skin.reference[j],[&](int k,int axis,int step,Point p) {
            unsigned a=grid.cells[k],b=grid.cells[k+step];
            if (a&((AirGrid::structure|AirGrid::cap)<<axis) || !(a&b&AirGrid::before) ||
                !((a^b)&AirGrid::after)) return;
            auto& record=evidence[id];
            if (record.is_null()) record={{"point",{p.x,p.y,p.z}},{"links",0}};
            record["links"]=record.at("links").get<unsigned>()+1;
        });
    }
    info["interceptions"]=std::move(evidence);
    info["satisfactory"]=!lost && !closed && gaps.empty() && skin.cracks.empty() && !degenerate && hits.empty() && info.at("physical_intersections")==0;
    return info;
}
