// SPDX-License-Identifier: GPL-3.0-or-later
#include "meshshade/geometry.hpp"
#include <glm/geometric.hpp>
#include <glm/common.hpp>
#include <glm/trigonometric.hpp>
#include <algorithm>
#include <cmath>
#include <numeric>
#include <stdexcept>

namespace meshshade {
namespace {
using glm::vec2;
using glm::vec3;
using Ring = std::vector<vec2>;
float turn(vec2 a, vec2 b, vec2 c) {
    return (b.x-a.x)*(c.y-a.y) - (b.y-a.y)*(c.x-a.x);
}
vec3 unit(vec3 d) {
    float n = glm::length(d);
    if (n < 1e-6f) throw std::invalid_argument("Separate path points and avoid reversing direction");
    return d/n;
}
// A single convex loop cannot cross itself. This spares the pairwise test on tubes and round lofts.
bool convex(const Ring& p) {
    const auto n=p.size();
    unsigned reversals=0;
    for (std::size_t i=0;i<n;++i) {
        const auto a=p[i],b=p[(i+1)%n],c=p[(i+2)%n];
        if (!(turn(a,b,c)*turn(p[0],p[1],p[2])>0)) return false;
        // Every turn has one sign, so a second lap would reverse along x again.
        const auto forward=[](vec2 u,vec2 v){return u.x<v.x || (u.x==v.x && u.y<v.y);};
        reversals+=forward(a,b)!=forward(b,c);
    }
    return reversals==2;
}
void validate_ring(const Ring& p, bool& clockwise, bool first) {
    float area = 0;
    const bool simple = convex(p);
    for (std::size_t i=0; i<p.size(); ++i) {
        auto a=p[i], b=p[(i+1)%p.size()];
        if (glm::length(a-b)<1.e-6f) throw std::invalid_argument("Remove repeated profile corners");
        area += turn(p[0],a,b);
        for (auto j=i+2; !simple && j<p.size(); ++j) {
            if (!i && j+1==p.size()) continue;
            auto c=p[j], d=p[(j+1)%p.size()];
            if (glm::any(glm::greaterThan(glm::min(a,b),glm::max(c,d))) ||
                glm::any(glm::greaterThan(glm::min(c,d),glm::max(a,b)))) continue;
            if (turn(a,b,c)*turn(a,b,d)<=0 && turn(c,d,a)*turn(c,d,b)<=0)
                throw std::invalid_argument("Profile edges intersect");
        }
    }
    if (std::abs(area)<1.e-12f || (!first && (area<0)!=clockwise))
        throw std::invalid_argument("Use nonempty profiles with consistent winding");
    clockwise = area<0;
}

// Triangulate simple concave outlines, keeping a UV island and sharp rim per cap.
void cap(Mesh& mesh, const Ring& p, std::uint32_t start, bool bottom) {
    const auto n=static_cast<std::uint32_t>(p.size());
    const auto base=static_cast<std::uint32_t>(mesh.vertices.size());
    vec2 lo=p[0],hi=p[0];
    for (auto v:p) { lo=glm::min(lo,v); hi=glm::max(hi,v); }
    std::vector<std::uint32_t> corners(n);
    std::iota(corners.begin(), corners.end(), 0u);
    for (unsigned i=0; i<n; ++i) {
        auto v=mesh.vertices[start+2*i];
        v.uv=(p[i]-lo)/(hi-lo);
        mesh.vertices.push_back(v);
    }
    while (corners.size()>2) {
        const auto m=corners.size();
        bool found=false;
        for (std::size_t i=0;i<m;++i) {
            auto a=corners[(i+m-1)%m], b=corners[i], c=corners[(i+1)%m];
            if (turn(p[a],p[b],p[c])<=0) continue;
            if (std::ranges::any_of(corners,[&](auto k) {
                return k!=a && k!=b && k!=c && turn(p[a],p[b],p[k])>=0 &&
                    turn(p[b],p[c],p[k])>=0 && turn(p[c],p[a],p[k])>=0;
            })) continue;
            if (bottom) std::swap(a,c);
            append_face(mesh,{{base+a,base+b,base+c,0},3});
            corners.erase(corners.begin()+i);
            found=true;
            break;
        }
        if (!found) throw std::invalid_argument("Cannot triangulate this profile");
    }
}
} // namespace

Mesh make_sweep(std::span<const vec3> path, std::vector<Ring> sections, vec3 up, bool caps,
                bool smooth, float twist, float smooth_angle) {
    if (path.size()<2 || (sections.size()!=1 && sections.size()!=path.size()))
        throw std::invalid_argument("Supply a single profile or one per path point");
    const auto n=static_cast<std::uint32_t>(sections[0].size());
    if (n<3 || n>1024 || !fits_generation(2ull*n*(path.size()+1), 6ull*n*path.size()))
        throw std::invalid_argument("Reduce the number of path points or profile corners");
    bool clockwise=false;
    for (auto& ring:sections) {
        if (ring.size()!=n) throw std::invalid_argument("Match corner counts across sections");
        validate_ring(ring,clockwise,&ring==&sections[0]);
        if (clockwise) std::reverse(ring.begin(),ring.end());
    }
    std::vector<float> runs(path.size());
    for (std::size_t i=1;i<path.size();++i)
        runs[i]=runs[i-1]+glm::distance(path[i],path[i-1]);
    vec3 last=unit(path[1]-path[0]);
    if (glm::length(glm::cross(up,last))<1.e-5f)
        up=std::abs(last.y)<.9f?vec3(0,1,0):vec3(1,0,0);
    vec3 right=unit(glm::cross(up,last));
    Mesh mesh;
    mesh.vertices.reserve(2*n*(path.size()+1));
    std::vector<float> lengths(n+1);
    for (std::size_t i=0; i<path.size(); ++i) {
        vec3 axis=i?unit(path[i]-path[i-1]):last;
        vec3 bend(0);
        float half_cosine=1;
        if (i && i+1<path.size()) {
            const auto before=axis, after=unit(path[i+1]-path[i]);
            axis=unit(before+after);
            half_cosine=glm::dot(axis,before);
            if (half_cosine<.99999f) bend=unit(after-before);
        }
        // Parallel transport by the shortest rotation between successive tangents.
        const auto spin=glm::cross(last,axis);
        const float den=1.f+glm::dot(last,axis);
        if (den<1.e-5f) throw std::invalid_argument("Round sharp path reversals");
        right=unit(right+glm::cross(spin,right)+glm::cross(spin,glm::cross(spin,right))/den);
        last=axis;
        const float t=runs[i]/runs.back(), angle=glm::radians(twist)*t;
        const vec3 x=right*std::cos(angle)+glm::cross(axis,right)*std::sin(angle), y=glm::cross(axis,x);
        const auto& p=sections[sections.size()==1?0:i];
        // The ring lies on the bisecting plane, where a section keeps its width only if stretched towards the bend.
        // Sharp turns are capped, and the inner corners never meet along a short segment.
        float widen=0;
        if (bend!=vec3(0)) {
            float reach=0;
            for (auto v:p) reach=std::max(reach,glm::dot(x*v.x+y*v.y,bend));
            const float room=.5f*std::min(glm::distance(path[i],path[i-1]),glm::distance(path[i+1],path[i]));
            const float sine=std::sqrt(std::max(1e-12f,1-half_cosine*half_cosine));
            widen=std::clamp(room/std::max(1e-12f,reach*sine),1.f,std::min(2.f,1/half_cosine))-1;
        }
        for (unsigned j=0;j<n;++j) lengths[j+1]=lengths[j]+glm::distance(p[j],p[(j+1)%n]);
        const auto base=static_cast<std::uint32_t>(mesh.vertices.size());
        for (unsigned j=0;j<n;++j) {
            for (auto k:{j,j+1}) {
                const auto v=p[k%n];
                const auto offset=x*v.x+y*v.y;
                mesh.vertices.push_back({path[i]+offset+bend*(glm::dot(offset,bend)*widen),{}, {lengths[k]/lengths.back(),t}});
            }
            if (i) {
                const auto a=base+2*j, b=a-2*n;
                append_face(mesh,{{b,b+1,a+1,a},4});
            }
        }
    }
    if (caps) {
        cap(mesh,sections.front(),0,true);
        cap(mesh,sections.back(),static_cast<std::uint32_t>(path.size()-1)*2*n,false);
    }
    for (std::size_t i=0;i<mesh.indices.size();i+=3) {
        auto a=mesh.vertices[mesh.indices[i]].position, b=mesh.vertices[mesh.indices[i+1]].position,
             c=mesh.vertices[mesh.indices[i+2]].position;
        if (glm::length(glm::cross(b-a,c-a))<1.e-13f)
            throw std::invalid_argument("Degenerate sweep. Reduce the radius or refine the path");
    }
    calculate_normals(mesh);
    mesh.custom_normals=smooth;
    const float threshold=std::cos(glm::radians(smooth_angle));
    if (smooth) for (std::size_t i=0;i<path.size();++i) for (unsigned j=0;j<n;++j) {
        auto& a=mesh.vertices[i*2*n+2*j].normal;
        auto& b=mesh.vertices[i*2*n+(2*j+2*n-1)%(2*n)].normal;
        if (glm::dot(a,b)>=threshold-1.e-6f && glm::dot(a+b,a+b)>1.e-12f) a=b=unit(a+b);
    }
    return mesh;
}
} // namespace meshshade
