// SPDX-License-Identifier: GPL-3.0-or-later
// Included by walk_sync.cpp after the floor and shaft mesh primitives.
namespace {
struct FloorChange {
    // At every vertex or intersection the order of the boundary segments can change.
    // Between two consecutive ordinates the signed difference is a set of trapezoids.
    struct Line {
        XY a,b;
        int bit;
        double x(double y) const { return a.x+(b.x-a.x)*((y-a.y)/(b.y-a.y)); }
    };
    struct Strip {
        double y,Y,left,right,topLeft,topRight;
        bool fill;
        std::pair<double,double> span(double v) const {
            auto t=(v-y)/(Y-y);
            return {std::lerp(left,topLeft,t),std::lerp(right,topRight,t)};
        }
        Opening volume(double z) const {
            const double a=std::min(left,topLeft),b=std::max(right,topRight);
            auto center=XY((a+b)*.5,(y+Y)*.5);
            return {Footprint(center,XY((b-a)*.5,(Y-y)*.5),{1,0}),z-.45,z+.274,true,
                    {(left+topLeft)*.5-center.x,(right+topRight)*.5-center.x},
                    {(topLeft-left)/(Y-y),(topRight-right)/(Y-y)}};
        }
        template<class F> void pixels(const Walk::Map& grid,F fn) const {
            const auto o=grid.origin;
            const double r=grid.scale;
            for (int j=std::max(0,int(std::ceil((y+o.y)*r)));j<grid.h && j<(Y+o.y)*r;++j) {
                auto [a,b]=span(j/r-o.y);
                for (int i=std::max(0,int(std::ceil((a+o.x)*r)));i<grid.w && i<(b+o.x)*r;++i)
                    fn(j*grid.w+i);
            }
        }
        void surface(Mesh& m,double z) const {
            const XY p[]={{left,y},{right,y},{topRight,Y},{topLeft,Y}};
            for (int face:{-1,1}) for (int k:{1,2}) {
                if (std::abs(FloorOutline::cross(p[k]-p[0],p[k+1]-p[0]))<1.e-10) continue;
                for (int j:{0,face>0?k:k+1,face>0?k+1:k}) {
                    m.indices.push_back(std::uint32_t(m.vertices.size()));
                    m.vertices.push_back({glm::vec3(p[j],z-(face<0?.21:0)),{0,0,float(face)},{.36f,.44f},.48f,0});
                }
            }
        }
    };
    FloorOutline before,after;
    std::vector<Strip> strips;
    std::vector<FloorOutline::Edge> edges;
    double add=0,remove=0;
    FloorChange(const Json& old,const Json& next):before(old),after(next) {
        std::vector<Line> lines;
        std::vector<double> ys;
        auto collect=[&](auto& shape,int bit) {
            for (auto& ring:shape.rings) {
                XY a=ring.back();
                for (auto b:ring) {
                    if (a.y!=b.y) lines.push_back(a.y<b.y?Line{a,b,bit}:Line{b,a,bit});
                    ys.push_back(a.y);
                    a=b;
                }
            }
        };
        collect(before,1);
        const auto first=lines.size();
        collect(after,2);
        for (std::size_t i=0;i<first;++i) for (std::size_t j=first;j<lines.size();++j) {
            auto& a=lines[i]; auto& b=lines[j];
            const auto v=std::max(a.a.y,b.a.y),u=std::min(a.b.y,b.b.y);
            if (v>=u) continue;
            const auto d=a.x(v)-b.x(v),e=a.x(u)-b.x(u);
            if (d*e<0) ys.push_back(v+(u-v)*d/(d-e));
        }
        std::ranges::sort(ys);
        std::vector<const Line*> active;
        for (std::size_t j=1;j<ys.size();++j) {
            const auto y=ys[j-1],Y=ys[j],mid=.5*(y+Y);
            if (Y-y<1.e-7) continue;
            active.clear();
            for (auto& e:lines) if (e.a.y<mid && e.b.y>mid) active.push_back(&e);
            std::ranges::sort(active,{},[&](auto p){return p->x(mid);});
            int state=0;
            const Line* last=nullptr;
            for (auto e:active) {
                if (last && (state==1 || state==2)) {
                    const double width=e->x(mid)-last->x(mid);
                    if (width>1.e-7) {
                        strips.push_back({y,Y,last->x(y),e->x(y),last->x(Y),e->x(Y),state==2});
                        (state==2?add:remove)+=width*(Y-y);
                    }
                }
                last=e; state^=e->bit;
            }
        }
        // Only new boundaries receive steel edge protection. Unmodified
        // details, thresholds and shaft trims retain their original materials.
        for (auto& r:after.rings) {
            auto a=r.back();
            for (auto b:r) {
                bool same=false;
                for (auto& u:before.rings) {
                    auto c=u.back();
                    for (auto d:u) {
                        if (std::abs(FloorOutline::cross(d-c,a-c))<1e-7 &&
                            std::abs(FloorOutline::cross(d-c,b-c))<1e-7 &&
                            glm::dot(a-c,a-d)<=1e-7 && glm::dot(b-c,b-d)<=1e-7) same=true;
                        c=d;
                    }
                    if (same) break;
                }
                if (!same) edges.push_back({a,b});
                a=b;
            }
        }
    }
    template<class F> void trim_edges(FrameMesh& slab,double z,F fn) const {
        for (auto [a,b]:edges) {
            const auto w=glm::length(b-a);
            slab.f=Footprint((a+b)*.5,{w*.5,.05},(b-a)/w);
            slab.box(0,0,z-.225,w,.105,.25,1);
            slab.box(0,0,z+.025,w,.12,.07,2);
            slab.box(0,0,z+.53,w,.06,.065,0);
            slab.box(0,0,z+1.04,w,.08,.08,2);
            int steps=int(std::ceil(w/2.5));
            for (int i=0;i<=steps;++i) slab.box(w*(double(i)/steps-.5),0,z,.08,.08,1.08,1);
            fn(slab.f);
        }
    }
};
} // namespace
