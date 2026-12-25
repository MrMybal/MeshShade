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
