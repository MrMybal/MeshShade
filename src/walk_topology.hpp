// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "walk_sculpt.hpp"
#include <array>

namespace meshshade {
// A module owns a short edit log, never a modified copy of a shared asset.
// Stable IDs survive deletion. Only the triangle buffers for rendering are dense.
struct WalkTopology {
    using Json=cymcp::Json;
    using P=WalkSculpt::P;
    using Edge=std::pair<unsigned,unsigned>;
    using Tri=std::array<unsigned,3>;
    struct Face {
        Tri vertices;
        unsigned slot,sample; // source triangle for the material
        bool active=true;
    };
    WalkSculpt mesh;
    std::vector<Face> faces;
    std::map<Edge,std::set<unsigned>> edges;
    std::vector<unsigned> faceIds,first;
    std::set<unsigned> changed;
    std::set<Edge> protectedEdges;
    std::set<unsigned> missing;
    static constexpr unsigned maxOps=4096;
    static void need(bool ok,const char* why) {
        if (!ok) throw cymcp::Error("InvalidTopology",why);
    }
    static Edge edge(unsigned a,unsigned b) {return {std::min(a,b),std::max(a,b)};}
    static unsigned integer(const Json& value) {
        need(value.is_number_integer() && value>=0 && value<2000000,"Numéro hors limites.");
        return value.get<unsigned>();
    }
    unsigned vertex(const Json& value) const {
        auto i=integer(value);
        need(mesh.live(i),"Sommet absent ou supprimé.");
        return i;
    }
    unsigned face(const Json& value) const {
        auto i=integer(value);
        need(i<faces.size() && faces[i].active,"Face absente ou supprimée.");
        return i;
    }
    static std::array<Edge,3> sides(Tri t) {
        return {edge(t[0],t[1]),edge(t[1],t[2]),edge(t[2],t[0])};
    }
    unsigned append(Tri t,unsigned slot,unsigned sample,bool original=false) {
        if (!original) {
            need(faces.size()<1000000,"Trop de faces dans ce module.");
            auto a=mesh.points[t[0]],b=mesh.points[t[1]],c=mesh.points[t[2]];
            need(glm::length(glm::cross(b-a,c-a))>1.e-8 &&
                 glm::length(glm::cross(glm::vec3(b)-glm::vec3(a),glm::vec3(c)-glm::vec3(a)))>1.e-8f,
                 "Les trois points doivent former un triangle.");
            auto sorted=t;
            std::sort(sorted.begin(),sorted.end());
            for (auto e:sides(t)) if (auto it=edges.find(e);it!=edges.end()) {
                need(!protectedEdges.contains(e),"Contour volontaire protégé. Libérer le bord avant de le modifier.");
                for (auto i:it->second) {
                    auto test=faces[i].vertices;
                    std::sort(test.begin(),test.end());
                    need(test!=sorted,"Cette face existe déjà.");
                }
                need(it->second.size()<2,"Cette arête porte déjà deux faces.");
            }
            changed.insert(slot);
            std::erase_if(missing,[&](unsigned i){
                auto verts=faces[i].vertices;
                std::sort(verts.begin(),verts.end());
                return verts==sorted;
            });
        }
        auto id=unsigned(faces.size());
        faces.push_back({t,slot,sample});
        for (auto e:sides(t)) if (e.first!=e.second) edges[e].insert(id);
        return id;
    }
    void retire(unsigned i) {
        auto& f=faces.at(i);
        changed.insert(f.slot);
        f.active=false;
        // Deleting just a face leaves its boundary available for refilling.
        for (auto e:sides(f.vertices)) if (e.first!=e.second) edges.at(e).erase(i);
    }
    void eraseEdge(Edge e) {
        need(!protectedEdges.contains(e),"Arête protégée par une ouverture volontaire.");
        auto adjacent=edges.at(e);
        for (auto i:adjacent) retire(i);
        edges.erase(e);
    }
    unsigned insert(P p,WalkSculpt::Changes* moves,P delta=P(0)) {
        need(mesh.points.size()<65535,"Limite de sommets atteinte.");
        for (unsigned i=0;i<mesh.points.size();++i) if (mesh.live(i))
            need(glm::vec3(mesh.points[i])!=glm::vec3(p),"Un sommet existe déjà à cet endroit.");
        auto k=unsigned(mesh.points.size());
        mesh.points.push_back(p);
        if (moves && delta!=P(0)) (*moves)[k]=delta;
        return k;
    }
    explicit WalkTopology(const WalkSculpt& source):mesh(source) {
        for (unsigned slot=0;slot+1<source.offsets.size();++slot) {
            first.push_back(source.offsets[slot]/3);
            for (unsigned n=source.offsets[slot];n<source.offsets[slot+1];n+=3) {
                auto& c=source.corners;
                append({c[n],c[n+1],c[n+2]},slot,n/3,true);
            }
        }
        faceIds.reserve(faces.size());
        for (unsigned i=0;i<faces.size();++i) faceIds.push_back(i);
    }
    void rebuild() {
        mesh.corners.clear();mesh.offsets.clear();mesh.incident.clear();mesh.wires.clear();
        mesh.incident.resize(mesh.points.size());faceIds.clear();
        for (auto& [e,ids]:edges) if (ids.empty()) mesh.wires.insert(e);
        std::vector<std::vector<unsigned>> bySlot(first.size());
        for (unsigned i=0;i<faces.size();++i) if (faces[i].active) bySlot.at(faces[i].slot).push_back(i);
        mesh.offsets.push_back(0);
        for (auto& group:bySlot) {
            for (auto i:group) {
                for (auto v:faces[i].vertices) {
                    mesh.incident[v].push_back(unsigned(faceIds.size()));
                    mesh.corners.push_back(v);
                }
                faceIds.push_back(i);
            }
            mesh.offsets.push_back(unsigned(mesh.corners.size()));
        }
    }
    void step(const Json& cmd,const Json& parts,WalkSculpt::Changes* moves) {
        need(cmd.is_object() && cmd.contains("op") && cmd.at("op").is_string(),"Opération de topologie absente.");
        const auto& op=cmd.at("op").get_ref<const std::string&>();
        auto fields=[&](std::initializer_list<const char*> names) {
            need(cmd.size()==names.size()+1 && std::ranges::all_of(names,[&](auto k){return cmd.contains(k);}),
                 "Paramètres de topologie incompatibles.");
        };
        auto delta=[&](unsigned k){return moves?WalkSculpt::delta(*moves,k):P(0);};
        if (op=="add_vertex") {
            fields({"position"});
            auto& p=cmd.at("position");
            need(p.is_array() && p.size()==3,"Trois coordonnées locales sont nécessaires.");
            P q{};
            for (int i=0;i<3;++i) {
                need(p[i].is_number() && std::isfinite(p[i].get<double>()) && std::abs(p[i].get<double>())<=10000,
                    "Coordonnée de sommet incorrecte.");
                q[i]=p[i].get<double>();
            }
            insert(q,moves);
        } else if (op=="delete_vertex") {
            fields({"vertex"});
            const auto v=vertex(cmd.at("vertex"));
            need(mesh.points.size()>mesh.removed.size()+1,"Conserver au moins un sommet dans le module.");
            std::vector<Edge> attached;
            for (auto& [e,_]:edges) if (e.first==v || e.second==v) attached.push_back(e);
            for (auto e:attached) eraseEdge(e);
            mesh.removed.insert(v);
            if (moves) moves->erase(v);
        } else if (op=="delete_face" || op=="split_face") {
            fields({"face"});
            auto i=face(cmd.at("face"));
            auto f=faces[i];
            retire(i);
            if (op=="delete_face") {missing.insert(i);return;}
            auto [a,b,c]=f.vertices;
            auto k=insert((mesh.points[a]+mesh.points[b]+mesh.points[c])/3.,moves,(delta(a)+delta(b)+delta(c))/3.);
            append({a,b,k},f.slot,f.sample);
            append({b,c,k},f.slot,f.sample);
            append({c,a,k},f.slot,f.sample);
        } else if (op=="add_face") {
            fields({"vertices","part"});
            const auto& ids=cmd.at("vertices");
            need(ids.is_array() && ids.size()==3,"Choisir trois sommets.");
            auto part=integer(cmd.at("part"));
            auto it=std::find(parts.begin(),parts.end(),part);
            need(it!=parts.end(),"Pièce étrangère au module.");
            auto slot=unsigned(it-parts.begin());
            Tri t{vertex(ids[0]),vertex(ids[1]),vertex(ids[2])};
            // Reuse a neighbouring material sample when possible.
            auto sample=first.at(slot);
            for (auto e:sides(t)) if (edges.contains(e))
                for (auto id:edges.at(e)) if (faces[id].slot==slot) sample=faces[id].sample;
            // Refilling an earlier triangle restores its own colour, even if
            // adjacent faces have another tint in this material.
            for (auto old=faces.rbegin();old!=faces.rend();++old) {
                if (!old->active && old->slot==slot && std::is_permutation(t.begin(),t.end(),old->vertices.begin())) {
                    sample=old->sample;break;
                }
            }
            append(t,slot,sample);
        } else {
            fields({"vertices"});
            auto& ids=cmd.at("vertices");
            need(ids.is_array() && ids.size()==2,"Choisir deux sommets.");
            auto a=vertex(ids[0]),b=vertex(ids[1]);
            need(a!=b,"Choisir deux sommets distincts.");
            auto e=edge(a,b);
            if (op=="add_edge") {
                need(!edges.contains(e),"Cette arête existe déjà.");
                edges.try_emplace(e);return;
            }
            need(edges.contains(e),"Cette arête n’existe pas.");
            if (op=="protect_edge" || op=="release_edge") {
                if (op=="protect_edge") {
                    need(edges.at(e).size()<=1,"Choisir le bord d’une ouverture.");
                    protectedEdges.insert(e);
                } else protectedEdges.erase(e);
                return;
            }
            if (op=="delete_edge") {
                missing.insert(edges.at(e).begin(),edges.at(e).end());
                eraseEdge(e);return;
            }
            need(op=="split_edge","Opération de topologie inconnue.");
            auto adjacent=edges.at(e);
            bool keep=protectedEdges.erase(e)!=0;
            auto k=insert((mesh.points[a]+mesh.points[b])*.5,moves,(delta(a)+delta(b))*.5);
            eraseEdge(e);
            edges.try_emplace(edge(a,k));edges.try_emplace(edge(b,k));
            for (auto i:adjacent) {
                auto f=faces.at(i);
                auto t=f.vertices;
                if (edge(t[0],t[1])!=e) std::rotate(t.begin(),t.begin()+1,t.end());
                if (edge(t[0],t[1])!=e) std::rotate(t.begin(),t.begin()+1,t.end());
                append({t[0],k,t[2]},f.slot,f.sample);
                append({k,t[1],t[2]},f.slot,f.sample);
            }
            if (keep) {protectedEdges.insert(edge(a,k));protectedEdges.insert(edge(b,k));}
        }
    }
    void apply(const Json& list,const Json& parts,WalkSculpt::Changes* moves=nullptr) {
        need(list.is_array() && list.size()<=maxOps && first.size()==parts.size(),"Liste de topologie incompatible.");
        for (auto& command:list) step(command,parts,moves);
        rebuild();
    }
    Json counts() const {
        return {{"vertices",mesh.points.size()-mesh.removed.size()},{"edges",edges.size()},
                {"faces",faceIds.size()},{"wires",mesh.wires.size()},{"next_vertex",mesh.points.size()},
                {"next_face",faces.size()}};
    }
    Json inspect(const Json& item,unsigned start,unsigned limit) const {
        auto out=counts();
        out["triangles"]=Json::array();out["links"]=Json::array();
        for (unsigned i=start;i<faces.size() && out["triangles"].size()<limit;++i) if (faces[i].active) {
            auto& f=faces[i];
            out["triangles"].push_back({{"face",i},{"vertices",f.vertices},{"part",item.at("parts").at(f.slot)}});
        }
        unsigned j=0;
        for (auto& [e,ids]:edges) {
            if (j++<start) continue;
            if (out["links"].size()>=limit) break;
            out["links"].push_back({{"vertices",{e.first,e.second}},{"faces",ids}});
        }
        return out;
    }
};
} // namespace meshshade
