// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "walk_lining_math.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <map>
#include <set>
#include <vector>

namespace meshshade {
// Compare directed perimeters of the expected and emitted triangles.
// A gap is inferred without knowing the cuts that produced the geometry.
struct FineBoundary {
    using Point=glm::dvec3;
    using XY=glm::dvec2;
    using Tri=std::array<Point,3>;
    using Edge=std::pair<unsigned,unsigned>;
    using Bucket=std::array<long long,3>;
    static constexpr double legacyTolerance=.00015;
    static constexpr double preciseTolerance=1.e-8; // metres, 1/100 of a micrometre
    static constexpr double nanoTolerance=1.e-11; // metres, 1/100 of a nanometre
    static constexpr double picoTolerance=5.e-14; // 0.05 pm in panel coordinates
    double epsilon;
    explicit FineBoundary(double tolerance=legacyTolerance):epsilon(tolerance) {}
    using Real=lining::Real;
    using Vertex=lining::Vec;
    using Face=std::array<Vertex,3>;
    static constexpr double femtoTolerance=1.e-17; // 0.01 fm
    static constexpr double attoTolerance=1.e-20; // 0.01 am
    static constexpr double zeptoTolerance=1.e-23; // 0.01 zm
    static constexpr double yoctoTolerance=1.e-26; // 0.01 ym
    static constexpr double rontoTolerance=1.e-29; // 0.01 rm
    static constexpr double quectoTolerance=1.e-32; // 0.01 qm
    static constexpr double subquectoTolerance=1.e-35; // 0.00001 qm
    static constexpr double stepTolerance=1.e-38; // 1/100 of a 1e-36 m step
    static constexpr double fineStepTolerance=1.e-41; // 1/100 of a 1e-39 m step
    static constexpr double e42Tolerance=1.e-44; // 1/100 of a 1e-42 m step
    static constexpr double e45Tolerance=1.e-47; // 1/100 of a 1e-45 m step
    static constexpr double e48Tolerance=1.e-50; // 1/100 of a 1e-48 m step
    static constexpr double e51Tolerance=1.e-53; // 1/100 of a 1e-51 m step
    static constexpr double e54Tolerance=1.e-56; // 1/100 of a 1e-54 m step
    static constexpr double e57Tolerance=1.e-59; // 1/100 of a 1e-57 m step
    static constexpr double e60Tolerance=1.e-62; // 1/100 of a 1e-60 m step
    static constexpr double e63Tolerance=1.e-65; // 1/100 of a 1e-63 m step
    static constexpr double e66Tolerance=1.e-68; // 1/100 of a 1e-66 m step
    static constexpr double e69Tolerance=1.e-71; // 1/100 of a 1e-69 m step
    static constexpr double e72Tolerance=1.e-74; // 1/100 of a 1e-72 m step
    static constexpr double e75Tolerance=1.e-77; // 1/100 of a 1e-75 m step
    static constexpr double e78Tolerance=1.e-80; // 1/100 of a 1e-78 m step
    // Use the same clearance for joining vertices and testing air rays.
    // Older, coarser projects retain their original probe tolerance.
    static double toleranceFor(const auto& env,bool probe=false) {
        if (env.explicit_step()) return env.step_scale().tolerance;
        if (env.subquectometres()) return subquectoTolerance;
        if (env.quectometres()) return quectoTolerance;
        if (env.rontometres()) return rontoTolerance;
        if (env.yoctometres()) return yoctoTolerance;
        if (env.zeptometres()) return zeptoTolerance;
        if (env.attometres()) return attoTolerance;
        if (env.femtometres()) return femtoTolerance;
        if (env.picometres()) return picoTolerance;
        if (env.nanometres()) return nanoTolerance;
        if (probe) return 1.e-9;
        return env.micrometres()?preciseTolerance:legacyTolerance;
    }
    struct Gap {
        Vertex center{};
        Point normal{};
        double width{},length{},area{},perimeter{};
        bool closed=true;
        std::vector<Vertex> rim;
        std::vector<std::array<XY,2>> projection;
        Point origin{0};
    };
    // Signed edge functions relative to the probe origin. Compute all three
    // independently to retain the clearance to a nearly collinear edge.
    static bool blocks(const Face& t,Point direction,double distance,double tolerance) {
        Real weights[3];
        bool positive=false,negative=false;
        for (int i=0;i<3;++i) {
            auto a=t[(i+1)%3],b=t[(i+2)%3];
            auto side=lining::dot(direction,cross(a,b));
            auto limit=length(lining::cross(direction,b-a))*tolerance;
            positive|=side>limit;
            negative|=side< -limit;
            if (positive && negative) return false;
            weights[i]=side;
        }
        auto total=weights[0]+weights[1]+weights[2];
        if (!total.hi) return false;
        auto hit=lining::dot(direction,t[0]*weights[0]+t[1]*weights[1]+t[2]*weights[2])/total;
        return hit>=-tolerance && hit<=distance+tolerance;
    }
    std::vector<Vertex> pts;
    std::map<Bucket,std::vector<unsigned>> bins;
    std::map<Edge,int> edges;
    unsigned vertex(Vertex p) {
        // Use coarse buckets only to find candidates. Never divide a world
        // coordinate by a femtometre epsilon to construct a 64-bit index.
        auto q=glm::floor(p.rounded()/std::max(epsilon,1.e-9));
        Bucket cell{static_cast<long long>(q.x),static_cast<long long>(q.y),static_cast<long long>(q.z)};
        for (int i=-1;i<=1;++i) for (int j=-1;j<=1;++j) for (int k=-1;k<=1;++k) {
            auto it=bins.find({cell[0]+i,cell[1]+j,cell[2]+k});
            if (it!=bins.end()) for (auto v:it->second) if (length(p-pts[v])<=epsilon) return v;
        }
        bins[cell].push_back(unsigned(pts.size()));
        pts.push_back(p);
        return unsigned(pts.size()-1);
    }
    void add(const Face& t,int sign) {
        auto a=vertex(t[0]),b=vertex(t[1]),c=vertex(t[2]);
        if (a==b || b==c || c==a) return;
        for (auto [x,y]:{Edge{a,b},Edge{b,c},Edge{c,a}})
            edges[std::minmax(x,y)]+=x<y?sign:-sign;
    }
    std::vector<Gap> measure() const {
        // Trim may split just one side of a seam. Cancel opposite directed
        // intervals after subdividing at the vertices of any T-junctions.
        std::set<unsigned> ends;
        for (auto& [e,n]:edges) if (n) {ends.insert(e.first);ends.insert(e.second);}
        std::map<Edge,int> parts;
        for (auto& [e,n]:edges) if (n) {
            auto [a,b]=e;
            auto d=pts[b]-pts[a];
            Real len=length(d);
            d=d/len;
            std::vector<std::pair<Real,unsigned>> stops{{0,a},{len,b}};
            for (auto v:ends) if (v!=a && v!=b) {
                auto p=pts[v]-pts[a];
                Real t=dot(p,d);
                if (t>epsilon && t<len-epsilon && length(p-d*t)<=epsilon)
                    stops.emplace_back(t,v);
            }
            std::ranges::sort(stops);
            for (std::size_t k=1;k<stops.size();++k) {
                auto x=stops[k-1].second,y=stops[k].second;
                parts[std::minmax(x,y)]+=x<y?n:-n;
            }
        }
        std::map<unsigned,std::vector<unsigned>> graph;
        for (auto& [e,n]:parts) if (n) {
            graph[e.first].push_back(e.second);
            graph[e.second].push_back(e.first);
        }
        std::vector<Gap> results;
        while (!graph.empty()) {
            auto root=graph.begin()->first;
            std::vector<unsigned> pending{root};
            Gap g;
            Vertex moment,normal;
            Real perimeter;
            std::vector<std::array<Vertex,2>> lines;
            while (!pending.empty()) {
                auto a=pending.back();pending.pop_back();
                auto it=graph.find(a);
                if (it==graph.end()) continue;
                g.rim.push_back(pts[a]);
                g.closed&=it->second.size()==2;
                int balance=0;
                for (auto b:it->second) {
                    pending.push_back(b);
                    int n=parts.at(std::minmax(a,b));
                    balance+=a<b?n:-n;
                    if (a>b) continue;
                    auto u=pts[a]-pts[root],v=pts[b]-pts[root];
                    Real len=length(pts[b]-pts[a]);
                    lines.push_back({u,v});
                    perimeter=perimeter+len;
                    moment=moment+(u+v)*(len*.5);
                    normal=normal+cross(u,v)*double(n);
                    g.closed&=std::abs(n)==1;
                }
                g.closed&=balance==0;
                graph.erase(it);
            }
            Real area2=length(normal);
            g.area=area2.hi*.5;
            g.perimeter=perimeter.hi;
            Vertex centroid=moment/perimeter;
            g.center=pts[root]+centroid;
            if (area2>epsilon*epsilon*.5) {
                normal=normal/area2;
                g.normal=normal.rounded();
                g.width=1.e30;
                // Keep both projected bounds compensated until subtraction.
                Vertex along,across;
                for (auto& line:lines) {
                    auto axis=normalized(line[1]-line[0]);
                    auto transverse=cross(normal,axis);
                    if (length(transverse)<1.e-10) continue;
                    transverse=normalized(transverse);
                    axis=cross(transverse,normal);
                    Real minX=1.e20,minY=1.e20,maxX=-1.e20,maxY=-1.e20;
                    for (auto p:g.rim) {
                        auto d=p-pts[root];
                        Real x=dot(d,axis),y=dot(d,transverse);
                        minX=std::min(minX,x);maxX=std::max(maxX,x);
                        minY=std::min(minY,y);maxY=std::max(maxY,y);
                    }
                    if (maxY-minY<g.width) {
                        g.width=(maxY-minY).hi;g.length=(maxX-minX).hi;
                        along=axis;across=transverse;
                    }
                }
                if (g.width<.001 && g.closed) {
                    auto project=[&](Vertex p) {
                        auto d=p-centroid;
                        return XY(dot(d,along).hi,dot(d,across).hi);
                    };
                    for (auto& line:lines) g.projection.push_back({project(line[0]),project(line[1])});
                }
            } else g.closed=false;
            results.push_back(std::move(g));
        }
        return results;
    }
};
} // namespace meshshade
