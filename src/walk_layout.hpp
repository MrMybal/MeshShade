// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "meshshade/session.hpp"
#include "walk_building.hpp"
#include <algorithm>
#include <cmath>

namespace meshshade {
// A shared catalogue preserves the original pivots. History stores only overrides.
struct WalkLayout {
    using Json=cymcp::Json;
    std::shared_ptr<const Json> catalogue;
    std::shared_ptr<const WalkBuilding> building;
    Json changes=Json::object();

    glm::dvec2 panelPoint(const Json& item,glm::dvec2 p,bool inverse=false) const {
        if (!item.contains("owner")) return p;
        const auto key=item.at("owner").get<std::string>();
        if (!changes.contains(key)) return p;
        const auto& base=catalogue->at(key);
        const auto v=inspect(key);
        using P=glm::dvec2;
        auto origin=[](const Json& q){return P(q.at("x").get<double>(),q.at("y").get<double>());};
        const auto angle=glm::radians(v.value("yaw",0.)-base.value("yaw",0.));
        const P x(std::cos(angle),std::sin(angle)),y(-x.y,x.x),scale(v.value("sx",1.),v.value("sy",1.));
        if (inverse) {
            const auto d=p-origin(v);
            return origin(base)+P(glm::dot(x,d),glm::dot(y,d))/scale;
        }
        auto d=(p-origin(base))*scale;
        return origin(v)+x*d.x+y*d.y;
    }

    static void require(bool valid) {
        if (!valid) throw cymcp::Error("InvalidLayout","Aménagement, dimensions ou arrêt non valide.");
    }
    static void range(const Json& value,double low,double high) {
        require(value.is_number() && value>=low && value<=high);
    }
    explicit WalkLayout(const Json& data) {
        const auto& base=data.at("catalogue");
        require(base.is_object() && !base.empty() && base.size()<=32768);
        for (auto& [id,c]:base.items()) {
            require(!id.empty() && id.size()<=128 && c.at("name").is_string() && c.at("name").get_ref<const std::string&>().size()<=256);
            auto type=c.at("kind").get<std::string>();
            require(type=="furniture" || type=="interior" || type=="sign" || type=="lift");
            for (auto key:{"x","y","z","yaw"}) range(c.at(key),-10000,10000);
            if (type=="lift") {
                const auto& stops=c.at("stops");
                require(stops.is_array() && !stops.empty() && stops.size()<=128 && c.at("zone").is_string());
                for (auto& z:stops) range(z,-10000,10000);
            }
        }
        catalogue=std::make_shared<const Json>(base);
        require(data.at("changes").is_object());
        for (const auto& [id,delta]:data.at("changes").items()) apply(id,delta);
        if (data.contains("building")) {
            building=std::make_shared<WalkBuilding>(data.at("building"));
            for (auto& [id,item]:base.items()) if (item.at("kind")=="lift")
                require(building->source.contains(id) && building->source.at(id).at("type")=="shaft" && !changes.contains(id));
        }
    }
    void apply(const std::string& id,const Json& patch) {
        require(catalogue->contains(id) && patch.is_object());
        const auto& base=catalogue->at(id);
        const bool lift=base.at("kind")=="lift";
        if (patch.value("reset",false)) changes.erase(id);
        for (auto& [key,v]:patch.items()) {
            if (key=="reset" || key=="id") continue;
            if (key=="x" || key=="y" || (key=="z" && !lift) || key=="yaw") range(v,-10000,10000);
            else if (key=="sx" || key=="sy" || (key=="sz" && !lift)) range(v,lift?.65:.25,lift?1.25:4.);
            else if (key==(lift?"enabled":"visible")) require(v.is_boolean());
            else if (key=="speed" && lift) range(v,.25,4.);
            else if (key=="closed" && lift) {
                const auto& stops=base.at("stops");
                require(v.is_array() && v.size()<=stops.size());
                for (auto& z:v) require(std::find(stops.begin(),stops.end(),z)!=stops.end() &&
                                        std::count(v.begin(),v.end(),z)==1);
            } else require(false);
            changes[id][key]=v;
        }
    }
    // The F5 inspector speaks in absolute stop heights. F6 and the document
    // use identities, so moving a deck cannot inadvertently reopen a stop.
    Json view(const std::string& id) const {
        auto result=inspect(id);
        if (!building || result.at("kind")!="lift") return result;
        auto& car=building->items.at(id);
        auto& origin=building->source.at(id);
        for (auto k:{"x","y","yaw","enabled","speed","name"}) result[k]=car.at(k);
        result["sx"]=car.at("width").get<double>()/origin.at("width").get<double>();
        result["sy"]=car.at("depth").get<double>()/origin.at("depth").get<double>();
        result["stops"]=Json::array(); result["closed"]=Json::array();
        for (auto& level:building->ordered(car)) {
            result["stops"].push_back(building->z(level));
            if (WalkBuilding::has(car.at("closed"),level)) result["closed"].push_back(building->z(level));
        }
        return result;
    }
    void edit(const std::string& id,const Json& patch) {
        if (!building || !catalogue->contains(id) || catalogue->at(id).at("kind")!="lift") {
            apply(id,patch); return;
        }
        auto b=std::make_shared<WalkBuilding>(*building);
        auto& origin=b->source.at(id);
        if (patch.value("reset",false)) b->items[id]=origin;
        Json update{{"id",id}};
        for (auto& [k,value]:patch.items()) {
            if (k=="reset" || k=="id") continue;
            if (k=="closed") {
                update[k]=Json::array();
                for (auto& z:value) {
                    bool found=false;
                    for (auto& key:b->items.at(id).at("levels")) if (b->z(key.get<std::string>())==z) {
                        update[k].push_back(key); found=true; break;
                    }
                    require(found);
                }
            } else if (k=="sx" || k=="sy") {
                range(value,.65,1.25);
                auto dimension=k=="sx"?"width":"depth";
                update[dimension]=origin.at(dimension).get<double>()*value.get<double>();
            } else {
                require(k=="x" || k=="y" || k=="yaw" || k=="enabled" || k=="speed");
                update[k]=value;
            }
        }
        b->apply(Json::array({update}));
        building=std::move(b);
    }
    Json inspect(const std::string& id) const {
        require(catalogue->contains(id));
        Json item=catalogue->at(id);
        item["id"]=id;
        if (changes.contains(id)) item.update(changes.at(id));
        return item;
    }
};
} // namespace meshshade
