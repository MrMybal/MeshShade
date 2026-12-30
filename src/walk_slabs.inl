// SPDX-License-Identifier: GPL-3.0-or-later
// Included after the collision rasterizer in walk_sync.cpp.
namespace {
struct Footprint {
    XY center,half,axis;
    Footprint(XY c,XY h,XY a):center(c),half(h),axis(a) {}
    explicit Footprint(const Json& item):center(item.at("x").get<double>(),item.at("y").get<double>()),
        half(item.at("width").get<double>()*.5,item.at("depth").get<double>()*.5) {
        double a=glm::radians(item.at("yaw").get<double>());
        axis={std::cos(a),std::sin(a)};
    }
    XY other() const { return {-axis.y,axis.x}; }
    XY world(double x,double y) const { return center+axis*x+other()*y; }
    XY local(XY p) const { return {glm::dot(p-center,axis),glm::dot(p-center,other())}; }
    bool contains(XY p,double pad=0) const {
        return glm::all(glm::lessThanEqual(glm::abs(local(p)),half+pad));
    }
    template<class F> void pixels(Walk::Map& grid,double margin,F fn) const {
        const XY r=glm::abs(axis)*(half.x+margin)+glm::abs(other())*(half.y+margin);
        auto lo=glm::max(glm::ivec2((center-r+grid.origin)*grid.scale),glm::ivec2(0));
        auto hi=glm::min(glm::ivec2((center+r+grid.origin)*grid.scale+1.),glm::ivec2(grid.w-1,grid.h-1));
        for (int y=lo.y;y<=hi.y;++y) for (int x=lo.x;x<=hi.x;++x) {
            int k=x+y*grid.w;
            XY d=glm::abs(local(grid.center(k)));
            if (d.x<=half.x+margin && d.y<=half.y+margin) fn(k,d);
        }
    }
};

struct Opening {
    Footprint frame;
    double bottom,top;
    bool floor_only=false;
    XY intercept{},slope{};
    Point local(Point p) const { return Point(frame.local(XY(p)),p.z); }
    // Clip a triangle to the exterior of a rotated rectangular prism. Preserve
    // vertex colour and material mode and interpolate the attributes at each cut.
    bool trim(const Object& o,Mesh& out) const {
        const glm::dquat rot(object_orientation(o.rotation));
        const auto world=[&](const Vertex& v) { return Point(o.position)+rot*Point(o.scale*v.position); };
        const auto& mesh=*o.mesh;
        Point lo(-frame.half,bottom),hi(frame.half,top);
        bool changed=false;
        struct Corner { Vertex v; Point q; };
        std::array<Corner,12> a,b,c;
        auto emit=[](Mesh& target,const auto& polygon,int count) {
            for (int j=2;j<count;++j) for (int k:{0,j-1,j}) {
                target.indices.push_back(std::uint32_t(target.vertices.size()));
                target.vertices.push_back(polygon[k].v);
            }
        };
        for (std::size_t i=0;i+2<mesh.indices.size();i+=3) {
            Point low(1e12),high(-1e12);
            for (int k=0;k<3;++k) {
                auto& v=mesh.vertices[mesh.indices[i+k]];
                a[k]={v,local(world(v))};
                low=glm::min(low,a[k].q); high=glm::max(high,a[k].q);
            }
            if (glm::any(glm::greaterThan(low,hi)) || glm::any(glm::lessThan(high,lo)) ||
                (floor_only && (high.z>top || low.z<bottom))) {
                emit(out,a,3); continue;
            }
            int n=3;
            for (int plane=0;plane<6 && n>=3;++plane) {
                int l=plane/2;
                const double dir=plane%2?-1.:1.,bound=plane%2?hi[l]:lo[l];
                int nb=0,nc=0;
                for (int j=0;j<n;++j) {
                    auto& p=a[j]; auto& q=a[(j+1)%n];
                    auto distance=[&](const Point& pos){
                        const auto limit=floor_only && l==0 ? intercept[plane]+slope[plane]*pos.y : bound;
                        return dir*(pos[l]-limit);
                    };
                    const double u=distance(p.q),v=distance(q.q);
                    if (u>=0) b[nb++]=p; else c[nc++]=p;
                    if ((u<0)==(v<0)) continue;
                    const float t=float(u/(u-v));
                    Vertex cut=p.v;
                    cut.position=glm::mix(p.v.position,q.v.position,t);
                    cut.normal=glm::mix(p.v.normal,q.v.normal,t);
                    cut.uv=glm::mix(p.v.uv,q.v.uv,t);
                    cut.mask=glm::mix(p.v.mask,q.v.mask,t);
                    c[nc++]=b[nb++]={cut,glm::mix(p.q,q.q,double(t))};
                }
                emit(out,c,nc);
                std::copy_n(b.begin(),nb,a.begin()); n=nb;
            }
            if (n>=3) changed=true;
        }
        return changed;
    }
};

// Modular steel structure. All pieces use the same local datum as the
// collision perimeter. The top of a slab is the navigable elevation.
struct FrameMesh {
    Footprint f;
    std::shared_ptr<Mesh> mesh=std::make_shared<Mesh>();
    explicit FrameMesh(Footprint frame):f(frame) {}
    void box(double x,double y,double z,double w,double d,double h,int paint) {
        if (w<.0001 || d<.0001 || h<.0001) return;
        static constexpr int faces[6][4]={{0,2,3,1},{4,5,7,6},{0,1,5,4},{1,3,7,5},{3,2,6,7},{2,0,4,6}};
        static const glm::vec3 colors[]={{.16,.22,.26},{.045,.075,.09},{.93,.44,.07},{.57,.67,.68},
                                           {.07,.68,.59},{.87,.91,.85},{.36,.44,.48}};
        glm::vec3 p[8];
        for (int j=0;j<8;++j)
            p[j]=glm::vec3(f.world(x+((j&1)?.5:-.5)*w,y+((j&2)?.5:-.5)*d),z+((j&4)?h:0.));
        for (auto& idx:faces) {
            auto n=glm::normalize(glm::cross(p[idx[1]]-p[idx[0]],p[idx[2]]-p[idx[0]]));
            for (int k:{0,1,2,0,2,3}) {
                mesh->indices.push_back(std::uint32_t(mesh->vertices.size()));
                mesh->vertices.push_back({p[idx[k]],n,glm::vec2(colors[paint]),colors[paint].z,paint==5?2.f:0.f});
            }
        }
    }
    void deck(double z,double thick) {
        const double x=f.half.x,y=f.half.y;
        box(0,0,z-thick,x*2,y*2,thick,6);
        for (double a=-x+2;a<x-.1;a+=2) box(a,0,z,.016,y*2,.004,0);
        for (double a=-y+2;a<y-.1;a+=2) box(0,a,z,x*2,.016,.004,0);
        for (double s:{-1.,1.}) {
            for (double h:{.08,.56,1.08}) {
                box(s*(x-.08),0,z+h,.11,2*y,.085,h>1?2:1);
                box(0,s*(y-.08),z+h,2*x,.11,.085,h>1?2:1);
            }
            for (double a=-x+.1;a<x;a+=2.5) box(a,s*(y-.08),z,.095,.095,1.13,0);
            for (double a=-y+.1;a<y;a+=2.5) box(s*(x-.08),a,z,.095,.095,1.13,0);
            box(s*(x-.48),0,z+.006,.09,2*y-.9,.006,2);
            box(0,s*(y-.48),z+.006,2*x-.9,.09,.006,2);
        }
    }
    void shaft(double low,double high,const std::vector<double>& open) {
        double x=f.half.x,y=f.half.y;
        for (double s:{-1.,1.}) for (double t:{-1.,1.}) {
            box(s*(x-.11),t*(y-.11),low-.4,.24,.24,high-low+3.45,1);
            box(s*(x-.24),t*(y-.24),low,.055,.055,high-low+3.,2);
        }
        auto ring=[&](double z,double h,double thickness,int paint) {
            for (double s:{-1.,1.}) {
                box(s*(x-.06),0,z,thickness,y*2,h,paint);
                box(0,s*(y-.06),z,x*2,thickness,h,paint);
            }
        };
        double begin=low-.4;
        for (auto z:open) {
            ring(begin,z-begin,.14,0);
            ring(z-.16,.16,.22,1);
            ring(z+2.56,.19,.21,1);
            ring(z+2.52,.04,.22,5);
            for (double s:{-1.,1.}) for (double t:{-1.,1.})
                box(s*(x-.16),t*(y-.16),z+.92,.22,.22,.28,4);
            begin=z+2.75;
        }
        ring(begin,high+3.-begin,.14,0);
        box(0,0,high+3.,2*x,2*y,.14,1);
    }
    void cabin(double z) {
        double x=f.half.x,y=f.half.y;
        box(0,0,z-.21,2*x,2*y,.224,1);
        box(0,0,z+.014,2*x-.25,2*y-.25,.012,2);
        box(0,0,z+.026,2*x-.47,2*y-.47,.012,0);
        for (int i=-4;i<=4;++i) box(i*x*.14,0,z+.039,.032,y*1.25,.004,1);
        box(0,0,z+2.61,2*x-.6,2*y-.6,.12,0);
        for (double s:{-1.,1.}) box(s*(x-.49),0,z+2.57,.13,2*y-.86,.04,5);
    }
};
} // namespace
