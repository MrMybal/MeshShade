// SPDX-License-Identifier: GPL-3.0-or-later
// Included by topology.cpp. Reuse its BVH, separating axes and overlap test.
#include "walk_seal_validation.inl"
WalkIntegrity::Hits WalkIntegrity::crossings(const std::vector<Triangle>& triangles) {
    Hits hits;
    if (triangles.empty()) return hits;
    auto classify=[&](const Triangle& a,const Triangle& b) {
        auto n=glm::cross(a[1]-a[0],a[2]-a[0]),m=glm::cross(b[1]-b[0],b[2]-b[0]);
        if (glm::length(n)<1.e-10 || glm::length(m)<1.e-10) return 0;
        n=glm::normalize(n);m=glm::normalize(m);
        if (glm::length(glm::cross(n,m))<1.e-7) {
            if (std::abs(glm::dot(n,b[0]-a[0]))>1.e-6) return 0;
            // Project onto an orthonormal basis local to the first face.
            auto u=glm::normalize(a[1]-a[0]),v=glm::cross(n,u);
            auto plane=[&](Triangle t){
                for (auto& p:t) p=P(glm::dot(u,p-a[0]),glm::dot(v,p-a[0]),0);
                return t;
            };
            return intersect(plane(a),plane(b),true)?2:0;
        }
        // Both faces must straddle the other plane. An edge just touching
        // another surface is common at the joints between prefabricated parts.
        auto straddles=[](const Triangle& t,P origin,P normal) {
            double lo=1.e30,hi=-1.e30;
            for (auto p:t) {
                double d=glm::dot(normal,p-origin);
                lo=std::min(lo,d);hi=std::max(hi,d);
            }
            return lo< -1.e-7 && hi>1.e-7;
        };
        return straddles(a,b[0],m) && straddles(b,a[0],n) && overlap_depth(a,b)>1.e-7?1:0;
    };
    candidate_pairs(unsigned(triangles.size()),[&](unsigned i){return triangles[i];},
        [&](unsigned i,unsigned j){
            int kind=classify(triangles[i],triangles[j]);
            if (kind) hits.push_back({i,j,kind==2});
        },cymcp::Cancellation{});
    std::ranges::sort(hits,[](auto x,auto y){return std::tie(x.a,x.b)<std::tie(y.a,y.b);});
    return hits;
}

namespace hullCheck {
using G=WalkTopology;
using Link=G::Edge;
using Moves=WalkSculpt::Changes;
using Point=G::P;
using Report=cymcp::Json;

std::vector<WalkIntegrity::Triangle> geometry(const G& g,const Moves& moves) {
    std::vector<WalkIntegrity::Triangle> tris;
    tris.reserve(g.faceIds.size());
    for (auto i:g.faceIds) {
        auto [a,b,c]=g.faces[i].vertices;
        tris.push_back({g.mesh.at(moves,a),g.mesh.at(moves,b),g.mesh.at(moves,c)});
    }
    return tris;
}
int direction(const G::Tri& t,unsigned a,unsigned b) {
    for (int i=0;i<3;++i) {
        if (t[i]==a && t[(i+1)%3]==b) return 1;
        if (t[i]==b && t[(i+1)%3]==a) return -1;
    }
    return 0;
}
std::vector<Link> links(const Report& row) {
    const auto& ids=row.at("points");
    std::vector<Link> out;
    for (std::size_t i=0;i<ids.size();++i)
        out.push_back(G::edge(ids[i].get<unsigned>(),ids[(i+1)%ids.size()].get<unsigned>()));
    return out;
}
bool protectedPoint(const G& g,unsigned k) {
    return std::ranges::any_of(g.protectedEdges,[&](auto e){return e.first==k || e.second==k;});
}
Report audit(const G& g,const Report& item) {
    auto moves=g.mesh.read(item);
    auto tris=geometry(g,moves);
    Report records=Report::array();
    auto& rows=records.get_ref<Report::array_t&>();
    std::size_t boundary=0,loops=0,branches=0,nonmanifold=0,winding=0,collapsed=0,pinches=0;
    std::size_t overlap=0,crossings=0,marked=0,gaps=0,joints=0;
    std::size_t assembled=0;
    const auto& contract=g.mesh.assembly;
    Groups components(g.faces.size());
    for (const auto& [_,ids]:g.edges) if (ids.size()>1)
        for (auto k:ids) components.join(*ids.begin(),k);
    std::set<unsigned> altered;
    std::map<unsigned,std::set<unsigned>> border;
    auto edited=[&](unsigned i) {
        auto& f=g.faces[i];
        return i!=f.sample || std::ranges::any_of(f.vertices,[&](auto k){return moves.contains(k);});
    };
    for (auto i:g.missing) {
        auto& f=g.faces[i];
        if (!std::ranges::all_of(f.vertices,[&](auto k){return g.mesh.live(k);})) continue;
        auto sides=G::sides(f.vertices);
        bool protectedGap=false,complete=true,joined=false;
        for (auto e:sides) {
            auto it=g.edges.find(e);
            if (it==g.edges.end() || it->second.size()>1) complete=false;
            else if (!it->second.empty()) joined=true;
            protectedGap|=g.protectedEdges.contains(e);
        }
        if (!complete || !joined) continue;
        altered.insert(f.vertices.begin(),f.vertices.end());
        rows.push_back({{"kind","missing"},{"points",f.vertices},{"faces",{i}},{"edited",true},
            {"protected",protectedGap},{"part",item.at("parts")[f.slot]}});
        ++gaps;
    }
    for (auto& [e,ids]:g.edges) {
        auto [a,b]=e;
        if (ids.empty()) continue;
        bool dirty=std::ranges::any_of(ids,edited);
        if (ids.size()==1) {
            border[a].insert(b);border[b].insert(a);
            ++boundary;
            if (dirty) {altered.insert(a);altered.insert(b);}
        } else if (ids.size()>2) {
            ++nonmanifold;
            rows.push_back({{"kind","non_manifold"},{"points",{a,b}},{"faces",ids},{"edited",dirty}});
        } else if (direction(g.faces[*ids.begin()].vertices,a,b)==direction(g.faces[*ids.rbegin()].vertices,a,b)) {
            ++winding;
            rows.push_back({{"kind","winding"},{"points",{a,b}},{"faces",ids},{"edited",dirty}});
        }
    }
    // Boundary components are fillable only if every vertex has degree two.
    std::set<unsigned> visited;
    for (const auto& [start,_]:border) if (visited.insert(start).second) {
        std::vector<unsigned> ring{start};
        bool simple=true,keep=false,dirty=false;
        double length=0;
        std::set<unsigned> adjacent;
        for (std::size_t j=0;j<ring.size();++j) {
            unsigned k=ring[j];
            simple&=border[k].size()==2;
            dirty|=altered.contains(k);
            for (auto n:border[k]) {
                if (visited.insert(n).second) ring.push_back(n);
                if (k>=n) continue;
                auto link=G::edge(k,n);
                keep|=g.protectedEdges.contains(link);
                adjacent.insert(*g.edges.at(link).begin());
                length+=glm::distance(g.mesh.at(moves,k),g.mesh.at(moves,n));
            }
        }
        if (simple) {
            auto prev=start,cur=*border[start].begin();
            for (std::size_t j=1;j<ring.size();++j) {
                ring[j]=cur;
                auto next=*border[cur].begin();
                if (next==prev) next=*border[cur].rbegin();
                prev=cur;cur=next;
            }
            ++loops;
        } else ++branches;
        if (keep) ++marked;
        rows.push_back({{"kind",simple?"loop":"branch"},{"points",ring},{"faces",adjacent},
            {"edited",dirty},{"protected",keep},{"length",length}});
    }
    // More than one fan of triangles around a point is a pinched surface.
    for (unsigned k=0;k<g.mesh.incident.size();++k) {
        auto& incident=g.mesh.incident[k];
        if (incident.size()<2) continue;
        std::vector<unsigned> pending{g.faceIds[incident[0]]};
        std::set<unsigned> group{pending.front()};
        for (std::size_t j=0;j<pending.size();++j) {
            for (auto n:g.faces[pending[j]].vertices) if (k!=n)
                for (auto i:g.edges.at(G::edge(k,n))) if (group.insert(i).second) pending.push_back(i);
        }
        if (group.size()<incident.size()) {
            ++pinches;
            std::set<unsigned> ids;
            for (auto i:incident) ids.insert(g.faceIds[i]);
            rows.push_back({{"kind","pinch"},{"points",{k}},{"faces",ids},{"edited",std::ranges::any_of(ids,edited)}});
        }
    }
    for (unsigned i=0;i<tris.size();++i) {
        auto& t=tris[i];
        if (glm::length(glm::cross(t[1]-t[0],t[2]-t[0]))<1.e-10) {
            auto id=g.faceIds[i];++collapsed;
            rows.push_back({{"kind","degenerate"},{"points",g.faces[id].vertices},{"faces",{id}},{"edited",edited(id)}});
        }
    }
    for (auto hit:WalkIntegrity::crossings(tris)) {
        auto i=g.faceIds[hit.a],j=g.faceIds[hit.b];
        if (hit.coplanar) ++overlap; else ++crossings;
        auto pts=g.faces[i].vertices;
        std::set<unsigned> ids(pts.begin(),pts.end());
        for (auto k:g.faces[j].vertices) ids.insert(k);
        const bool separate=components.root(i)!=components.root(j);
        if (separate) ++joints;
        // A new face, a sculpted corner or a change of connectivity cannot
        // inherit an approval just because it is on another component.
        auto reference=[&](unsigned id) {
            const auto& face=g.faces[id];
            const auto& base=g.faces[face.sample];
            return std::is_permutation(face.vertices.begin(),face.vertices.end(),base.vertices.begin()) &&
                std::ranges::none_of(face.vertices,[&](auto k){return moves.contains(k);});
        };
        auto left=g.faces[i].sample,right=g.faces[j].sample;
        const bool joint=contract && separate && contract->accepts(left,right) && reference(i) && reference(j);
        if (joint) ++assembled;
        rows.push_back({{"kind",hit.coplanar?"overlap":"crossing"},{"points",ids},{"faces",{i,j}},{"separate",separate},
                        {"edited",edited(i)||edited(j)}});
        if (contract) {
            rows.back()["assembly"]=joint;
            if (joint) rows.back()["bodies"]={contract->body[left],contract->body[right]};
        }
    }
    auto priority=[](const Report& r) {
        const auto& kind=r.at("kind").get_ref<const std::string&>();
        if (r.value("assembly",false)) return 16;
        const bool local=r.at("edited").get<bool>();
        if (local) return kind=="missing"?0:kind=="crossing"?1:kind=="overlap"?2:kind=="loop"?3:4;
        return r.value("separate",false)?14:kind=="loop"?10:kind=="crossing"?12:kind=="overlap"?13:11;
    };
    std::stable_sort(rows.begin(),rows.end(),[&](auto& a,auto& b){return priority(a)<priority(b);});
    std::size_t editedIssues=0;
    for (unsigned i=0;i<rows.size();++i) {
        rows[i]["issue"]=i;
        if (rows[i].at("edited").get<bool>()) ++editedIssues;
    }
    const auto apertures=std::count_if(item.at("openings").begin(),item.at("openings").end(),
        [](const auto& o){return o.value("open",true);});
    bool closed=!g.faceIds.empty() && !(boundary || nonmanifold || winding || pinches || collapsed);
    Report info={{"boundary_edges",boundary},{"loops",loops},{"branches",branches},{"missing",gaps},
        {"non_manifold",nonmanifold},{"winding",winding},{"pinches",pinches},{"degenerate",collapsed},
        {"crossings",crossings},{"overlaps",overlap},{"self_intersections",crossings+overlap-joints},
        {"between_components",joints},{"intersecting_pairs",crossings+overlap},
        {"protected_loops",marked},{"protected_edges",g.protectedEdges.size()},{"apertures",apertures},
        {"closed_oriented",closed},{"watertight",closed && !(apertures || crossings || overlap)},
        {"issues",rows.size()},{"edited_issues",editedIssues}};
    if (contract) {
        info["bodies"]=contract->count;
        info["assembly_pairs"]=assembled;
        info["unclassified_pairs"]=crossings+overlap-assembled;
        info["defects"]=rows.size()-assembled;
        info["assembly_closed"]=closed && !apertures && assembled==crossings+overlap;
    }
    return {{"summary",std::move(info)},{"issues",std::move(records)}};
}
// Triangulate in the plane of the contour. Work in metres and refuse to
// bridge a non-planar or branched rim. Never fill through another marked rim.
Report cap(const G& g,const Report& item,const Report& row) {
    auto loop=row.at("points").get<std::vector<unsigned>>();
    G::need(loop.size()>=3 && loop.size()<=256,"Choisir un contour simple de 3 à 256 points.");
    auto moves=g.mesh.read(item);
    auto pos=[&](unsigned i){return g.mesh.at(moves,i);};
    auto rim=links(row);
    int order=0;
    for (unsigned i=0;i<loop.size();++i) {
        auto& f=g.faces[*g.edges.at(rim[i]).begin()];
        int dir=direction(f.vertices,loop[i],loop[(i+1)%loop.size()]);
        G::need(!order || order==dir,"Corriger d’abord l’orientation du contour.");
        order=dir;
    }
    const auto slot=g.faces[*g.edges.at(rim.front()).begin()].slot;
    if (order==1) std::reverse(loop.begin(),loop.end());
    auto origin=pos(loop[0]);
    Point n(0.);
    for (std::size_t j=1;j+1<loop.size();++j)
        n+=glm::cross(pos(loop[j])-origin,pos(loop[j+1])-origin);
    G::need(glm::length(n)>1.e-8,"Contour sans aire.");
    n=glm::normalize(n);
    for (auto k:loop) G::need(std::abs(glm::dot(n,pos(k)-origin))<=.001,"Contour non plan. Utiliser les faces manuelles.");
    auto side=[&](unsigned a,unsigned b,unsigned c){return glm::dot(n,glm::cross(pos(b)-pos(a),pos(c)-pos(a)));};
    Report ops=Report::array();
    while (loop.size()>2) {
        bool ok=false;
        for (std::size_t j=0;j<loop.size();++j) {
            unsigned a=loop[(j+loop.size()-1)%loop.size()],b=loop[j],c=loop[(j+1)%loop.size()];
            if (side(a,b,c)<=1.e-9) continue;
            auto inside=[&](unsigned k) {
                return k!=a && k!=b && k!=c && side(a,b,k)>=-1.e-9 && side(b,c,k)>=-1.e-9 && side(c,a,k)>=-1.e-9;
            };
            if (std::ranges::any_of(loop,inside)) continue;
            ops.push_back({{"op","add_face"},{"vertices",{a,b,c}},{"part",item.at("parts").at(slot)}});
            loop.erase(loop.begin()+j);ok=true;break;
        }
        G::need(ok,"Impossible de trianguler ce contour sans ambiguïté.");
    }
    return ops;
}

using PairSet=std::set<std::pair<unsigned,unsigned>>;
// A protected rim can also be inside a larger loop or an old missing face.
// Clip each marked segment to the proposed triangle and its 1 mm plane slab.
bool coversRim(const G& g,const Moves& moves,const G::Tri& ids) {
    if (g.protectedEdges.empty()) return false;
    auto at=[&](unsigned k){return g.mesh.at(moves,k);};
    auto a=at(ids[0]),b=at(ids[1]),c=at(ids[2]);
    auto normal=glm::normalize(glm::cross(b-a,c-a));
    for (auto [i,j]:g.protectedEdges) {
        auto start=at(i),end=at(j);
        double low=0.,high=1.;
        auto clip=[&](Point p,Point axis,double margin) {
            double x=glm::dot(start-p,axis)+margin,y=glm::dot(end-p,axis)+margin;
            if (x<0 && y<0) return false;
            if (x<0) low=std::max(low,x/(x-y));
            if (y<0) high=std::min(high,x/(x-y));
            return low<=high;
        };
        if (clip(a,normal,.001) && clip(a,-normal,.001) &&
            clip(a,glm::cross(normal,b-a),0) && clip(b,glm::cross(normal,c-b),0) &&
            clip(c,glm::cross(normal,a-c),0) && high-low>1.e-8) return true;
    }
    return false;
}
PairSet conflicts(const G& g,const Moves& moves) {
    PairSet out;
    for (auto hit:WalkIntegrity::crossings(geometry(g,moves)))
        out.insert(G::edge(g.faceIds[hit.a],g.faceIds[hit.b]));
    return out;
}
Report fix(const G& g,const Report& item,const Report& cmd) {
    G::need(cmd.is_object() && cmd.contains("issue") && cmd.contains("action") && cmd.at("action").is_string(),
            "Sélectionner un défaut et une correction.");
    const auto selected=G::integer(cmd.at("issue"));
    const auto& action=cmd.at("action").get_ref<const std::string&>();
    auto result=audit(g,item);
    G::need(selected<result.at("issues").size(),"Défaut introuvable. Actualiser le contrôle.");
    const auto& row=result.at("issues").at(selected);
    G::need(!row.value("assembly",false),"Raccord de référence. Utiliser Topologie pour le modifier.");
    auto kind=row.at("kind").get<std::string>();
    const bool outline=kind=="loop" || kind=="missing";
    const bool crossing=kind=="overlap" || kind=="crossing";
    auto ids=row.at("faces").get<std::vector<unsigned>>();
    Report ops=Report::array();
    if (action=="protect" || action=="release") {
        G::need(outline,"Choisir une ouverture ou une face manquante.");
        for (auto e:links(row)) if (g.protectedEdges.contains(e)!=(action=="protect"))
            ops.push_back({{"op",action=="protect"?"protect_edge":"release_edge"},{"vertices",{e.first,e.second}}});
        G::need(!ops.empty(),"Ce contour a déjà cet état.");
    } else if (action=="seal") {
        G::need(outline && !row.value("protected",false),"Contour volontaire ou incompatible avec la fermeture.");
        if (kind=="missing") {
            auto& f=g.faces.at(ids.front());
            ops.push_back({{"op","add_face"},{"part",item.at("parts").at(f.slot)},{"vertices",f.vertices}});
        } else ops=cap(g,item,row);
        auto future=g;
        future.apply(ops,item.at("parts"));future.mesh.check(item);
        // Compare new triangles to the retained skin. Restoring an original
        // face can recover its original joints, but a new cap may not overlap.
        auto moves=g.mesh.read(item);
        for (auto i=g.faces.size();i<future.faces.size();++i)
            G::need(!coversRim(g,moves,future.faces[i].vertices),"Une ouverture protégée occupe ce contour.");
        for (auto hit:WalkIntegrity::crossings(geometry(future,moves))) {
            auto a=future.faceIds[hit.a],b=future.faceIds[hit.b];
            if (a<g.faces.size() && b<g.faces.size()) continue;
            auto unchanged=[&](unsigned i) {
                const auto& f=future.faces[i];
                auto vertices=f.vertices;
                return std::is_permutation(vertices.begin(),vertices.end(),g.faces[f.sample].vertices.begin()) &&
                       std::ranges::none_of(vertices,[&](auto k){return moves.contains(k);});
            };
            const bool original=kind=="missing" && unchanged(a) && unchanged(b);
            G::need(original,"Fermeture refusée. La nouvelle surface recoupe une autre face.");
        }
    } else if (action=="relax") {
        G::need(crossing,"Choisir deux faces qui se croisent.");
        auto initial=g.mesh.read(item);
        std::set<unsigned> affected;
        for (auto i:ids) for (auto k:g.faces[i].vertices)
            if (initial.contains(k) && !protectedPoint(g,k)) affected.insert(k);
        G::need(!affected.empty(),"Aucun décalage modifiable. Choisir la face à retirer ou corriger les sommets.");
        auto prior=conflicts(g,initial);
        for (int step=7;step>=0;--step) {
            Report list=Report::array();
            for (auto k:affected) list.push_back({{"vertex",k},{"delta",WalkSculpt::triple(initial.at(k)*(step/8.))}});
            auto test=item;
            test["sculpt"]=g.mesh.update(test,list);
            try {g.mesh.check(test);} catch (const cymcp::Error&) {continue;}
            auto now=conflicts(g,g.mesh.read(test));
            if (!now.contains(G::edge(ids[0],ids[1])) && std::includes(prior.begin(),prior.end(),now.begin(),now.end()))
                return {{"sculpt",list}};
        }
        throw cymcp::Error("InvalidRepair","Aucune réduction sûre. Corriger les sommets manuellement.");
    } else {
        G::need(cmd.contains("face"),"Choisir la face à corriger.");
        auto id=g.face(cmd.at("face"));
        G::need(std::ranges::find(ids,id)!=ids.end(),"La face ne fait pas partie du défaut.");
        auto f=g.faces.at(id);
        for (auto p:f.vertices) G::need(!protectedPoint(g,p),"Cette face touche une ouverture protégée.");
        ops.push_back({{"op","delete_face"},{"face",id}});
        if (action=="reverse") {
            G::need(kind=="winding","Choisir un défaut d’orientation.");
            std::swap(f.vertices[1],f.vertices[2]);
            ops.push_back({{"op","add_face"},{"part",item.at("parts").at(f.slot)},{"vertices",f.vertices}});
            auto future=g;future.apply(ops,item.at("parts"));
            G::need(audit(future,item).at("summary").at("winding")<result.at("summary").at("winding"),
                    "Cette inversion ne réduit pas les défauts d’orientation.");
        } else G::need(action=="discard" && (crossing || kind=="degenerate" || kind=="non_manifold"),
                       "Cette correction ne convient pas au défaut.");
    }
    return {{"topology",std::move(ops)}};
}
} // namespace hullCheck

WalkIntegrity::Json WalkIntegrity::inspect(const WalkTopology& g,const Json& item) {return hullCheck::audit(g,item);}
WalkIntegrity::Json WalkIntegrity::correction(const WalkTopology& g,const Json& item,const Json& request) {
    return hullCheck::fix(g,item,request);
}
