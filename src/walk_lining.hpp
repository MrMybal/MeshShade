// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "walk_fine_boundary.hpp"

namespace meshshade {
// The same clipped surface feeds the integrity audit, airflow and
// pedestrian rasterizer. Convert to GPU vertices only after all the cuts.
struct LiningSurface {
    using Point=FineBoundary::Vertex;
    using Tri=FineBoundary::Face;
    using Real=FineBoundary::Real;
    using Display=std::vector<FineBoundary::Tri>;
    using Faces=std::vector<Tri>;
    struct Patch {glm::dvec3 origin;Faces triangles;};
    Faces physical,caps;
    // Twice the area, in square metres. Keep both halves of a 1e-78 m square.
    static constexpr double minCross=1.e-161;

    // Clip in the tool frame. Keep the discarded polygon only for voluntary
    // openings. Its exact contour is the virtual plug used by the air test.
    bool trim(Point center,const lining::Frame& basis,glm::dvec3 half,bool protect) {
        struct Corner {Point p,local;};
        using Polygon=std::array<Corner,12>; // triangle and six half-space cuts
        auto emit=[](Faces& faces,const Polygon& polygon,int count) {
            for (int j=2;j<count;++j) {
                Tri t{polygon[0].p,polygon[j-1].p,polygon[j].p};
                if (length(cross(t[1]-t[0],t[2]-t[0]))>minCross)
                    faces.push_back(t);
            }
        };
        bool changed=false;
        Faces result;
        result.reserve(physical.size());
        for (auto& t:physical) {
            Polygon current,inside,outside;
            for (int i=0;i<3;++i) current[i]={t[i],basis.project(t[i]-center)};
            bool separate=false;
            for (int k=0;k<3;++k) {
                auto bounds=std::minmax({current[0].local[k],current[1].local[k],current[2].local[k]});
                if (bounds.first>half[k] || bounds.second< -half[k]) {separate=true;break;}
            }
            if (separate) {result.push_back(t);continue;}
            auto prior=result.size();
            int n=3;
            for (int plane=0;plane<6 && n>=3;++plane) {
                int k=plane/2;
                double sign=plane%2?-1.:1.;
                int kept=0,rejected=0;
                bool clipped=false;
                for (int i=0;i<n;++i) {
                    auto& a=current[i];auto& b=current[(i+1)%n];
                    Real u=half[k]+sign*a.local[k],v=half[k]+sign*b.local[k];
                    if (u>=0) inside[kept++]=a;
                    if (u<=0) outside[rejected++]=a;
                    clipped|=u<0;
                    if ((u<0 && v>0) || (u>0 && v<0)) {
                        // Interpolate on the edge in both frames. Inverting
                        // a rounded rotation would move the point off its
                        // source triangle by more than the width of the gap.
                        bool fromA=std::abs(u.hi)<=std::abs(v.hi);
                        auto& start=fromA?a:b;
                        auto& end=fromA?b:a;
                        auto ratio=fromA?u/(u-v):v/(v-u);
                        Point q=start.local+(end.local-start.local)*ratio;
                        q[k]=-sign*half[k];
                        Point p=start.p+(end.p-start.p)*ratio;
                        inside[kept++]=outside[rejected++]={p,q};
                    }
                }
                if (clipped) emit(result,outside,rejected);
                std::copy_n(inside.begin(),kept,current.begin());
                n=kept;
            }
            if (n<3) {
                result.resize(prior);
                result.push_back(t);
            } else {
                if (protect) emit(caps,current,n);
                changed=true;
            }
        }
        if (changed) physical.swap(result);
        return changed;
    }

    void weld(FineBoundary& vertices,std::size_t first,const Faces& reference) {
        for (auto k=first;k<reference.size();++k) for (auto p:reference[k]) vertices.vertex(p);
        for (auto* faces:{&physical,&caps}) {
            for (auto& t:*faces) for (auto& p:t) {
                auto k=vertices.vertex(p);
                p=vertices.pts[k];
            }
            std::erase_if(*faces,[](const Tri& t) {
                return length(cross(t[1]-t[0],t[2]-t[0]))<minCross;
            });
        }
    }
};
} // namespace meshshade
