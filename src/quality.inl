// SPDX-License-Identifier: GPL-3.0-or-later
// Included by topology.cpp to share its exact weld and triangle predicates.
namespace {
P xyz(const Json& values) {
    return P(values[0].get<double>(),values[1].get<double>(),values[2].get<double>());
}
Json point(P p) { return Json::array({p.x,p.y,p.z}); }
T corners(const Mesh& mesh,I t,bool uv=false) {
    T p;
    for (I k=0;k<3;++k) {
        const auto& v=mesh.vertices[mesh.indices[3*t+k]];
        p[k]=uv?P(v.uv,0):P(v.position);
    }
    return p;
}
double determinant(P a,P b) {return a.x*b.y-a.y*b.x;}
double area2(const T& t) {return glm::length(glm::cross(t[1]-t[0],t[2]-t[0]));}
}

// Project triangles into an orthonormal section frame. Half-open edges give
// exactly one owner at a shared raster edge even across split UV vertices.
Json thickness_grid(const Mesh& mesh,const Json& args,const cymcp::Cancellation& cancel) {
    const P origin=xyz(args.at("center")), axis=xyz(args.at("direction"));
    if (glm::length(axis)<1.e-10) throw cymcp::Error("Direction","Choose a non-zero measurement direction");
    const P z=glm::normalize(axis);
    P x=args.contains("across")?xyz(args["across"]):(std::abs(z.x)<.8?P(1,0,0):P(0,1,0));
    x-=z*glm::dot(x,z);
    if (glm::length(x)<1.e-8) throw cymcp::Error("Direction","Section axes must be independent");
    x=glm::normalize(x);
    const auto y=glm::cross(z,x);
    const int w=args.value("columns",1),h=args.value("rows",1);
    if (!(w%2) || !(h%2)) throw cymcp::Error("Grid","Use odd grid dimensions to include the central ray");
    const double pitch=args.value("spacing_cm",1.)*.01, minimum=args.value("minimum_cm",0.);
    const P start=origin-pitch*(x*(.5*(w-1))+y*(.5*(h-1)));
    std::vector<std::vector<double>> rays(std::size_t(w)*h);
    std::size_t budget=0,work=0;
    for (I i=0;i<mesh.indices.size()/3;++i) {
        if (!(i%2048)) cancel.check();
        auto tri=corners(mesh,i);
        for (auto& v:tri) {
            const auto d=v-start;
            v=P(glm::dot(x,d)/pitch,glm::dot(y,d)/pitch,glm::dot(z,d));
        }
        auto& [a,b,c]=tri;
        const double det=determinant(b-a,c-a);
        if (!det) continue;
        if (det<0) std::swap(b,c);
        const auto limits=[&](int dim,int size) {
            return std::pair{int(std::clamp(std::ceil(std::min({a[dim],b[dim],c[dim]})),0.,double(size))),
                             int(std::clamp(std::floor(std::max({a[dim],b[dim],c[dim]})),-1.,double(size-1)))};
        };
        auto [l,r]=limits(0,w);auto [bottom,top]=limits(1,h);
        auto owns=[](P u,P v,double e){return e>0 || (e==0 && (u.y<v.y || (u.y==v.y && u.x>v.x)));};
        for (int j=bottom;j<=top;++j) for (int k=l;k<=r;++k) {
            if (++work>150000000) throw cymcp::Error("Budget","Reduce the measurement grid");
            P p(k,j,0);
            const auto u=determinant(b-p,c-p),v=determinant(c-p,a-p),s=determinant(a-p,b-p);
            if (!owns(b,c,u)||!owns(c,a,v)||!owns(a,b,s)) continue;
            if (++budget>4000000) throw cymcp::Error("Budget","Too many section crossings");
            rays[j*w+k].push_back((a.z*u+b.z*v+c.z*s)/std::abs(det));
        }
    }
    Json values=Json::array(),cuts=Json::array();
    int missed=0,unpaired=0,thin=0;
    double smallest=1.e30,largest=0;
    for (int j=0;j<h;++j) for (int i=0;i<w;++i) {
        auto& hits=rays[j*w+i];
        std::sort(hits.begin(),hits.end());
        if (hits.empty()) {++missed;values.push_back(nullptr);}
        else if (hits.size()%2) {++unpaired;values.push_back(-1);}
        else {
            double length=0;
            for (std::size_t k=1;k<hits.size();k+=2) length+=hits[k]-hits[k-1];
            length*=100;
            values.push_back(length);
            smallest=std::min(smallest,length);
            largest=std::max(largest,length);
            thin+=length<minimum;
        }
        if (j==h/2) {
            const P base=start+pitch*(double(i)*x+double(j)*y);
            Json points=Json::array();
            for (auto hit:hits) if (points.size()<64) points.push_back(point(base+z*hit));
            cuts.push_back({{"origin_m",point(base)},{"hits",hits.size()},{"points_m",std::move(points)}});
        }
    }
    return {{"columns",w},{"rows",h},{"center_m",point(origin)},{"direction",point(z)},{"across",point(x)},
            {"spacing_cm",pitch*100},{"missed",missed},{"unpaired",unpaired},{"below_minimum",thin},
            {"min_cm",smallest==1.e30?Json(nullptr):Json(smallest)},{"max_cm",largest},
            {"center_cm",values[(h/2)*w+w/2]},{"cm",std::move(values)},{"section",std::move(cuts)}};
}

namespace {
Json crossing_delta(const Mesh& source,const Mesh& edited,const std::vector<I>& welded,
                    const cymcp::Cancellation& cancel) {
    const I count=I(source.indices.size()/3);
    std::vector<unsigned char> moved(count);
    I affected=0,collapsed=0;
    P low(1.e30),high(-1.e30);
    for (I i=0;i<count;++i) {
        if (!(i%8192)) cancel.check();
        auto before=corners(source,i),after=corners(edited,i);
        if (before!=after) {
            for (int j=0;j<3;++j) if (before[j]!=after[j]) {
                low=glm::min(low,glm::min(before[j],after[j]));
                high=glm::max(high,glm::max(before[j],after[j]));
            }
            moved[i]=1;
            ++affected;
            if (area2(before)>0 && area2(after)<area2(before)*1.e-8) ++collapsed;
        }
    }
    std::size_t introduced=0,previous=0,remaining=0;
    Json pairs=Json::array();
    const auto adjacent=[&](I a,I b) {
        for (I i=0;i<3;++i) for (I j=0;j<3;++j)
            if (welded[source.indices[3*a+i]]==welded[source.indices[3*b+j]]) return true;
        return false;
    };
    if (count) {
        const auto orig=[&](I t){return corners(source,t);};
        const auto current=[&](I t){return corners(edited,t);};
        candidate_pairs(count,orig,[&](I a,I b) {
            if (!adjacent(a,b) && intersect(orig(a),orig(b),false)) ++previous;
        },cancel);
        candidate_pairs(count,current,[&](I a,I b) {
            if (adjacent(a,b)) return;
            const auto t=current(a),u=current(b);
            if (!intersect(t,u,false)) return;
            if ((!moved[a]&&!moved[b]) || intersect(orig(a),orig(b),false)) {++remaining;return;}
            if (++introduced<=128) {
                const P lo=glm::max(glm::min(t[0],glm::min(t[1],t[2])),glm::min(u[0],glm::min(u[1],u[2])));
                const P hi=glm::min(glm::max(t[0],glm::max(t[1],t[2])),glm::max(u[0],glm::max(u[1],u[2])));
                pairs.push_back({{"triangles",{a,b}},{"bounds_center_m",point((lo+hi)*.5)}});
            }
        },cancel);
    }
    return {{"existing",previous},{"remaining",remaining},{"resolved",previous-remaining},
            {"moved_bounds_m",affected?Json::array({point(low),point(high)}):Json(nullptr)},
            {"introduced",introduced},{"new_pairs",std::move(pairs)},{"collapsed",collapsed},{"affected_triangles",affected}};
}

// Island membership follows welded edges whose two UV endpoint pairs agree.
Json distortion(const Mesh& before,const Mesh& after,const std::vector<I>& weld,const cymcp::Cancellation& cancel) {
    if (!before.uv_present) return nullptr;
    const I count=I(before.indices.size()/3);
    Groups groups(count);
    struct Edge {I a,b;std::array<float,4> uv;I triangle;};
    std::vector<Edge> edges;
    edges.reserve(before.indices.size());
    struct Metric { double a{},b{},uv{},old_stretch{},stretch{},risk{};I worst{},count{}; };
    std::map<I,Metric> metrics;
    for (I i=0;i<before.indices.size();++i) {
        if (!(i%8192)) cancel.check();
        auto a=before.indices[i],b=before.indices[next(i)];
        if (weld[a]>weld[b]) std::swap(a,b);
        auto u=before.vertices[a].uv,v=before.vertices[b].uv;
        edges.push_back({weld[a],weld[b],{u.x,u.y,v.x,v.y},i/3});
    }
    const auto key=[](const Edge& e){return std::tie(e.a,e.b,e.uv);};
    std::sort(edges.begin(),edges.end(),[&](const Edge& a,const Edge& b){return key(a)<key(b);});
    for (std::size_t i=1;i<edges.size();++i)
        if (key(edges[i-1])==key(edges[i])) groups.join(edges[i-1].triangle,edges[i].triangle);
    std::vector<Edge>().swap(edges);
    I changed=0,needs=0;
    Json ids=Json::array();
    const auto mark=[&](I triangle){++needs;if (ids.size()<4096) ids.push_back(triangle);};
    for (I i=0;i<count;++i) {
        if (!(i%8192)) cancel.check();
        const auto p=corners(before,i),q=corners(after,i),uv=corners(before,i,true);
        const double a=area2(p),b=area2(q),s=area2(uv);
        auto& m=metrics[groups.root(i)];
        m.a+=a;m.b+=b;m.uv+=s;
        if (!a || !b || !s) {if (p!=q) {++changed;mark(i);}continue;}
        auto stretch=[&](const T& t,double area) {
            const auto u=(t[1]-t[0])*(uv[2].y-uv[0].y)-(t[2]-t[0])*(uv[1].y-uv[0].y);
            const auto v=(t[2]-t[0])*(uv[1].x-uv[0].x)-(t[1]-t[0])*(uv[2].x-uv[0].x);
            const double r=(glm::dot(u,u)+glm::dot(v,v))/(2*area*s);
            return r+std::sqrt(std::max(0.,r*r-1));
        };
        const double old=stretch(p,a),now=stretch(q,b);
        m.old_stretch=std::max(m.old_stretch,old);m.stretch=std::max(m.stretch,now);
        if (p==q) continue;
        ++changed;++m.count;
        const double risk=std::max({std::sqrt(a/b),std::sqrt(b/a),now/old});
        if (risk>m.risk) {m.risk=risk;m.worst=i;}
        if (risk>1.25) mark(i);
    }
    std::vector<std::pair<I,Metric>> order;
    for (auto& item:metrics) if (item.second.count) order.push_back(item);
    std::sort(order.begin(),order.end(),[](auto& a,auto& b){return a.second.risk>b.second.risk;});
    Json items=Json::array();
    for (auto& [root,m]:order) {
        if (items.size()==32) break;
        items.push_back({{"island",root},{"worst_triangle",m.worst},{"max_change_factor",m.risk},
            {"before_px_per_m_1k",1024*std::sqrt(m.uv/m.a)},{"after_px_per_m_1k",1024*std::sqrt(m.uv/m.b)},
            {"stretch_before",m.old_stretch},{"stretch_after",m.stretch}});
    }
    return {{"changed_triangles",changed},{"review_triangles",needs},{"changed_islands",order.size()},
            {"review_threshold",1.25},{"review_ids",std::move(ids)},{"ranked",std::move(items)}};
}
}

Json check_deformation(const Mesh& before,Mesh& edited,bool reduce,const cymcp::Cancellation& cancel) {
    const auto alias=weld_positions(before,0);
    auto delta=crossing_delta(before,edited,alias.parent,cancel);
    const auto initial=delta;
    double factor=1;
    auto unsafe=[&]{return delta["introduced"]!=0 || delta["collapsed"]!=0;};
    if (unsafe() && reduce) {
        const auto proposed=edited.vertices;
        while (unsafe() && factor>1./32) {
            factor*=.5;
            for (I i=0;i<proposed.size();++i) {
                auto p=before.vertices[i].position;
                edited.vertices[i].position=p+float(factor)*(proposed[i].position-p);
            }
            delta=crossing_delta(before,edited,alias.parent,cancel);
        }
    }
    const auto valid=!unsafe();
    return {{"valid",valid},{"accepted_fraction",valid?factor:0.},{"requested",initial},{"evaluated",delta},
            {"uv_change",distortion(before,edited,alias.parent,cancel)}};
}
