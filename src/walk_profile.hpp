// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <cymcp/core.hpp>
#include <glm/glm.hpp>
#include <algorithm>
#include <cmath>
#include <vector>

namespace meshshade {
// A monotone parameter along the module makes a one-to-one displacement
// field. Skin, glass, joints and trims sample exactly the same field.
struct WalkProfile {
    using Json=cymcp::Json;
    using P=glm::dvec3;
    std::vector<P> spine,section;
    static void need(bool ok,const char* why) {
        if (!ok) throw cymcp::Error("InvalidProfile",why);
    }
    static std::vector<P> curve(const Json& list,bool vertical) {
        need(list.is_array() && (list.empty() || (list.size()>=2 && list.size()<=24)),
            "Une courbe exige de 2 à 24 points.");
        std::vector<P> out;
        for (auto& v:list) {
            need(v.is_array() && v.size()==(vertical?2:3),"Point de profil incomplet.");
            for (auto& n:v) need(n.is_number() && std::isfinite(n.get<double>()) && std::abs(n.get<double>())<=60.,
                "Déport maximal de 60 m.");
            P p(v.at(0).get<double>(),v.at(1).get<double>(),vertical?0.:v.at(2).get<double>());
            need(out.empty()?p.x==0.:p.x>=out.back().x+.00499999,"Points dans l’ordre, espacés de 0,5 % au minimum.");
            out.push_back(p);
        }
        need(out.empty() || out.back().x==1.,"La courbe doit aller de 0 à 100 %.");
        return out;
    }
    explicit WalkProfile(const Json& v) {
        if (v.contains("spine")) spine=curve(v.at("spine"),false);
        if (v.contains("profile")) section=curve(v.at("profile"),true);
    }
    bool active() const {return !spine.empty() || !section.empty();}
    static P sample(const std::vector<P>& line,double t) {
        if (line.empty()) return P(t,0,0);
        if (t<=0.) return line.front();
        if (t>=1.) return line.back();
        auto it=std::upper_bound(line.begin(),line.end(),t,[](double s,const P& p){return s<p.x;});
        const auto a=*(it-1),b=*it;
        return a+(b-a)*((t-a.x)/(b.x-a.x));
    }
    double offset(double u,double v) const {
        auto q=sample(spine,u);
        return std::lerp(q.y,q.z,std::clamp(v,0.,1.))+sample(section,v).y;
    }
    static double extent(const Json& item,int axis) {
        const auto& f=item.at("frame");
        return (f.at("hi").at(axis).get<double>()-f.at("lo").at(axis).get<double>())*
            item.at(axis==0?"sx":axis==1?"sy":"sz").get<double>();
    }
};
} // namespace meshshade
