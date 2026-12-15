// SPDX-License-Identifier: GPL-3.0-or-later
#include "meshshade/session.hpp"
#include <algorithm>
#include <cmath>
#include <limits>
#include <map>
#include <numeric>
#include <set>
#include <unordered_map>
#include <glm/common.hpp>
#include <glm/geometric.hpp>

namespace meshshade {
namespace {
using I=std::uint32_t;
using V=glm::vec3;
using D=glm::dvec3;
using cymcp::Error;
using cymcp::Json;
using Face=std::array<I,3>;
constexpr I invalid=UINT32_MAX;
struct Triangle { Face v; I slot; };
std::vector<Triangle> triangles(const Mesh& mesh) {
    std::vector<Triangle> faces;
    std::size_t cursor=0;
    for (std::size_t i=0;i<mesh.face_count();++i)
        for (std::size_t k=0;k<mesh.face_width(i);k+=3,cursor+=3) {
            const auto v=mesh.indices.data()+cursor;
            faces.push_back({{v[0],v[1],v[2]},mesh.slot(i)});
        }
    return faces;
}
struct Edge { I a,b,face; };
struct Candidate { double cost; I from,to; };
struct Quadric {
    double xx{},xy{},xz{},yy{},yz{},zz{};
    void add(D n, double area) {
        xx+=area*n.x*n.x; xy+=area*n.x*n.y; xz+=area*n.x*n.z;
        yy+=area*n.y*n.y; yz+=area*n.y*n.z; zz+=area*n.z*n.z;
    }
    double error(D d) const {
        return d.x*d.x*xx + d.y*d.y*yy + d.z*d.z*zz +
               2*(d.x*d.y*xy+d.x*d.z*xz+d.y*d.z*yz);
    }
};
}

Mesh simplify_level(const Mesh& mesh,double ratio,double sharp,const cymcp::Cancellation& cancellation) {
    auto faces=triangles(mesh);
    const auto n=mesh.vertices.size();
    const auto target=std::max<std::size_t>(1,std::llround(faces.size()*ratio));
    const auto pos=[&](I i){return D(mesh.vertices[i].position);};
    const auto normal=[&](Face v){return glm::cross(pos(v[1])-pos(v[0]),pos(v[2])-pos(v[0]));};
    const double limit=std::cos(glm::radians(sharp));
    // Endpoint collapses preserve original attributes exactly. Independent
    // vertex stars are processed in rounds, ordered by local plane error.
    while (faces.size()>target+1) {
        cancellation.check();
        std::vector<std::vector<I>> ring(n);
        std::vector<Quadric> quadrics(n);
        std::vector<D> normals(faces.size());
        std::vector<Edge> edges;
        edges.reserve(faces.size()*3);
        std::vector<bool> locked(n);
        for (I t=0;t<faces.size();++t) {
            const auto v=faces[t].v;
            auto cross=normal(v);
            const auto area=glm::length(cross);
            normals[t]=area?cross/area:D(0);
            for (int k=0;k<3;++k) {
                const auto a=v[k], b=v[(k+1)%3];
                if (!area || mesh.vertices[a].mask>.5f) locked[a]=true;
                ring[a].push_back(t);
                quadrics[a].add(normals[t],area);
                edges.push_back({std::min(a,b),std::max(a,b),t});
            }
        }
        std::sort(edges.begin(),edges.end(),[](auto a,auto b){return std::tie(a.a,a.b)<std::tie(b.a,b.b);});
        std::vector<Candidate> queue;
        for (std::size_t i=0,end;i<edges.size();i=end) {
            const auto [a,b,t]=edges[i];
            end=i+1;
            while (end<edges.size() && edges[end].a==a && edges[end].b==b) ++end;
            const auto other=edges[end-1].face;
            // Open edges, split UV/normal seams, slot boundaries and creases are stationary.
            if (end-i!=2 || faces[t].slot!=faces[other].slot || glm::dot(normals[t],normals[other])<limit) {
                locked[a]=locked[b]=true;
                continue;
            }
            const auto delta=pos(a)-pos(b);
            const auto bias=glm::dot(delta,delta)*1.e-9;
            queue.push_back({quadrics[a].error(delta)+bias,a,b});
            queue.push_back({quadrics[b].error(delta)+bias,b,a});
        }
        std::sort(queue.begin(),queue.end(),[](auto a,auto b){
            return std::tie(a.cost,a.from,a.to)<std::tie(b.cost,b.from,b.to);
        });
        std::vector<bool> busy(n),removed(faces.size());
        std::size_t deleted=0;
        for (const auto& [cost,a,b]:queue) {
            if (faces.size()-deleted<=target+1) break;
            if (locked[a] || busy[a] || busy[b]) continue;
            // The one-rings must have exactly the link of the contracted edge
            // in common. Reject flips, duplicate triangles and UV folds.
            std::set<I> around;
            std::set<std::pair<I,I>> opposite;
            bool valid=true;
            unsigned shared=0;
            for (auto t:ring[a]) {
                const auto& f=faces[t].v;
                for (I k:f) if (k!=a && k!=b) around.insert(k);
                if (std::ranges::find(f,b)!=f.end()) { ++shared; continue; }
                auto v=f;
                const auto j=std::ranges::find(v,a)-v.begin();
                v[j]=b;
                const auto u=v[(j+1)%3], w=v[(j+2)%3];
                opposite.emplace(std::min(u,w),std::max(u,w));
                const auto nd=normal(v);
                if (glm::dot(normals[t],nd)<=.25*glm::length(nd)) {valid=false;break;}
                const auto signed_uv=[&](I vertex) {
                    const auto p=mesh.vertices[vertex].uv-mesh.vertices[u].uv;
                    const auto q=mesh.vertices[w].uv-mesh.vertices[u].uv;
                    return double(p.x)*q.y-double(p.y)*q.x;
                };
                if (signed_uv(a)!=0 && signed_uv(a)*signed_uv(b)<=0) {valid=false;break;}
            }
            if (!valid || shared!=2) continue;
            std::set<I> common;
            for (auto t:ring[b]) {
                const auto& v=faces[t].v;
                for (I k:v) if (around.contains(k)) common.insert(k);
                const auto j=std::ranges::find(v,b)-v.begin();
                const auto u=v[(j+1)%3], w=v[(j+2)%3];
                if (opposite.contains({std::min(u,w),std::max(u,w)})) valid=false;
            }
            if (!valid || common.size()!=2) continue;
            for (auto t:ring[b]) for (I k:faces[t].v) busy[k]=true;
            for (auto t:ring[a]) {
                auto& v=faces[t].v;
                for (I k:v) busy[k]=true;
                if (std::ranges::find(v,b)!=v.end()) {removed[t]=true;++deleted;}
                else std::replace(v.begin(),v.end(),a,b);
            }
        }
        if (!deleted) break;
        std::size_t written=0;
        for (std::size_t i=0;i<faces.size();++i) if (!removed[i]) faces[written++]=faces[i];
        faces.resize(written);
    }
    Mesh result;
    result.custom_normals=true;
    std::vector<I> remap(n,invalid);
    for (const auto& f:faces) {
        for (I v:f.v) {
            if (remap[v]==invalid) {
                remap[v]=I(result.vertices.size());
                result.vertices.push_back(mesh.vertices[v]);
                result.copy_channels(mesh,v);
            }
            result.indices.push_back(remap[v]);
        }
        if (!mesh.face_materials.empty()) result.face_materials.push_back(f.slot);
    }
    return result;
}

// Scan local Z columns at voxel centres, retaining multiple occupied intervals.
// A "base" extends only columns which hit the source. Protected boxes always
// restore the sampled source, including empty cells under intentional arches.
Mesh volume_surface(const Mesh& mesh, const Json& options, Json& report, const cymcp::Cancellation& cancellation, const Mesh* operand) {
    if (mesh.indices.empty()) throw Error("Volume","Select a nonempty surface");
    D lo(mesh.vertices.front().position),hi=lo;
    for (const auto& v:mesh.vertices) {
        lo=glm::min(lo,D(v.position));
        hi=glm::max(hi,D(v.position));
    }
    if (operand) for (const auto& v:operand->vertices) {
        lo=glm::min(lo,D(v.position));
        hi=glm::max(hi,D(v.position));
    }
    const D extent=hi-lo;
    if (std::min({extent.x,extent.y,extent.z})<1.e-7) throw Error("Volume","A three-dimensional input is required");
    D size=extent;
    if (options.contains("dimensions")) {
        const auto& d=options.at("dimensions");
        size=D(d[0].get<double>(),d[1].get<double>(),d[2].get<double>());
    }
    const auto resolution=options.value("resolution",96);
    const auto cell=std::max({size.x,size.y,size.z})/resolution;
    const auto shape=glm::ivec3(glm::ceil(size/cell));
    if (std::min({shape.x,shape.y,shape.z})<3) throw Error("Volume","Increase resolution for thin parts");
    const int nx=shape.x+2, ny=shape.y+2, nz=shape.z+2, plane=nx*ny;
    const auto mode=options.value("mode","solid");
    const double strength=options.value("strength",1.);
    const auto scan=[&](const Mesh& input) {
        const auto point=[&](I i){return (D(input.vertices[i].position)-lo)/extent*D(shape);};
        std::vector<std::vector<double>> columns(plane);
        for (std::size_t i=0;i<input.indices.size();i+=3) {
            if (i%12288==0) cancellation.check();
            const auto a=point(input.indices[i]),b=point(input.indices[i+1]),c=point(input.indices[i+2]);
            const auto u=b-a,v=c-a;
            const double det=u.x*v.y-u.y*v.x;
            if (std::abs(det)<1.e-14) continue;
            const auto low=glm::ivec3(glm::floor(glm::min(a,glm::min(b,c))));
            const auto high=glm::ivec3(glm::ceil(glm::max(a,glm::max(b,c))));
            for (int y=std::max(0,low.y);y<std::min(shape.y,high.y);++y)
                for (int x=std::max(0,low.x);x<std::min(shape.x,high.x);++x) {
                    const double dx=x+.500000133-a.x,dy=y+.500000271-a.y;
                    const double s=(dx*v.y-dy*v.x)/det,t=(dy*u.x-dx*u.y)/det;
                    if (s>=0 && t>=0 && s+t<=1) columns[1+x+nx*(y+1)].push_back(a.z+u.z*s+v.z*t);
                }
        }
        for (auto& hits:columns) {
            std::sort(hits.begin(),hits.end());
            hits.erase(std::unique(hits.begin(),hits.end(),[](double a,double b){return std::abs(a-b)<1.e-8;}),hits.end());
        }
        return columns;
    };
    const auto columns=scan(mesh);
    const auto second=operand?scan(*operand):std::vector<std::vector<double>>{};
    struct Box { D low,high; };
    std::vector<Box> protected_regions;
    if (options.contains("protect")) for (const auto& box:options.at("protect")) {
        const auto bound=[&](const char* key) {
            const auto v=box.at(key).get<std::array<double,3>>();
            return (D(v[0],v[1],v[2])-lo)/extent*D(shape);
        };
        Box value{bound("min"),bound("max")};
        if (glm::any(glm::greaterThanEqual(value.low,value.high))) throw Error("Volume","Invalid protection box");
        protected_regions.push_back(value);
    }
    std::vector<std::uint8_t> voxels(plane*nz);
    std::size_t before=0,after=0,odd=0,protected_count=0,changes=0;
    std::array<std::vector<unsigned char>,3> views;
    for (auto& view:views) view.resize((resolution+2)*(resolution+2));
    for (int y=1;y<ny-1;++y) for (int x=1;x<nx-1;++x) {
        auto& hits=columns[x+y*nx];
        const auto& other=operand?second[x+y*nx]:hits;
        if (hits.empty() && other.empty()) continue;
        if (operand) odd+=other.size()%2;
        odd+=hits.size()%2;
        for (int z=1;z<nz-1;++z) {
            const D p(x-.5,y-.5,z-.5);
            // Do not turn an unmatched intersection into an infinite solid.
            const auto below=std::size_t(std::upper_bound(hits.begin(),hits.end(),p.z)-hits.begin());
            const bool raw=below<hits.size() && below%2;
            bool filled=raw;
            if (operand) {
                const auto n=std::size_t(std::upper_bound(other.begin(),other.end(),p.z)-other.begin());
                const bool inside=n<other.size() && n%2;
                if (mode=="union") filled=raw||inside;
                if (mode=="difference") filled=raw&&!inside;
                if (mode=="intersection") filled=raw&&inside;
            }
            if (mode=="base") filled|=p.z<=hits.back() && p.z>=(1-strength)*hits.front();
            if (mode=="envelope") filled|=p.z>=hits.front() && p.z<=hits.back();
            for (const auto& box:protected_regions) {
                if (glm::all(glm::greaterThanEqual(p,box.low)) && glm::all(glm::lessThanEqual(p,box.high))) {
                    filled=raw;
                    ++protected_count;
                    break;
                }
            }
            before+=raw;
            after+=filled;
            changes+=raw!=filled;
            voxels[x+y*nx+z*plane]=filled;
            const auto bits=unsigned(raw)+2*unsigned(filled);
            views[0][x+nx*y]|=bits;
            views[1][x+nx*z]|=bits;
            views[2][y+ny*z]|=bits;
        }
    }
    if (operand && odd) throw Error("Volume","Unpaired crossings. Check that both operands are closed");
    if (!after) throw Error("Volume","No occupied cells. Check resolution or use a closed input");
    Json silhouette=Json::object();
    for (int k=0;k<3;++k) {
        std::size_t changed=0,covered=0;
        for (auto value:views[k]) {changed+=value==1 || value==2; covered+=value!=0;}
        silhouette[std::array{"xy","xz","yz"}[k]]=double(changed)/covered;
    }
    report["grid"]={shape.x,shape.y,shape.z};
    report["silhouette_change"]=std::move(silhouette);
    report["protected_voxels"]=protected_count;
    report["changed_voxels"]=changes;
    report["odd_columns"]=odd;
    const auto unit=size.x*size.y*size.z/(double(shape.x)*shape.y*shape.z);
    report["original_voxel_m3"]=before*unit;
    report["reconstructed_voxel_m3"]=after*unit;
    report["mode"]=mode;
    report["dimensions"]={size.x,size.y,size.z};
    // Filter the field before interpolation to suppress voxel stair steps.
    // The ghost layer stays empty, closing the surface on all six sides.
    const auto smooth=options.value("smooth",3);
    std::vector<float> density(voxels.begin(),voxels.end());
    if (smooth) {
        std::vector<float> temp(density);
        for (int pass=0;pass<std::min(5,smooth);++pass) for (int axis:{1,nx,plane}) {
            cancellation.check();
            for (int z=1;z<nz-1;++z) for (int y=1;y<ny-1;++y) {
                const int start=1+y*nx+z*plane;
                for (int i=start;i<start+shape.x;++i)
                    temp[i]=.25f*(density[i-axis]+2*density[i]+density[i+axis]);
            }
            density.swap(temp);
        }
    }
    const float threshold=smooth?.4999f:.5f;
    for (std::size_t i=0;i<voxels.size();++i) voxels[i]=density[i]>threshold;
    // A consistent tetrahedralization of neighbouring cells resolves diagonal
    // ambiguities. All incident tetrahedra reuse the exact same edge intersection.
    Mesh out;
    std::unordered_map<std::uint64_t,I> crossing;
    const auto position=[&](int i){return V(i%nx,(i/nx)%ny,i/plane);};
    const auto mid=[&](int i,int j) {
        const auto key=(std::uint64_t(std::min(i,j))<<32)|I(std::max(i,j));
        auto [it,inserted]=crossing.try_emplace(key,I(out.vertices.size()));
        if (inserted) {
            Vertex v;
            const auto fraction=std::clamp((threshold-density[i])/(density[j]-density[i]),.02f,.98f);
            v.position=glm::mix(position(i),position(j),fraction);
            out.vertices.push_back(v);
        }
        return it->second;
    };
    const auto emit=[&](I a,I b,I c,V outward) {
        const auto q=out.vertices[a].position;
        if (glm::dot(glm::cross(out.vertices[b].position-q,out.vertices[c].position-q),outward)<0) std::swap(b,c);
        out.indices.insert(out.indices.end(),{a,b,c});
    };
    const auto tet=[&](int a,int b,int c,int d) {
        int in[4],ext[4],ni=0,no=0;
        for (int j:{a,b,c,d}) {
            if (voxels[j]) in[ni++]=j;
            else ext[no++]=j;
        }
        if (!ni || !no) return;
        const auto dir=position(ext[0])-position(in[0]);
        if (ni==2) {
            const auto v0=mid(in[0],ext[0]),v1=mid(in[0],ext[1]),v2=mid(in[1],ext[1]),v3=mid(in[1],ext[0]);
            emit(v0,v1,v2,dir);
            emit(v0,v2,v3,dir);
        } else {
            auto* p=ni==1?ext:in;
            const int j=ni==1?in[0]:ext[0];
            const I v0=mid(j,p[0]),v1=mid(j,p[1]),v2=mid(j,p[2]);
            emit(v0,v1,v2,dir);
        }
    };
    for (int z=0;z<nz-1;++z) {
        cancellation.check();
        if (!fits_generation(out.vertices.size(),out.indices.size()))
            throw Error("Volume","Reduce resolution to fit the procedural memory budget");
        for (int y=0;y<ny-1;++y) for (int x=0;x<nx-1;++x) {
            const int i=x+y*nx+z*plane, j=i+1+nx+plane;
            if (voxels[i]==voxels[i+1] && voxels[i]==voxels[i+nx] && voxels[i]==voxels[i+nx+1] &&
                voxels[i]==voxels[i+plane] && voxels[i]==voxels[i+plane+1] &&
                voxels[i]==voxels[i+plane+nx] && voxels[i]==voxels[j]) continue;
            for (int s:{1,nx,plane}) for (int t:{1,nx,plane}) if (s!=t) tet(i,i+s,i+s+t,j);
        }
    }
    if (out.vertices.empty()) throw Error("Volume","Smoothing erased the surface. Increase resolution or reduce smoothing");
    crossing.clear();
    std::vector<V> sums(out.vertices.size());
    std::vector<I> weights(out.vertices.size());
    for (int step=0;step<smooth;++step) {
        cancellation.check();
        std::fill(sums.begin(),sums.end(),V(0));
        std::fill(weights.begin(),weights.end(),0);
        for (std::size_t i=0;i<out.indices.size();i+=3) for (int k=0;k<3;++k) {
            const auto a=out.indices[i+k],b=out.indices[i+(k+1)%3];
            sums[a]+=out.vertices[b].position;
            ++weights[a];
        }
        for (std::size_t i=0;i<sums.size();++i)
            if (weights[i]) out.vertices[i].position=glm::mix(out.vertices[i].position,sums[i]/float(weights[i]),.45f);
    }
    V lower=out.vertices.front().position,upper=lower;
    for (const auto& v:out.vertices) {lower=glm::min(lower,v.position); upper=glm::max(upper,v.position);}
    const auto origin=lo+(extent-size)*D(.5,.5,0);
    if (operand) {
        // Keep the output in the shared grid rather than stretching an intersection to the union bounds.
        report["dimensions"]={size.x*(upper.x-lower.x)/shape.x,size.y*(upper.y-lower.y)/shape.y,size.z*(upper.z-lower.z)/shape.z};
        for (auto& vertex:out.vertices)
            vertex.position=V(lo+extent*(D(vertex.position)-D(.5))/D(shape));
    } else for (auto& vertex:out.vertices)
        vertex.position=V(origin+size*D((vertex.position-lower)/(upper-lower)));
    calculate_normals(out);
    return out;
}
} // namespace meshshade
