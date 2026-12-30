// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <cymcp/core.hpp>
#include <glm/glm.hpp>
#include <algorithm>
#include <bit>
#include <cstdint>
#include <map>
#include <memory>
#include <set>
#include <vector>

namespace meshshade {
// Point numbers refer to the uncut source. A joint between two manufactured
// bodies may have coincident corners with independent point numbers.
struct WalkSculpt {
    using Json=cymcp::Json;
    using P=glm::dvec3;
    using Changes=std::map<unsigned,P>;
    std::vector<P> points;
    std::vector<unsigned> corners,offsets;
    std::vector<std::vector<unsigned>> incident;
    std::set<unsigned> removed;
    std::set<std::pair<unsigned,unsigned>> wires;
    struct Assembly {
        std::vector<unsigned> body;
        std::set<std::pair<unsigned,unsigned>> joints;
        unsigned count=0;
        bool accepts(unsigned i,unsigned j) const {
            return i<body.size() && j<body.size() && joints.contains(std::minmax(body[i],body[j]));
        }
    };
    std::shared_ptr<const Assembly> assembly;
    bool live(unsigned k) const {return k<points.size() && !removed.contains(k);}

    static void need(bool ok,const char* why) {
        if (!ok) throw cymcp::Error("InvalidSculpt",why);
    }
    static unsigned word(const std::string& data,std::size_t pos,int bytes) {
        auto digit=[](char c)->unsigned {
            if (c>='0' && c<='9') return c-'0';
            need(c>='a' && c<='f',"Codage du maillage invalide.");
            return 10+c-'a';
        };
        unsigned result=0;
        for (int i=0;i<bytes;++i)
            result|=((digit(data[pos+2*i])<<4)+digit(data[pos+2*i+1]))<<(8*i);
        return result;
    }
    explicit WalkSculpt(const Json& data) {
        const auto& xyz=data.at("points").get_ref<const std::string&>();
        const auto& faces=data.at("corners").get_ref<const std::string&>();
        need(!xyz.empty() && xyz.size()%24==0 && xyz.size()/24<=65535 &&
            faces.size()%12==0 && faces.size()/4<=2000000,"Dimensions du maillage invalides.");
        points.reserve(xyz.size()/24);
        for (std::size_t i=0;i<xyz.size();i+=24) {
            P p{};
            for (int j=0;j<3;++j) {
                p[j]=std::bit_cast<float>(std::uint32_t(word(xyz,i+8*j,4)));
                need(std::isfinite(p[j]) && std::abs(p[j])<1.e5,"Sommet non valide.");
            }
            points.push_back(p);
        }
        incident.resize(points.size());
        corners.reserve(faces.size()/4);
        for (std::size_t i=0;i<faces.size();i+=4) {
            auto k=word(faces,i,2);
            need(k<points.size(),"Indice de sommet invalide.");
            incident[k].push_back(unsigned(corners.size()/3));
            corners.push_back(k);
        }
        offsets.push_back(0);
        for (auto& n:data.at("counts")) {
            need(n.is_number_unsigned() && n>0 && n<=corners.size() && n.get<unsigned>()%3==0,
                "Nombre de coins invalide.");
            offsets.push_back(offsets.back()+n.get<unsigned>());
            need(offsets.back()<=corners.size(),"Matériau hors du maillage.");
        }
        need(offsets.back()==corners.size() && std::ranges::none_of(incident,[](const auto& a){return a.empty();}),
            "Maillage de sculpture incomplet.");
        if (data.contains("bodies")) {
            auto a=std::make_shared<Assembly>();
            const auto& ids=data.at("bodies").get_ref<const std::string&>();
            need(ids.size()==4*(corners.size()/3),"Association face et corps invalide.");
            std::vector<int> owner(points.size(),-1);
            std::set<unsigned> used;
            for (std::size_t i=0;i<corners.size();i+=3) {
                auto body=word(ids,4*(i/3),2);
                for (auto k=i;k<i+3;++k) {
                    int& assigned=owner[corners[k]];
                    need(assigned<0 || assigned==int(body),"Sommet partagé par deux corps indépendants.");
                    assigned=int(body);
                }
                used.insert(body);
                a->body.push_back(body);
            }
            a->count=unsigned(used.size());
            need(!used.empty() && *used.rbegin()+1==a->count,"Numéros de corps discontinus.");
            const auto& pairs=data.at("contacts").get_ref<const std::string&>();
            need(pairs.size()%8==0,"Registre de raccords incomplet.");
            for (std::size_t i=0;i<pairs.size();i+=8) {
                auto left=word(pairs,i,2),right=word(pairs,i+4,2);
                need(left<right && right<a->count && a->joints.emplace(left,right).second,
                     "Raccord de référence invalide.");
            }
            assembly=std::move(a);
        }
    }
    static Json triple(P p) {return Json::array({p.x,p.y,p.z});}
    static P delta(const Changes& edits,unsigned k) {
        auto it=edits.find(k);
        return it==edits.end()?P(0):it->second;
    }
    P at(const Changes& edits,unsigned k) const {return points.at(k)+delta(edits,k);}
    std::set<unsigned> adjacent(unsigned k) const {
        std::set<unsigned> found;
        for (auto tri:incident.at(k)) for (int j=0;j<3;++j) found.insert(corners[tri*3+j]);
        for (auto [a,b]:wires) if (a==k || b==k) found.insert(a==k?b:a);
        found.erase(k);return found;
    }
    P normal(const Changes& edits,unsigned tri) const {
        auto a=at(edits,corners[3*tri]);
        return glm::cross(at(edits,corners[3*tri+1])-a,at(edits,corners[3*tri+2])-a);
    }
    void merge(Changes& edited,const Json& list) const {
        need(list.is_array() && list.size()<=points.size(),"Liste de sommets non valide.");
        std::set<unsigned> seen;
        for (auto& e:list) {
            need(e.is_object() && e.contains("vertex") && e.contains("delta") && e.size()==2 &&
                e.at("vertex").is_number_integer() && e.at("vertex")>=0 && e.at("vertex")<points.size(),
                "Sommet absent du module.");
            auto k=e.at("vertex").get<unsigned>();
            need(live(k),"Sommet supprimé.");
            need(seen.insert(k).second,"Sommet répété dans la même modification.");
            auto& d=e.at("delta");
            need(d.is_array() && d.size()==3,"Trois décalages en mètres sont attendus.");
            P q{};
            for (int i=0;i<3;++i) {
                need(d[i].is_number() && std::isfinite(d[i].get<double>()) &&
                    std::abs(d[i].get<double>())<=60,"Décalage maximal de 60 m par axe.");
                q[i]=d[i].get<double>();
            }
            if (q==P(0)) edited.erase(k); else edited[k]=q;
        }
    }
    Changes read(const Json& item) const {
        Changes out;
        merge(out,item.at("sculpt"));
        return out;
    }
    void check(const Json& v) const {
        need(v.at("parts").size()+1==offsets.size(),"Liaison de module invalide.");
        const auto edits=read(v);
        for (auto [a,b]:wires)
            need(glm::vec3(at(edits,a))!=glm::vec3(at(edits,b)),"Arête libre de longueur nulle.");
        std::set<unsigned> tested;
        for (auto& [k,_]:edits) for (auto t:incident[k]) if (tested.insert(t).second) {
            auto before=normal({},t),after=normal(edits,t);
            double area2=glm::dot(before,before);
            if (area2>1.e-20)
                need(glm::dot(before,after)>area2*1.e-5,"Face écrasée ou retournée. Réduire le déplacement.");
        }
    }
    Json update(const Json& item,const Json& list) const {
        auto out=Json::array();
        if (list.is_array() && list.empty()) return out;
        auto edits=read(item);
        merge(edits,list);
        for (auto& [k,q]:edits) out.push_back({{"vertex",k},{"delta",triple(q)}});
        return out;
    }
    Json inspect(const Json& v,unsigned first,unsigned count) const {
        auto edits=read(v);
        Json result={{"count",points.size()-removed.size()},{"next_vertex",points.size()},{"triangles",corners.size()/3},{"changed",edits.size()},
                     {"vertices",Json::array()}};
        for (unsigned k=first;k<points.size() && result["vertices"].size()<count;++k) {
            if (!live(k)) continue;
            std::set<unsigned> parts;
            for (auto t:incident[k]) {
                auto i=std::upper_bound(offsets.begin(),offsets.end(),3*t)-offsets.begin()-1;
                parts.insert(v.at("parts").at(i).get<unsigned>());
            }
            result["vertices"].push_back({{"vertex",k},{"source",triple(points[k])},
                {"delta",triple(delta(edits,k))},{"position",triple(at(edits,k))},
                {"corners",incident[k].size()},{"parts",parts},{"neighbors",adjacent(k)}});
        }
        return result;
    }
};
struct WalkSculptLibrary {
    using Json=cymcp::Json;
    Json data;
    std::map<std::string,WalkSculpt> meshes;
    explicit WalkSculptLibrary(const Json& models):data(models) {
        WalkSculpt::need(data.is_object() && !data.empty() && data.size()<=16000,"Bibliothèque de sculpture invalide.");
        for (auto& [id,shape]:data.items()) meshes.try_emplace(id,shape);
    }
    const WalkSculpt& get(const Json& item) const {
        WalkSculpt::need(item.contains("model") && item.at("model").is_string() &&
            meshes.contains(item.at("model").get<std::string>()),"Sélectionner un module de coque.");
        return meshes.at(item.at("model").get_ref<const std::string&>());
    }
};
} // namespace meshshade
