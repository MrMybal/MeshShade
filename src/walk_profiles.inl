// SPDX-License-Identifier: GPL-3.0-or-later
// Inside VerticalFrame. Work in a single reference space for every material
// on a mounting point. Trim there first, so an opening follows the same bend.
struct ProfileSpace {
    Footprint base;
    double bottom,height,depthScale;
    WalkProfile form;
    ProfileSpace(Footprint f,double z,double h,double scale,const Json& v):
        base(f),bottom(z),height(h),depthScale(scale),form(v) {}
    XY uv(Point p) const {
        return {.5+base.local(XY(p)).x/(2*base.half.x),(p.z-bottom)/height};
    }
    Point deform(Point p) const {
        auto t=uv(p);
        return p+Point(base.other()*(form.offset(t.x,t.y)/depthScale),0.);
    }
    // Splitting the original faces is essential on glazing and long spars,
    // where there may be no vertices at all between the ends of the piece.
    std::shared_ptr<Mesh> bend(const Mesh& src) const {
        std::array<std::vector<double>,2> planes;
        for (auto k:form.spine) if (k.x>0 && k.x<1) planes[0].push_back(k.x);
        for (auto k:form.section) if (k.x>0 && k.x<1) planes[1].push_back(k.x);
        if (!form.spine.empty()) {
            double twist=0;
            for (std::size_t i=1;i<form.spine.size();++i) {
                auto d=form.spine[i]-form.spine[i-1];
                twist=std::max(twist,std::abs(d.z-d.y));
            }
            // Bound the error of planar triangles on a twisted strip.
            int steps=std::clamp(int(std::ceil(std::sqrt(twist/.04))),1,
                std::min(16,1+24/int(form.spine.size()-1)));
            for (int j=1;j<steps;++j) {
                for (std::size_t i=1;i<form.spine.size();++i)
                    planes[0].push_back(std::lerp(form.spine[i-1].x,form.spine[i].x,double(j)/steps));
                planes[1].push_back(double(j)/steps);
            }
            for (auto& list:planes) {
                std::ranges::sort(list);
                list.erase(std::unique(list.begin(),list.end()),list.end());
            }
        }
        auto out=std::make_shared<Mesh>();
        struct Node { Vertex vertex; XY t; };
        using Polygon=std::array<Node,12>;
        auto emit=[&](const Polygon& a,int n) {
            for (int j=2;j<n;++j) {
                Vertex tri[]{a[0].vertex,a[j-1].vertex,a[j].vertex};
                for (auto& v:tri) v.position=glm::vec3(deform(Point(v.position)));
                auto normal=glm::cross(tri[1].position-tri[0].position,tri[2].position-tri[0].position);
                if (glm::dot(normal,normal)<1.e-16f) continue;
                normal=glm::normalize(normal);
                for (auto& v:tri) {
                    v.normal=normal;
                    out->indices.push_back(std::uint32_t(out->vertices.size()));
                    out->vertices.push_back(v);
                }
            }
        };
        auto strips=[&](int dim,Polygon poly,int n,auto fn) {
            double low=poly[0].t[dim],high=low;
            for (int i=1;i<n;++i) {
                low=std::min(low,poly[i].t[dim]);high=std::max(high,poly[i].t[dim]);
            }
            for (double at:planes[dim]) {
                if (at<=low+1.e-8) continue;
                if (at>=high-1.e-8) break;
                Polygon left{},right{};
                int a=0,b=0;
                for (int j=0;j<n;++j) {
                    auto& p=poly[j];auto& q=poly[(j+1)%n];
                    double u=p.t[dim]-at,v=q.t[dim]-at;
                    if (u<=0) left[a++]=p;
                    if (u>=0) right[b++]=p;
                    if (u*v>=0) continue;
                    double amount=u/(u-v);float f=float(amount);
                    Vertex x=p.vertex;
                    x.position=glm::vec3(glm::mix(Point(p.vertex.position),Point(q.vertex.position),amount));
                    x.uv=glm::mix(p.vertex.uv,q.vertex.uv,f);
                    x.mask=glm::mix(p.vertex.mask,q.vertex.mask,f);
                    x.wear=glm::mix(p.vertex.wear,q.vertex.wear,f);
                    Node cut{x,glm::mix(p.t,q.t,amount)};
                    left[a++]=right[b++]=cut;
                }
                if (a>=3) fn(left,a);
                if (b<3) return;
                std::copy_n(right.begin(),b,poly.begin());n=b;
            }
            if (n>=3) fn(poly,n);
        };
        Polygon tri{};
        for (std::size_t j=0;j+2<src.indices.size();j+=3) {
            for (int k=0;k<3;++k) {
                auto& v=src.vertices[src.indices[j+k]];
                tri[k]={v,uv(Point(v.position))};
            }
            strips(0,tri,3,[&](const Polygon& part,int n){strips(1,part,n,emit);});
        }
        return out;
    }
    Json info(const Json& item,double scale=1.) const {
        Json result={{"spine",item.at("spine")},{"profile",item.at("profile")},
            {"span",base.half.x*2*scale},{"openings",Json::array()}};
        for (auto hole:item.at("openings")) {
            double t=value(hole,"at"),z=value(hole,"sill");
            hole["offset"]=form.offset(t,z/height);
            result["openings"].push_back(std::move(hole));
        }
        return result;
    }
};

ProfileSpace hull_space(const Json& v,const Json& src) const {
    const auto& frame=v.at("frame");
    const auto axis=frame.at("axis").get<int>();
    auto read=[&](const char* k) {
        auto& xyz=frame.at(k);
        const auto z=value(src,"z");
        return Point(xyz.at(0).get<double>(),xyz.at(1).get<double>(),warp(z+xyz.at(2).get<double>())-z);
    };
    auto lo=read("lo"),hi=read("hi");
    auto half=(hi-lo)*.5;
    return ProfileSpace(Footprint(XY(hi+lo)*.5,{half[axis],half[1-axis]},axis==0?XY(1,0):XY(0,1)),
        lo.z,hi.z-lo.z,value(v,axis==0?"sy":"sx"),v);
}
static std::shared_ptr<Mesh> hull_shape(const Mesh& original,const ProfileSpace& space,const Json& v,
                                        const std::vector<glm::vec3>& displacements) {
    auto mesh=std::make_shared<Mesh>(original);
    // Positions still have their reference values for the cut. The scratch
    // normal channel carries the displacement through the clipper, including
    // its interpolation at the new jambs. Final face normals are rebuilt.
    if (!displacements.empty())
        for (std::size_t j=0;j<mesh->vertices.size();++j) mesh->vertices[j].normal=displacements[j];
    const auto uScale=value(v,space.base.axis.x==1?"sx":"sy"),zScale=value(v,"sz");
    for (auto& hole:v.at("openings")) if (hole.at("open").get<bool>()) {
        auto f=space.base;
        f.center=f.world((value(hole,"at")*2-1)*f.half.x,0);
        f.half.x=value(hole,"width")*.5/uScale;
        if (v.contains("topology"))
            for (auto& vertex:original.vertices)
                f.half.y=std::max(f.half.y,std::abs(f.local(XY(vertex.position)).y));
        f.half.y+=.05;
        const double low=space.bottom+value(hole,"sill")/zScale;
        auto high=low+value(hole,"height")/zScale;
        Object local;local.mesh=mesh;
        auto out=std::make_shared<Mesh>();
        if (Opening{f,low-.0001,high+.0001}.trim(local,*out)) mesh=std::move(out);
    }
    if (!displacements.empty()) for (auto& vertex:mesh->vertices) vertex.position+=vertex.normal;
    return space.form.active()?space.bend(*mesh):mesh;
}
