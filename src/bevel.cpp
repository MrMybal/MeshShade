// SPDX-License-Identifier: GPL-3.0-or-later
#include "meshshade/geometry.hpp"
#include <glm/geometric.hpp>
#include <glm/matrix.hpp>
#include <glm/common.hpp>
#include <glm/trigonometric.hpp>
#include <algorithm>
#include <array>
#include <cmath>
#include <map>
#include <set>
#include <stdexcept>
#include <string>

namespace meshshade {
namespace {
using Point = glm::dvec3;
using Index = std::uint32_t;
using Edge = std::pair<Index, Index>;
using Key = std::array<float,3>;
Edge edge(Index a, Index b) { return {std::min(a,b),std::max(a,b)}; }
Key key(glm::vec3 p) { return {p.x,p.y,p.z}; }

struct Corner {
    Point p;
    Vertex attr;
};
struct Polygon {
    std::vector<Corner> loop;
    Point n{};
    Index slot{};
    bool cut{};
    Index source{};
    std::array<Index,4> ids{};
};
struct Round {
    Point origin, axis, n, tangent;
    double angle;
    Index slot;
    Edge ends;
    Index first, second;
};
struct Component {
    std::vector<Polygon> faces;
    std::vector<Round> rounds;
    bool closed = true;
};

// A rolling ball at a three-way junction trims all three planes by the
// same distance. At a two-way junction the two strips share a mitre. These
// are local constructions, so a rim can run around an opening in a frame.
struct Junction {
    Point origin{}, center{};
    std::vector<Index> planes;
    std::vector<const Round*> arcs;
    Index common{};
    glm::dmat3 inverse{};
    double theta{};
    bool sphere() const { return arcs.size()==3; }
};

Point arc_normal(Point a,Point b,double t) {
    if (t==0.) return a;
    if (t==1.) return b;
    const auto angle=std::acos(std::clamp(glm::dot(a,b),-1.,1.));
    if (angle<1e-8) return a;
    return glm::normalize(a*std::sin((1.-t)*angle)+b*std::sin(t*angle));
}

bool rounded_junctions(Component& part,const std::vector<Point>& normals,double radius,
                       unsigned segments,bool smooth) {
    if (part.rounds.empty()) return false;
    std::map<Index,Junction> joints;
    for (const auto& r:part.rounds) {
        joints[r.ends.first].arcs.push_back(&r);
        joints[r.ends.second].arcs.push_back(&r);
    }
    for (const auto& f:part.faces) for (std::size_t k=0;k<f.loop.size();++k) {
        if (auto i=joints.find(f.ids[k]);i!=joints.end()) {
            i->second.origin=f.loop[k].p;
            // Several UV islands or triangulated faces may share one plane.
            auto& planes=i->second.planes;
            if (std::ranges::none_of(planes,[&](Index p){return glm::dot(normals[p],f.n)>1.-1.e-10;}))
                planes.push_back(f.source);
        }
    }
    const auto same=[&](Index a,Index b){return glm::dot(normals[a],normals[b])>1.-1.e-10;};
    for (auto& [id,j]:joints) {
        if (j.planes.size()!=3 || (j.arcs.size()!=2 && !j.sphere())) return false;
        auto& p=j.planes;
        if (!j.sphere()) {
            const auto& a=*j.arcs[0];
            const auto& b=*j.arcs[1];
            if (std::abs(a.angle-b.angle)>1e-6) return false;
            j.theta=a.angle;
            j.common=same(a.first,b.first) || same(a.first,b.second)?a.first:a.second;
            if (!same(j.common,b.first) && !same(j.common,b.second)) return false;
            auto common=std::ranges::find_if(p,[&](Index n){return same(n,j.common);});
            if (common==p.end()) return false;
            std::iter_swap(p.begin(),common);
        }
        const auto matrix=glm::transpose(glm::dmat3(normals[p[0]],normals[p[1]],normals[p[2]]));
        if (std::abs(glm::determinant(matrix))<1e-6) return false;
        j.inverse=glm::inverse(matrix);
        j.center=j.origin-j.inverse*Point(radius);
    }
    const auto spheres=std::ranges::count_if(joints,[](const auto& pair){return pair.second.sphere();});
    const auto patches=part.rounds.size()*segments+std::size_t(spheres)*segments*segments;
    if (patches > generation_bytes/(sizeof(Polygon)+4*sizeof(Corner)+4*sizeof(Vertex)+6*sizeof(Index)))
        throw std::length_error("Bevel exceeds the procedural memory budget");
    auto mitre=[&](const Junction& j,double fraction) {
        double a=std::cos(j.theta*fraction)-1., b=std::cos(j.theta*(1.-fraction))-1.;
        return j.origin+j.inverse*(Point(a,b,b)*radius);
    };
    auto flat=[&](const Junction& j,Index face) {
        if (j.sphere()) return j.center+normals[face]*radius;
        return mitre(j,same(face,j.common)?0.:1.);
    };
    // Keep the original planar UV gradients and hard-face normals. Refuse
    // inverted corners even when an unusual skew defeats a width estimate.
    for (auto& f:part.faces) {
        const auto old=f.loop;
        const auto count=old.size();
        for (std::size_t k=0;k<count;++k) {
            auto it=joints.find(f.ids[k]);
            if (it==joints.end()) continue;
            const auto& a=old[k];
            const auto& b=old[(k+1)%count];
            const auto& c=old[(k+count-1)%count];
            const auto u=b.p-a.p,v=c.p-a.p;
            const auto p=flat(it->second,f.source);
            const auto area=glm::dot(glm::cross(u,v),f.n);
            if (area<1e-16) throw std::invalid_argument("Bevel needs convex planar faces");
            const auto s=glm::dot(glm::cross(p-a.p,v),f.n)/area;
            const auto t=glm::dot(glm::cross(u,p-a.p),f.n)/area;
            auto& out=f.loop[k];
            out.p=p;
            out.attr.uv+=float(s)*(b.attr.uv-a.attr.uv)+float(t)*(c.attr.uv-a.attr.uv);
            out.attr.mask+=float(s)*(b.attr.mask-a.attr.mask)+float(t)*(c.attr.mask-a.attr.mask);
        }
        for (std::size_t k=0;k<count;++k) {
            const auto i=(k+1)%count;
            const auto d=f.loop[i].p-f.loop[k].p;
            if (glm::dot(d,old[i].p-old[k].p)<=0 ||
                glm::dot(glm::cross(d,f.loop[(i+1)%count].p-f.loop[i].p),f.n)<=0)
                throw std::invalid_argument("Bevel would fold a face. Reduce the radius");
        }
    }
    auto patch=[&](std::initializer_list<Corner> loop,Index material) {
        Polygon f{loop,{},material};
        const auto u=f.loop[1].p-f.loop[0].p, v=f.loop[2].p-f.loop[0].p;
        f.n=glm::normalize(glm::cross(u,v));
        if (glm::dot(f.n,Point(f.loop[0].attr.normal))<0) {
            std::ranges::reverse(f.loop);
            f.n=-f.n;
        }
        if (!smooth) for (auto& c:f.loop) c.attr.normal=f.n;
        part.faces.push_back(std::move(f));
    };
    for (const auto& r:part.rounds) {
        auto sample=[&](Index id,unsigned k) {
            const auto& j=joints.at(id);
            const double t=double(k)/segments;
            const auto n=arc_normal(normals[r.first],normals[r.second],t);
            const auto p=j.sphere()?j.center+n*radius:
                mitre(j,double(same(j.common,r.first)?k:segments-k)/segments);
            Vertex a{};
            a.normal=n;
            a.uv={glm::dot(p-r.origin,r.axis),radius*t*r.angle};
            return Corner{p,a};
        };
        for (unsigned k=0;k<segments;++k)
            patch({sample(r.ends.first,k),sample(r.ends.second,k),
                   sample(r.ends.second,k+1),sample(r.ends.first,k+1)},r.slot);
    }
    for (const auto& [id,j]:joints) if (j.sphere()) {
        const auto a=normals[j.planes[0]],b=normals[j.planes[1]],c=normals[j.planes[2]];
        const auto slot=j.arcs.front()->slot;
        auto sample=[&](unsigned row,unsigned k) {
            double t=double(row)/segments;
            auto n=row?arc_normal(arc_normal(a,b,t),arc_normal(a,c,t),double(k)/row):a;
            Vertex v{};
            v.normal=n;
            v.uv={radius*double(k)/segments,radius*t};
            return Corner{j.center+n*radius,v};
        };
        for (unsigned row=0;row<segments;++row) for (unsigned k=0;k<=row;++k) {
            patch({sample(row,k),sample(row+1,k),sample(row+1,k+1)},slot);
            if (k<row) patch({sample(row,k),sample(row+1,k+1),sample(row,k+1)},slot);
        }
    }
    return true;
}

Corner interpolate(const Corner& a, const Corner& b, double t) {
    auto attr=a.attr;
    const auto f=float(t);
    attr.uv=glm::mix(a.attr.uv,b.attr.uv,f);
    attr.mask=glm::mix(a.attr.mask,b.attr.mask,f);
    attr.normal=glm::mix(a.attr.normal,b.attr.normal,f);
    return {a.p+(b.p-a.p)*t,attr};
}

// Clip each planar face by a chord of the circular section. Opposite
// half-edges use the same intersection, including across split UVs.
void clip(Component& part, const Round& r, Point normal, double distance, double eps) {
    const auto depth=[&](Point p){return glm::dot(p-r.origin,normal)+distance;};
    std::map<Key,Corner> border;
    for (auto& f:part.faces) {
        if (std::ranges::none_of(f.loop,[&](const auto& a){return depth(a.p)>eps;})) continue;
        std::vector<Corner> kept;
        auto a=f.loop.back();
        double da=depth(a.p);
        for (const auto& b:f.loop) {
            double db=depth(b.p);
            if ((da>eps && db < -eps) || (db>eps && da < -eps)) {
                auto q=interpolate(a,b,da/(da-db));
                auto [it,inserted]=border.try_emplace(key(q.p),q);
                if (!inserted) q.p=it->second.p;
                kept.push_back(q);
            }
            if (db<=eps) kept.push_back(b);
            if (std::abs(db)<=eps) border.try_emplace(key(b.p),b);
            a=b;
            da=db;
        }
        f.loop=std::move(kept);
    }
    std::erase_if(part.faces,[](const Polygon& f){return f.loop.size()<3;});
    if (border.size()<3) throw std::invalid_argument("Bevel is below mesh precision or intersects a previous cut");
    Polygon cap{{},normal,r.slot,true};
    Point center{};
    for (const auto& [id,v]:border) center+=v.p;
    center/=double(border.size());
    const auto across=glm::normalize(glm::cross(normal,r.axis));
    for (auto& [id,v]:border) {
        const auto d=v.p-r.origin;
        v.attr.uv={glm::dot(d,r.axis),glm::dot(d,r.tangent)};
        v.attr.normal=normal;
        cap.loop.push_back(v);
    }
    const auto phase=[&](const Corner& v) {
        const auto p=v.p-center;
        return std::atan2(glm::dot(p,across),glm::dot(p,r.axis));
    };
    std::ranges::sort(cap.loop,{},phase);
    part.faces.push_back(std::move(cap));
}

void emit(Mesh& out, const Component& part, bool smooth) {
    struct Blend { Point flat{}, round{}; };
    std::map<Key,Blend> normals;
    if (smooth) for (const auto& f:part.faces) for (const auto& v:f.loop) {
        auto& b=normals[key(v.p)];
        if (f.cut) b.round+=f.n;
        else b.flat+=f.n;
    }
    for (const auto& f:part.faces) {
        const auto count=static_cast<Index>(f.loop.size());
        if (!fits_generation(out.vertices.size()+count+1,out.indices.size()+3ull*count))
            throw std::length_error("Bevel exceeds the procedural memory budget");
        const auto first=static_cast<Index>(out.vertices.size());
        Vertex center{};
        for (auto v:f.loop) {
            auto& a=v.attr;
            a.position=v.p;
            if (f.cut && smooth) {
                const auto& b=normals.at(key(v.p));
                // Stop smoothing at planar end caps. Tangent boundaries align with the flat face.
                auto n=b.round;
                if (glm::length(b.flat)>1e-8 && glm::dot(glm::normalize(b.flat),f.n)>.65) n=b.flat;
                if (glm::length(n)>1e-8) a.normal=glm::normalize(n);
            }
            a.normal=glm::length(a.normal)>1e-7f ? glm::normalize(a.normal) : glm::vec3(f.n);
            center.position+=a.position/float(count);
            center.normal+=a.normal;
            center.uv+=a.uv/float(count);
            center.mask+=a.mask/float(count);
            out.vertices.push_back(a);
        }
        if (count<=4) append_face(out,{{first,first+1,first+2,count==4?first+3:0},std::uint8_t(count),f.slot});
        else {
            center.normal=glm::length(center.normal)>1e-7f?glm::normalize(center.normal):glm::vec3(f.n);
            out.vertices.push_back(center);
            for (Index j=0;j<count;++j) append_face(out,{{first+count,first+j,first+(j+1)%count,0},3,f.slot});
        }
    }
}
} // namespace

BevelResult bevel_mesh(const Mesh& mesh, glm::vec3 scale, double radius, unsigned segments, double angle,
                        std::span<const std::array<Index,2>> selection, bool clamp, bool smooth,
                        std::optional<Index> slot, const BevelProtection& protection) {
    std::map<Key,Index> weld;
    std::vector<Index> ids, parent;
    std::vector<Point> points;
    for (const auto& v:mesh.vertices) {
        auto [it,added]=weld.try_emplace(key(v.position),static_cast<Index>(points.size()));
        ids.push_back(it->second);
        if (added) {
            parent.push_back(it->second);
            points.push_back(Point(v.position)*Point(scale));
        }
    }
    auto root=[&](Index v) {
        while (parent[v]!=v) {parent[v]=parent[parent[v]];v=parent[v];}
        return v;
    };
    std::set<Edge> selected;
    for (auto [a,b]:selection) {
        if (a>=ids.size() || b>=ids.size() || ids[a]==ids[b]) throw std::invalid_argument("Invalid bevel edge indices");
        selected.insert(edge(ids[a],ids[b]));
    }
    std::set<Edge> sharp;
    for (auto [a,b]:protection.edges) {
        if (a>=ids.size() || b>=ids.size() || ids[a]==ids[b]) throw std::invalid_argument("Invalid protected edge indices");
        sharp.insert(edge(ids[a],ids[b]));
    }
    std::vector<bool> held(points.size());
    for (std::size_t i=0;i<std::min(protection.vertices.size(),ids.size());++i)
        if (protection.vertices[i]) held[ids[i]]=true;
    const auto faces=mesh_faces(mesh);
    std::map<Edge,std::vector<Index>> adjacency;
    std::vector<Point> normals;
    for (Index i=0;i<faces.size();++i) {
        const auto& face=faces[i];
        Point n{};
        const auto origin=points[ids[face.vertices[0]]];
        for (unsigned j=0;j<face.size;++j) {
            const auto a=ids[face.vertices[j]],b=ids[face.vertices[(j+1)%face.size]];
            parent[root(b)]=root(a);
            adjacency[edge(a,b)].push_back(i);
            n+=glm::cross(points[a]-origin,points[b]-origin);
        }
        if (glm::length(n)<1e-16) throw std::invalid_argument("Remove degenerate faces before beveling");
        normals.push_back(glm::normalize(n));
    }
    std::map<Index,Component> parts;
    for (Index i=0;i<faces.size();++i) {
        auto& face=faces[i];
        Polygon poly{{},normals[i],face.material};
        poly.source=i;
        for (unsigned j=0;j<face.size;++j) {
            auto v=face.vertices[j];
            poly.ids[j]=ids[v];
            auto attr=mesh.vertices[v];
            attr.normal/=scale;
            poly.loop.push_back({points[ids[v]],attr});
        }
        parts[root(ids[face.vertices[0]])].faces.push_back(std::move(poly));
    }
    // Separate pieces do not limit each other, so a thin part keeps its own smaller radius.
    std::map<Index,double> room;
    BevelResult result{};
    for (auto& [e,uses]:adjacency) {
        auto& part=parts.at(root(e.first));
        if (uses.size()!=2) {part.closed=false;continue;}
        if (!selection.empty() && !selected.erase(e)) continue;
        const bool kept=sharp.contains(e) || (held[e.first] && held[e.second]);
        auto n=normals[uses[0]],other=normals[uses[1]];
        const double theta=std::acos(std::clamp(glm::dot(n,other),-1.,1.));
        if (theta<1e-5 || (selection.empty() && glm::degrees(theta)+1e-5<angle)) continue;
        if (theta>3.14158) throw std::invalid_argument("Inconsistent face winding");
        const auto a=points[e.first], b=points[e.second];
        const auto axis=glm::normalize(b-a);
        if (std::abs(glm::dot(axis,n))>1e-4 || std::abs(glm::dot(axis,other))>1e-4)
            throw std::invalid_argument("Triangulate non-planar quads before beveling");
        // Viewed from either incident face a re-entrant edge turns outwards.
        const auto& adjacent=faces[uses[1]];
        double turn=0.;
        for (unsigned j=0;j<adjacent.size;++j)
            turn+=glm::dot(points[ids[adjacent.vertices[j]]]-a,n);
        if (turn>0.) {
            if (!selection.empty()) throw std::invalid_argument("Select convex edges, not re-entrant corners");
            continue;
        }
        if (kept) {++result.kept;continue;}
        double allowed=radius;
        const auto tangent=glm::normalize(other-n*glm::dot(n,other));
        for (auto fi:uses) {
            const auto& face=faces[fi];
            double width=0;
            for (unsigned j=0;j<face.size;++j)
                width=std::max(width,glm::length(glm::cross(points[ids[face.vertices[j]]]-a,axis)));
            allowed=std::min(allowed,.49*width/std::tan(.5*theta));
        }
        auto& safe=room.try_emplace(root(e.first),radius).first->second;
        safe=std::min(safe,allowed);
        if (allowed<radius) result.limits.push_back({{e.first,e.second},glm::vec3((a+b)*.5/Point(scale)),allowed,0});
        part.rounds.push_back({a,axis,n,tangent,theta,slot.value_or(faces[uses[0]].material),e,uses[0],uses[1]});
        ++result.edges;
    }
    if (!result.edges && result.kept) throw std::invalid_argument("Every selected edge is protected");
    if (!selected.empty() || !result.edges) throw std::invalid_argument("Choose manifold edges between distinct face planes");
    std::ranges::sort(result.limits,{},&BevelLimit::allowed);
    if (!clamp && !result.limits.empty()) {
        const auto& tight=result.limits.front();
        throw std::invalid_argument("The radius does not fit " + std::to_string(result.limits.size()) + " edges. The tightest accepts " +
            std::to_string(tight.allowed) + " m near local (" + std::to_string(tight.position.x) + ", " + std::to_string(tight.position.y) +
            ", " + std::to_string(tight.position.z) + "). Reduce the radius or enable clamp");
    }
    std::vector<Index> original(points.size());
    for (Index i=Index(ids.size());i--;) original[ids[i]]=i;
    result.radius=radius;
    for (const auto& [id,value]:room) {
        result.radius=std::min(result.radius,value);
        result.largest=std::max(result.largest,value);
    }
    for (auto& limit:result.limits) {
        limit.radius=room.at(root(limit.edge[0]));
        for (auto& v:limit.edge) v=original[v];
    }
    for (auto& [id,part]:parts) {
        const auto found=room.find(id);
        const double safe=found==room.end()?radius:found->second;
        if (!part.rounds.empty() && !part.closed) throw std::invalid_argument("Bevel needs a closed manifold component");
        if (rounded_junctions(part,normals,safe,segments,smooth)) {
            emit(result.mesh,part,false);
            continue;
        }
        if (double(part.rounds.size())*segments*(part.faces.size()+part.rounds.size()*segments)>5.e7)
            throw std::length_error("Choose fewer edges per bevel or use fewer segments");
        for (const auto& r:part.rounds) {
            const double half=r.angle*.5, step=r.angle/segments;
            auto at=[&](double t){return r.n*std::cos(t)+r.tangent*std::sin(t);};
            // Each selected edge must be a supporting ridge of its component.
            const auto bisector=at(half);
            const double eps=std::max(1e-10,safe*1e-6);
            for (const auto& f:part.faces) for (const auto& p:f.loop)
                if (glm::dot(p.p-r.origin,bisector)>eps)
                    throw std::invalid_argument("Re-entrant bevel would cut another surface. Select convex outer edges");
            for (unsigned k=0;k<segments;++k) {
                const double t=step*(k+.5);
                const double cut=safe*(std::cos(t-half)/std::cos(half)-std::cos(.5*step));
                clip(part,r,at(t),cut,eps);
            }
        }
        emit(result.mesh,part,smooth);
    }
    for (auto& v:result.mesh.vertices) {
        v.position/=scale;
        v.normal=glm::normalize(v.normal*scale);
    }
    result.mesh.custom_normals=true;
    return result;
}
} // namespace meshshade
