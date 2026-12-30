// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <cymcp/core.hpp>
#include <glm/glm.hpp>
#include <algorithm>
#include <cmath>
#include <vector>

namespace meshshade {
// Even-odd contours in project metres. Islands and voids do not depend on winding.
struct FloorOutline {
    using Json=cymcp::Json;
    using P=glm::dvec2;
    using Ring=std::vector<P>;
    std::vector<Ring> rings;
    struct Edge { P a,b; };
    static double cross(P a,P b) { return a.x*b.y-a.y*b.x; }
    static bool intersects(Edge u,Edge v) {
        if (glm::any(glm::greaterThan(glm::min(u.a,u.b),glm::max(v.a,v.b))) ||
            glm::any(glm::greaterThan(glm::min(v.a,v.b),glm::max(u.a,u.b)))) return false;
        return cross(u.b-u.a,v.a-u.a)*cross(u.b-u.a,v.b-u.a)<=0 &&
               cross(v.b-v.a,u.a-v.a)*cross(v.b-v.a,u.b-v.a)<=0;
    }
    static double area(const Ring& r) {
        double a=0;
        for (std::size_t i=0;i<r.size();++i) a+=cross(r[i],r[(i+1)%r.size()]);
        return a*.5;
    }
    static bool inside(const Ring& r,P p) {
        bool hit=false;
        auto a=r.back();
        for (auto b:r) {
            if ((a.y>p.y)!=(b.y>p.y) && p.x<a.x+(b.x-a.x)*(p.y-a.y)/(b.y-a.y)) hit=!hit;
            a=b;
        }
        return hit;
    }
    bool contains(P p) const {
        bool hit=false;
        for (auto& ring:rings) hit^=inside(ring,p);
        return hit;
    }
    static void need(bool ok,const char* why) {
        if (!ok) throw cymcp::Error("InvalidStructure",why);
    }
    explicit FloorOutline(const Json& values) {
        need(values.is_array() && !values.empty() && values.size()<=192,"Choisir de 1 à 192 contours.");
        std::size_t total=0;
        for (auto& row:values) {
            need(row.is_array() && row.size()>=3 && row.size()<=512 && (total+=row.size())<=2048,
                 "Un contour exige 3 à 512 sommets, au maximum 2 048 par niveau.");
            auto& out=rings.emplace_back();
            for (auto& p:row) {
                need(p.is_array() && p.size()==2 && p[0].is_number() && p[1].is_number(),"Coordonnées X et Y attendues.");
                out.emplace_back(p[0].get<double>(),p[1].get<double>());
            }
        }
    }
    Json json() const {
        Json all=Json::array();
        for (auto& r:rings) {
            Json row=Json::array();
            for (auto p:r) row.push_back({p.x,p.y});
            all.push_back(std::move(row));
        }
        return all;
    }
    void validate(const Json& bounds) const {
        std::vector<Edge> segments;
        for (auto& r:rings) {
            const auto start=segments.size();
            for (std::size_t j=0;j<r.size();++j) {
                P a=r[j],b=r[(j+1)%r.size()],c=r[(j+2)%r.size()];
                need(std::isfinite(a.x+a.y) && a.x>=bounds[0] && a.y>=bounds[1] && a.x<bounds[2] && a.y<bounds[3],
                     "Sommet hors du domaine de circulation.");
                need(glm::distance(a,b)>=.05 && (std::abs(cross(b-a,c-b))>1.e-10 || glm::dot(b-a,c-b)>0),
                     "Arête trop courte ou repliée.");
                for (std::size_t k=0;k<segments.size();++k) {
                    if (k>=start && (k+1==segments.size() || (k==start && j+1==r.size()))) continue;
                    need(!intersects({a,b},segments[k]),"Les contours se croisent ou se touchent.");
                }
                segments.push_back({a,b});
            }
            need(std::abs(area(r))>=.25,"Contour trop petit.");
        }
    }
};
} // namespace meshshade
