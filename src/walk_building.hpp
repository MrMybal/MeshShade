// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "walk_outline.hpp"
#include "walk_envelope.hpp"
#include <cymcp/core.hpp>
#include <algorithm>
#include <cmath>
#include <set>
#include <string>

namespace meshshade {
// Deck identities are independent of elevation. A shaft refers to deck IDs,
// including for suspended stops, so a change of elevation is a single edit.
struct WalkBuilding {
    using Json=cymcp::Json;
    Json source,items,bounds;
    std::shared_ptr<const WalkEnvelope> envelope;
    static void need(bool ok,const char* why) {
        if (!ok) throw cymcp::Error("InvalidStructure",why);
    }
    static bool has(const Json& list,const std::string& id) {
        return std::find(list.begin(),list.end(),id)!=list.end();
    }
    static double number(const Json& p,const char* key,double low,double high) {
        need(p.contains(key) && p.at(key).is_number(),"Cote manquante ou non numérique.");
        double n=p.at(key).get<double>();
        need(std::isfinite(n) && n>=low && n<=high,"Cote hors limites.");
        return n;
    }
    explicit WalkBuilding(const Json& data):source(data.at("source")),items(source),bounds(data.at("bounds")) {
        need(bounds.is_array() && bounds.size()==4,"Limites de la visite absentes.");
        need(source.is_object() && !source.empty() && source.size()<=256,"Références invalides.");
        validate();
        if (data.contains("edits")) {
            for (auto& [id,v]:data.at("edits").items()) items[id]=v;
            validate();
        }
        if (data.contains("envelope")) envelope=std::make_shared<WalkEnvelope>(data.at("envelope"),items,bounds);
    }
    Json edits() const {
        auto result=Json::object();
        for (auto& [id,v]:items.items())
            if (!source.contains(id) || v!=source.at(id)) result[id]=v;
        return result;
    }
    Json save() const {
        Json result={{"source",source},{"edits",edits()},{"bounds",bounds}};
        if (envelope) result["envelope"]={{"source",*envelope->source},{"edits",envelope->edits}};
        if (envelope && envelope->profiles) result["envelope"]["profiles"]=true;
        if (envelope && envelope->models) result["envelope"]["models"]=envelope->models->data;
        if (envelope && envelope->topology) result["envelope"]["topology"]=true;
        if (envelope && envelope->integrity) result["envelope"]["integrity"]=true;
        if (envelope && envelope->connections) result["envelope"]["connections"]=*envelope->connections;
        if (envelope && envelope->seal) result["envelope"]["seal"]=*envelope->seal;
        return result;
    }
    double z(const std::string& key) const { return items.at(key).at("z").get<double>(); }
    std::vector<std::string> ordered(const Json& shaft) const {
        auto list=shaft.at("levels").get<std::vector<std::string>>();
        std::ranges::sort(list,{},[&](const std::string& k){return z(k);});
        return list;
    }
    void validate() const {
        std::vector<std::string> decks,shafts;
        for (const auto& [id,v]:items.items()) {
            need(!id.empty() && id.size()<=80 && v.is_object() && v.contains("name") && v.at("name").is_string() &&
                !v.at("name").get_ref<const std::string&>().empty() && v.at("name").get_ref<const std::string&>().size()<=100,
                "Nom ou identifiant non valide.");
            const bool level=v.at("type")=="level";
            need(level || v.at("type")=="shaft","Type de construction inconnu.");
            if (source.contains(id)) need(source.at(id).at("type")==v.at("type"),"Type de référence incompatible.");
            (level?decks:shafts).push_back(id);
            if (level) number(v,"z",-500,500);
            if (level && source.contains(id)) {
                need(v.contains("contours")==source.at(id).contains("contours"),"Contours incompatibles.");
                if (v.contains("contours")) FloorOutline(v.at("contours")).validate(bounds);
                continue;
            }
            need(!v.contains("contours"),"Seuls les ponts d'origine ont un contour libre.");
            const double x=number(v,"x",-10000,10000),y=number(v,"y",-10000,10000);
            const double a=number(v,"width",level?6.:2.6,level?300.:18.)*.5;
            const double b=number(v,"depth",level?6.:2.6,level?300.:18.)*.5;
            const double r=number(v,"yaw",-10000,10000)*.017453292519943295;
            const double dx=a*std::abs(std::cos(r))+b*std::abs(std::sin(r));
            const double dy=b*std::abs(std::cos(r))+a*std::abs(std::sin(r));
            if (v.contains("bounds")) need(false,"Emprise non valide.");
            if (level) number(v,"thickness",.1,1.);
            else {
                number(v,"speed",.25,4.);
                need(v.at("enabled").is_boolean() && v.at("levels").is_array() && v.at("closed").is_array(),"Desserte non valide.");
            }
            need(x-dx>=bounds[0] && y-dy>=bounds[1] && x+dx<bounds[2] && y+dy<bounds[3],"Hors du plan de circulation.");
        }
        need(decks.size()<=64 && shafts.size()<=64,"Limite de 64 niveaux et 64 gaines.");
        for (auto& a:decks) for (auto& b:decks) if (a<b) {
            double gap=z(a)-z(b);
            if (source.contains(a) && source.contains(b)) {
                const auto before=source.at(a).at("z").get<double>()-source.at(b).at("z").get<double>();
                need(before*gap>0 && std::abs(gap)>=std::min(3.2,std::abs(before))-.00001,
                     "Conserver l'ordre des ponts et leur hauteur libre.");
            } else need(std::abs(gap)>=3.2-1e-8,"Espacer les niveaux de 3,20 m au minimum.");
        }
        for (auto& id:shafts) {
            auto& v=items.at(id);
            auto& list=v.at("levels");
            need(list.size()>=2 && list.size()<=64,"Choisir au moins deux niveaux.");
            std::set<std::string> seen;
            for (auto& k:list) {
                need(k.is_string() && std::ranges::find(decks,k.get<std::string>())!=decks.end() &&
                     seen.insert(k.get<std::string>()).second,"Niveau absent ou répété.");
            }
            seen.clear();
            for (auto& k:v.at("closed"))
                need(k.is_string() && has(list,k.get<std::string>()) && seen.insert(k.get<std::string>()).second,
                     "Arrêt fermé absent ou répété.");
            auto stops=ordered(v);
            for (auto& k:stops) if (!source.contains(k)) {
                const auto& d=items.at(k);
                double dx=v.at("x").get<double>()-d.at("x").get<double>();
                double dy=v.at("y").get<double>()-d.at("y").get<double>();
                const double r=d.at("yaw").get<double>()*.017453292519943295;
                const double t=v.at("yaw").get<double>()*.017453292519943295-r;
                const double c=std::abs(std::cos(t)),s=std::abs(std::sin(t));
                const double x=v.at("width").get<double>()*.5,y=v.at("depth").get<double>()*.5;
                need(std::abs(dx*std::cos(r)+dy*std::sin(r))+x*c+y*s+.5<=d.at("width").get<double>()*.5 &&
                     std::abs(dy*std::cos(r)-dx*std::sin(r))+x*s+y*c+.5<=d.at("depth").get<double>()*.5,
                     "La gaine dépasse le bord d'un niveau desservi.");
            }
            for (std::size_t j=1;j<stops.size();++j)
                need(z(stops[j])-z(stops[j-1])>=3.19999,"Hauteur insuffisante entre deux paliers.");
        }
        // Separating-axis test in both local frames. Include the perimeter of the guides.
        for (auto& i:shafts) for (auto& j:shafts) if (i<j) {
            const auto& a=items.at(i); const auto& b=items.at(j);
            auto u=ordered(a),v=ordered(b);
            if (z(u.back())+3.1<z(v.front()) || z(v.back())+3.1<z(u.front())) continue;
            const double x=a.at("x").get<double>()-b.at("x").get<double>();
            const double y=a.at("y").get<double>()-b.at("y").get<double>();
            auto angle=[](auto& obj){return obj.at("yaw").template get<double>()*.017453292519943295;};
            auto extent=[&](auto& obj,double r){
                return .5*(obj.at("width").template get<double>()*std::abs(std::cos(angle(obj)-r))+
                           obj.at("depth").template get<double>()*std::abs(std::sin(angle(obj)-r)));
            };
            bool free=false;
            for (double r:{angle(a),angle(b),angle(a)+1.57079632679,angle(b)+1.57079632679})
                free|=std::abs(x*std::cos(r)+y*std::sin(r))>=extent(a,r)+extent(b,r)+.5;
            need(free,"Deux gaines se recouvrent.");
        }
    }
    void apply(const Json& changes) {
        const auto old=items;
        for (auto& patch:changes) {
            const auto id=patch.at("id").get<std::string>();
            if (patch.value("remove",false) || patch.value("reset",false)) {
                need(items.contains(id),"Élément absent.");
                if (source.contains(id)) {
                    need(!patch.value("remove",false),"Utiliser Origine pour rétablir cet élément du plan.");
                    items[id]=source.at(id);
                } else items.erase(id);
                continue;
            }
            if (!items.contains(id)) {
                need(patch.contains("type"),"Indiquer le type du nouvel élément.");
                const bool floor=patch.at("type")=="level";
                items[id]={{"type",patch.at("type")},{"name",id},{"x",0.},{"y",0.},{"yaw",0.},
                           {"width",floor?24.:4.},{"depth",floor?16.:4.}};
                if (floor) {
                    need(patch.contains("z"),"Indiquer l'altitude du nouveau niveau.");
                    items[id]["z"]=patch.at("z");
                    items[id]["thickness"]=.32;
                }
                else items[id].update(Json{{"enabled",true},{"closed",Json::array()},{"levels",Json::array()},{"speed",1.}});
            }
            auto& item=items.at(id);
            for (auto& [key,v]:patch.items()) {
                if (key=="id" || key=="remove" || key=="reset") continue;
                need(item.contains(key) && (key!="type" || v==item.at(key)),"Paramètre incompatible avec cet élément.");
                item[key]=v;
            }
            if (patch.contains("levels") && !patch.contains("closed")) {
                auto& closed=item.at("closed");
                for (auto it=closed.begin();it!=closed.end();) {
                    if (!has(item.at("levels"),it->get<std::string>())) it=closed.erase(it);
                    else ++it;
                }
            }
        }
        validate();
        if (envelope) {
            auto next=std::make_shared<WalkEnvelope>(*envelope);
            next->follow(old,items,bounds);
            envelope=std::move(next);
        }
    }
};
} // namespace meshshade
