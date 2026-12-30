// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "walk_outline.hpp"
#include "walk_profile.hpp"
#include "walk_integrity.hpp"
#include <memory>
#include <set>
#include <string>

namespace meshshade {
// A correspondence between two outlines. A new hole is not a displacement
// of a neighbouring ring. Unchanged vertices remain exact anchor points.
struct BorderShift {
    using P=glm::dvec2;
    using Json=cymcp::Json;
    struct Span { P a,b,c,d; };
    std::vector<Span> spans;
    BorderShift(const Json& old,const Json& now) {
        FloorOutline from(old),to(now);
        for (std::size_t n=0;n<from.rings.size();++n) {
            auto& r=from.rings[n];
            if (std::ranges::find(to.rings,r)!=to.rings.end() || n>=to.rings.size()) continue;
            auto& dest=to.rings[n];
            if (std::ranges::find(from.rings,dest)!=from.rings.end()) continue;
            std::vector<P> target;
            for (std::size_t i=0;i<r.size();++i) {
                if (r.size()==dest.size()) {target.push_back(dest[i]);continue;}
                auto best=r[i];
                double distance=1.e10;
                auto a=dest.back();
                for (auto b:dest) {
                    const auto u=b-a;
                    auto q=a+u*std::clamp(glm::dot(u,r[i]-a)/glm::dot(u,u),0.,1.);
                    double d=glm::distance(q,r[i]);
                    if (d<distance) {distance=d;best=q;}
                    a=b;
                }
                target.push_back(best);
            }
            for (std::size_t i=0;i<r.size();++i) {
                const auto j=(i+1)%r.size();
                if (glm::distance(r[i],target[i])+glm::distance(r[j],target[j])>1.e-6)
                    spans.push_back({r[i],r[j],target[i],target[j]});
            }
        }
    }
    P offset(P p,double radius) const {
        P change(0);
        for (auto& s:spans) {
            auto v=s.b-s.a;
            const auto t=std::clamp(glm::dot(v,p-s.a)/glm::dot(v,v),0.,1.);
            auto d=glm::distance(p,s.a+v*t);
            if (d<=radius) {radius=d;change=(s.c-s.a)*(1-t)+(s.d-s.b)*t;}
        }
        return change;
    }
};

struct WalkEnvelope {
    using Json=cymcp::Json;
    using P=glm::dvec2;
    std::shared_ptr<const Json> source;
    bool profiles=false;
    std::shared_ptr<const WalkSculptLibrary> models;
    bool topology=false,integrity=false;
    std::shared_ptr<const Json> connections;
    std::shared_ptr<const Json> seal;
    bool fine() const {return seal && seal->value("fine",false);}
    bool micrometres() const {return seal && seal->value("micrometres",false);}
    bool nanometres() const {return seal && seal->value("nanometres",false);}
    bool picometres() const {return seal && seal->value("picometres",false);}
    bool femtometres() const {return seal && seal->value("femtometres",false);}
    bool attometres() const {return seal && seal->value("attometres",false);}
    bool zeptometres() const {return seal && seal->value("zeptometres",false);}
    bool yoctometres() const {return seal && seal->value("yoctometres",false);}
    bool rontometres() const {return seal && seal->value("rontometres",false);}
    bool quectometres() const {return seal && seal->value("quectometres",false);}
    bool subquectometres() const {return seal && seal->value("subquectometres",false);}
    // Offset counts are expressed in the project's step. Validate the pair
    // (format, step) so that opening a project can never rescale a slit.
    bool explicit_step() const {return seal && seal->contains("cut_step_m");}
    double minimum_cut() const {
        if (explicit_step()) return seal->at("cut_step_m").get<double>();
        return subquectometres()?1.e-33:quectometres()?1.e-30:rontometres()?1.e-27:yoctometres()?1.e-24:zeptometres()?1.e-21:
               attometres()?1.e-18:femtometres()?1.e-15:
               picometres()?1.e-12:nanometres()?1.e-9:micrometres()?1.e-6:.001;
    }
    // A cut may carry one signed integer displacement, at most one micron.
    struct OffsetUnit {
        const char* key;
        const char* symbol;
        long long perMicron;
        double minimum;
        unsigned powerPerMicron=0; // 10^powerPerMicron for limits beyond int64
        static std::string digits(const Json& value) {
            return value.is_string()?value.get<std::string>():value.dump();
        }
        bool accepts(const Json& value) const {
            if (perMicron) return value.is_number_integer() && value>=-perMicron && value<=perMicron;
            // Small offsets may use a JSON integer. Larger ones must be
            // supplied as strings, never through an intermediate float.
            if (value.is_number_integer()) return true;
            if (!value.is_string()) return false;
            const auto& text=value.get_ref<const std::string&>();
            if (text=="0") return true;
            if (text.empty() || text.size()>powerPerMicron+2) return false;
            const auto first=text[0]=='-'?1u:0u;
            if (first==text.size() || text[first]=='0' ||
                text.find_first_not_of("0123456789",first)!=std::string::npos) return false;
            const auto digitsCount=text.size()-first;
            return digitsCount<=powerPerMicron ||
                   (digitsCount==powerPerMicron+1 && text[first]=='1' &&
                    text.find_first_not_of('0',first+1)==std::string::npos);
        }
    };
    static constexpr OffsetUnit offsets[]={
        {"offset_subqm","qm",0,1.e-33,27},
        {"offset_qm","qm",0,1.e-30,24},
        {"offset_rm","rm",0,1.e-27,21},
        {"offset_ym","ym",1000000000000000000LL,1.e-24,0},
        {"offset_zm","zm",1000000000000000LL,1.e-21,0},
        {"offset_am","am",1000000000000LL,1.e-18,0},
        {"offset_fm","fm",1000000000LL,1.e-15,0}
    };
    // Keep file version, validation, geometric tolerance and UI conversions together.
    struct StepScale {
        int format;
        OffsetUnit offset;
        double tolerance,perMetre,areaScale;
    };
    static constexpr StepScale scales[]={
        {37,{"offset_steps","qm",0,1.e-36,30},1.e-38,1.e36,1.e72},
        {38,{"offset_steps","qm",0,1.e-39,33},1.e-41,1.e39,1.e78},
        {39,{"offset_steps","qm",0,1.e-42,36},1.e-44,1.e42,1.e84},
        {40,{"offset_steps","qm",0,1.e-45,39},1.e-47,1.e45,1.e90},
        {41,{"offset_steps","qm",0,1.e-48,42},1.e-50,1.e48,1.e96},
        {42,{"offset_steps","qm",0,1.e-51,45},1.e-53,1.e51,1.e102},
        {43,{"offset_steps","qm",0,1.e-54,48},1.e-56,1.e54,1.e108},
        {44,{"offset_steps","qm",0,1.e-57,51},1.e-59,1.e57,1.e114},
        {45,{"offset_steps","qm",0,1.e-60,54},1.e-62,1.e60,1.e120},
        {46,{"offset_steps","qm",0,1.e-63,57},1.e-65,1.e63,1.e126},
        {47,{"offset_steps","qm",0,1.e-66,60},1.e-68,1.e66,1.e132},
        {48,{"offset_steps","qm",0,1.e-69,63},1.e-71,1.e69,1.e138},
        {49,{"offset_steps","qm",0,1.e-72,66},1.e-74,1.e72,1.e144},
        {50,{"offset_steps","qm",0,1.e-75,69},1.e-77,1.e75,1.e150},
        {51,{"offset_steps","qm",0,1.e-78,72},1.e-80,1.e78,1.e156}
    };
    static constexpr const StepScale& latest_scale() {return scales[std::size(scales)-1];}
    const StepScale& step_scale() const {
        const double step=minimum_cut();
        for (auto& scale:scales) if (step==scale.offset.minimum) return scale;
        throw cymcp::Error("InvalidWall","Pas de découpe incompatible avec le doublage.");
    }
    int step_format() const {return step_scale().format;}
    const OffsetUnit* offset_unit(const Json& cut) const {
        if (cut.contains("offset_steps")) return explicit_step()?&step_scale().offset:&scales[0].offset;
        for (auto& unit:offsets) if (cut.contains(unit.key)) return &unit;
        return nullptr;
    }
    Json skin_status() const {
        Json missing=Json::array(),open=Json::array();
        unsigned modules=0;
        for (auto& [id,ref]:source->items()) if (ref.contains("lining")) {
            ++modules;
            const auto& item=get(id);
            if (item.at("lining")=="open") open.push_back(id);
            else if (item.at("lining")=="missing" || !item.at("visible").get<bool>()) missing.push_back(id);
        }
        return {{"modules",modules},{"missing",missing},{"protected",open},{"ports",seal->at("ports").size()}};
    }
    std::map<std::string,std::shared_ptr<const WalkTopology>> modifiedMeshes;
    Json edits=Json::object();
    static void need(bool ok,const char* why) {
        if (!ok) throw cymcp::Error("InvalidWall",why);
    }
    static double num(const Json& v,const char* key,double low,double high) {
        need(v.contains(key) && v.at(key).is_number(),"Dimension de paroi manquante.");
        double n=v.at(key).get<double>();
        need(std::isfinite(n) && n>=low && n<=high,"Dimension de paroi hors limites.");
        return n;
    }
    static P point(const Json& item,const char* key) {
        auto& p=item.at(key);
        need(p.is_array() && p.size()==2 && p.at(0).is_number() && p.at(1).is_number(),"Deux coordonnées attendues.");
        return {p.at(0).get<double>(),p.at(1).get<double>()};
    }
    const Json& get(const std::string& id) const {return edits.contains(id)?edits.at(id):source->at(id);}
    const WalkSculpt& mesh(const std::string& id,const Json& v) const {
        if (auto it=modifiedMeshes.find(id);it!=modifiedMeshes.end()) return it->second->mesh;
        return models->get(v);
    }
    std::shared_ptr<const WalkTopology> graph(const std::string& id) const {
        need(topology && source->contains(id),"Projet ou module sans topologie éditable.");
        if (auto it=modifiedMeshes.find(id);it!=modifiedMeshes.end()) return it->second;
        return std::make_shared<WalkTopology>(models->get(get(id)));
    }
    void reshape(const std::string& id,Json& v,const Json& commands) {
        need(topology && source->contains(id) && v.at("kind")=="hull" && commands.is_array(),
             "Sélectionner un module de coque avec topologie.");
        const auto& base=models->get(v);
        auto moves=mesh(id,v).read(v);
        if (commands.empty()) {
            std::erase_if(moves,[&](auto& it){return it.first>=base.points.size();});
            v.erase("topology");
            modifiedMeshes.erase(id);
        } else {
            auto prior=modifiedMeshes.find(id);
            auto next=prior==modifiedMeshes.end()?std::make_shared<WalkTopology>(base):
                std::make_shared<WalkTopology>(*prior->second);
            auto& log=v["topology"];
            if (log.is_null()) log=Json::array();
            need(log.size()+commands.size()<=WalkTopology::maxOps,"Limite des opérations de topologie atteinte.");
            next->apply(commands,v.at("parts"),&moves);
            need(integrity || next->protectedEdges.empty(),"Version incompatible avec les ouvertures protégées.");
            log.insert(log.end(),commands.begin(),commands.end());
            modifiedMeshes[id]=std::move(next);
        }
        v["sculpt"]=Json::array();
        for (auto& [k,d]:moves) v["sculpt"].push_back({{"vertex",k},{"delta",WalkSculpt::triple(d)}});
    }
    template<class Fn> void each(Fn fn) const {
        for (auto& [id,v]:source->items()) fn(id,edits.contains(id)?edits.at(id):v);
        for (auto& [id,v]:edits.items()) if (!source->contains(id)) fn(id,v);
    }
    void check(const std::string& id,const Json& v,const Json& items,const Json& bounds) const {
        need(!id.empty() && id.size()<=80 && v.at("name").is_string() && !v.at("name").get_ref<const std::string&>().empty()
             && v.at("name").get_ref<const std::string&>().size()<=160 && v.at("visible").is_boolean() &&
             v.at("follow").is_boolean(),"Paroi non valide.");
        const bool imported=source->contains(id);
        if (imported) for (auto key:{"kind","parts","part","faces","owner","level","frame","model"}) {
            auto& ref=source->at(id);
            need(ref.contains(key)==v.contains(key) && (!ref.contains(key) || v.at(key)==ref.at(key)),"Référence de paroi incompatible.");
        }
        need(v.contains("lining")==bool(seal && imported && source->at(id).contains("lining")),"Liaison de coque absente.");
        need(v.contains("lining_cuts")==bool(fine() && v.contains("lining")),"Découpe du doublage incompatible.");
        if (v.contains("lining_cuts")) {
            const auto& cuts=v.at("lining_cuts");
            need(cuts.is_array() && cuts.size()<=16,"Au plus 16 découpes par panneau.");
            for (auto& cut:cuts) {
                const auto* unit=offset_unit(cut);
                need(cut.is_object() && cut.size()==(unit?8:7) && cut.at("protected").is_boolean(),
                     "Découpe invalide ou plusieurs décalages simultanés.");
                if (unit) {
                    const auto& delta=cut.at(unit->key);
                    need(minimum_cut()<=unit->minimum && unit->accepts(delta),
                         "Décalage hors format ou hors limites (±1 µm).");
                }
                const auto& f=cut.at("face");
                const auto& faces=seal->at("faces");
                need(f.is_number_integer() && f>=0 && f<faces.size() && faces.at(f.get<unsigned>())[0]==id,
                     "Choisir une face du panneau sélectionné.");
                need(num(cut,"u",0,1)+num(cut,"v",0,1)<=1.000000001,"Point hors de la face.");
                double w=num(cut,"width",minimum_cut(),4),h=num(cut,"height",minimum_cut(),4);
                need(std::min(w,h)<1,"La petite dimension doit rester inférieure à un mètre.");
                num(cut,"angle",-360,360);
            }
        }
        if (v.contains("lining"))
            need(v.at("lining")=="sealed" || v.at("lining")=="missing" || v.at("lining")=="open","État du joint invalide.");
        if (profiles) {
            need(v.contains("spine") && v.contains("profile"),"Référence de profil absente.");
            (void)WalkProfile{v};
        } else need(!v.contains("spine") && !v.contains("profile") && !v.contains("frame"),"Version de coque incompatible.");
        if (models && v.at("kind")=="hull") {
            need(v.contains("topology")==modifiedMeshes.contains(id),"Graphe de coque incompatible.");
            mesh(id,v).check(v);
        }
        else need(!v.contains("model") && !v.contains("sculpt"),"Sculpture réservée à la coque.");
        if (v.at("kind")=="hull") {
            need(imported && v.at("parts").is_array() && !v.at("parts").empty(),"Module de coque inconnu.");
            for (auto& p:v.at("parts")) need(p.is_number_unsigned() && p<32768,"Pièce de coque incompatible.");
            for (auto k:{"x","y","z","yaw"}) num(v,k,-10000,10000);
            for (auto k:{"sx","sy","sz"}) num(v,k,.1,6);
            if (profiles) {
                const auto& frame=v.at("frame");
                need(frame.at("deck").is_string() && items.contains(frame.at("deck").get<std::string>()) &&
                     items.at(frame.at("deck").get<std::string>()).at("type")=="level" &&
                     frame.at("axis").is_number_integer() && (frame.at("axis")==0 || frame.at("axis")==1) &&
                     frame.at("lo").size()==3 && frame.at("hi").size()==3,"Repère de coque invalide.");
                int axis=frame.at("axis").get<int>();
                for (int j=0;j<3;++j) {
                    for (auto k:{"lo","hi"}) need(frame.at(k).at(j).is_number() &&
                        std::abs(frame.at(k).at(j).get<double>())<=10000,"Limite du module invalide.");
                    need(WalkProfile::extent(v,j)>=((j==axis || j==2) ? .00001 : 0.),"Module sans étendue.");
                }
                check_openings(v,WalkProfile::extent(v,axis),WalkProfile::extent(v,2));
            }
            return;
        }
        need(v.at("kind")=="wall" || v.at("kind")=="facade","Type de paroi inconnu.");
        auto level=v.at("level").get<std::string>();
        need(items.contains(level) && items.at(level).at("type")=="level","Niveau de paroi absent.");
        if (imported) {
            need(v.at("part").is_number_unsigned() && v.at("part")<32768 && v.at("faces").is_array() &&
                 !v.at("faces").empty() && v.at("owner").is_string(),"Panneau inconnu.");
            for (auto& index:v.at("faces")) need(index.is_number_unsigned() && index<8000000,"Panneau incompatible.");
        } else need(!v.contains("faces") && !v.contains("part") && !v.contains("owner"),"Liaison de paroi invalide.");
        const auto a=point(v,"a"),b=point(v,"b");
        for (auto p:{a,b}) need(std::isfinite(p.x+p.y) && p.x>=bounds[0] && p.y>=bounds[1] &&
            p.x<bounds[2] && p.y<bounds[3],"Paroi hors du plan.");
        const double length=glm::distance(a,b);
        need(length>=.5,"La paroi doit mesurer au moins 50 cm.");
        const auto height=num(v,"height",.4,32);
        num(v,"thickness",.06,5);
        check_openings(v,length,height);
    }
    static void check_openings(const Json& v,double length,double height) {
        auto& holes=v.at("openings");
        need(holes.is_array() && holes.size()<=24,"Trop d'ouvertures sur la même paroi.");
        std::vector<std::pair<double,double>> spans;
        for (auto& hole:holes) {
            const double w=num(hole,"width",.3,60),h=num(hole,"height",.3,32);
            const double center=num(hole,"at",0,1)*length,sill=num(hole,"sill",0,32);
            need(center-w*.5>=.04999 && center+w*.5<=length-.04999 && sill+h<=height+.00001 &&
                 hole.at("open").is_boolean(),"Ouverture hors de la paroi.");
            for (auto [x,y]:spans) need(center+w*.5<=x-.04999 || center-w*.5>=y+.04999,"Les ouvertures se chevauchent.");
            spans.emplace_back(center-w*.5,center+w*.5);
        }
    }
    WalkEnvelope(const Json& data,const Json& items,const Json& bounds):
        source(std::make_shared<const Json>(data.at("source"))),profiles(data.value("profiles",false)),edits(data.at("edits")) {
        need(source->is_object() && source->size()<=16000 && edits.is_object() && edits.size()<=16000,"Catalogue de parois invalide.");
        if (data.contains("models")) {
            need(profiles,"Profils de référence absents.");
            models=std::make_shared<const WalkSculptLibrary>(data.at("models"));
        }
        topology=data.value("topology",false);
        integrity=data.value("integrity",false);
        need(!integrity || topology,"Topologie requise pour le contrôle de coque.");
        need(!topology || models,"Bibliothèque de topologie absente.");
        if (data.contains("connections")) {
            need(integrity && data.at("connections").is_object(),"Registre d’assemblage incompatible.");
            connections=std::make_shared<const Json>(data.at("connections"));
            for (auto& [left,list]:connections->items()) {
                need(source->contains(left) && source->at(left).at("kind")=="hull" && list.is_object(),
                     "Origine de raccord inconnue.");
                for (auto& [right,num]:list.items())
                    need(left<right && source->contains(right) && source->at(right).at("kind")=="hull" &&
                        num.is_number_unsigned() && num>0,"Raccord entre modules invalide.");
            }
        }
        if (data.contains("seal")) {
            need(bool(connections),"Registre requis pour les joints de coque.");
            WalkIntegrity::validate_skin(data.at("seal"),*source);
            seal=std::make_shared<const Json>(data.at("seal"));
            need(!explicit_step() || (subquectometres() && seal->at("cut_step_m").is_number()),
                 "Pas de découpe incompatible avec le doublage.");
            if (explicit_step()) step_scale();
            need(!attometres() || femtometres(),"Le contrôle attométrique nécessite le doublage femtométrique.");
            need(!zeptometres() || attometres(),"Le contrôle zeptométrique nécessite le doublage attométrique.");
            need(!yoctometres() || zeptometres(),"Le contrôle yoctométrique nécessite le doublage zeptométrique.");
            need(!rontometres() || yoctometres(),"Le contrôle rontométrique nécessite le doublage yoctométrique.");
            need(!subquectometres() || quectometres(),"Le contrôle sous le quectomètre nécessite le doublage quectométrique.");
            need(!quectometres() || rontometres(),"Le contrôle quectométrique nécessite le doublage rontométrique.");
            need(!femtometres() || picometres(),"Le contrôle femtométrique nécessite le doublage picométrique.");
            need(!picometres() || nanometres(),"Le contrôle picométrique nécessite le doublage nanométrique.");
            need(!nanometres() || micrometres(),"Le contrôle nanométrique nécessite le doublage en double précision.");
            need(!micrometres() || fine(),"Le contrôle micrométrique nécessite les panneaux éditables.");
        }
        if (models) for (auto& [_,model]:models->meshes)
            need(bool(connections)==bool(model.assembly),"Assemblage sans registre compatible.");
        for (auto& [id,v]:source->items()) {
            need(!v.contains("topology"),"La topologie de référence doit rester intacte.");
            check(id,v,items,bounds);
            need(!v.contains("sculpt") || v.at("sculpt").empty(),"La référence doit rester intacte.");
        }
        for (auto& [id,v]:edits.items()) {
            if (v.contains("topology")) {
                need(topology && source->contains(id) && v.at("kind")=="hull" && !v.at("topology").empty(),
                     "Topologie de coque invalide.");
                auto next=std::make_shared<WalkTopology>(models->get(source->at(id)));
                next->apply(v.at("topology"),source->at(id).at("parts"));
                need(integrity || next->protectedEdges.empty(),"Version incompatible avec les ouvertures protégées.");
                modifiedMeshes[id]=std::move(next);
            }
            check(id,v,items,bounds);
        }
    }
    void put(const std::string& id,const Json& v) {
        if (source->contains(id) && source->at(id)==v) edits.erase(id);
        else edits[id]=v;
    }
    // Move supports attached to a changed edge without changing the fractional
    // positions of their openings. Unattached panels are clipped at render time.
    void follow(const Json& old,const Json& items,const Json& bounds) {
        std::vector<std::string> gone;
        for (auto& [id,v]:edits.items()) if (v.contains("level") && !items.contains(v.at("level").get<std::string>())) gone.push_back(id);
        for (auto& id:gone) edits.erase(id);
        for (auto& [level,item]:items.items()) {
            if (profiles && !item.contains("contours") && item.at("type")=="level" && old.contains(level) &&
                old.at(level)!=item && old.at(level).contains("width")) {
                // F6 rectangular extensions have their own rotated local frame.
                // Retain normalized placement when that deck is moved or resized.
                const auto& prior=old.at(level);
                auto center=[](const Json& d){return P(d.value("x",0.),d.value("y",0.));};
                auto rotate=[](P q,double degrees) {
                    double angle=glm::radians(degrees);
                    return q*std::cos(angle)+P(-q.y,q.x)*std::sin(angle);
                };
                const P scale(item.value("width",1.)/prior.value("width",1.),item.value("depth",1.)/prior.value("depth",1.));
                for (auto& [id,v]:edits.items()) if (v.contains("level") && v.at("level")==level && v.value("follow",false)) {
                    for (auto key:{"a","b"}) {
                        auto q=rotate(point(v,key)-center(prior),-prior.value("yaw",0.))*scale;
                        q=center(item)+rotate(q,item.value("yaw",0.));
                        v[key]={q.x,q.y};
                    }
                    check(id,v,items,bounds);
                }
            }
            if (!item.contains("contours") || item.at("contours")==old.at(level).at("contours")) continue;
            BorderShift shift(old.at(level).at("contours"),item.at("contours"));
            if (shift.spans.empty()) continue;
            Json updates=Json::object();
            each([&](auto& id,auto& panel) {
                if (!panel.contains("level") || panel.at("level")!=level || !panel.value("follow",false)) return;
                Json next=panel;
                for (auto k:{"a","b"}) {
                    const auto p=point(panel,k),q=p+shift.offset(p,.55);
                    if (glm::distance(p,q)>.00001) {
                        auto xy=q;
                        if (source->contains(id) && glm::distance(q,point(source->at(id),k))<.001) xy=point(source->at(id),k);
                        next[k]={xy.x,xy.y};
                    }
                }
                if (next!=panel) {check(id,next,items,bounds);updates[id]=std::move(next);}
            });
            for (auto& [id,v]:updates.items()) put(id,v);
        }
    }
    void apply(const Json& changes,const Json& items,const Json& bounds) {
        for (auto patch:changes) {
            auto id=patch.at("id").get<std::string>();
            const bool known=edits.contains(id) || source->contains(id);
            if (patch.contains("repair")) {
                need(integrity && known && patch.size()==2,"Appliquer la correction seule sur un module contrôlé.");
                patch=WalkIntegrity::correction(*graph(id),get(id),patch.at("repair"));
                patch["id"]=id;
            }
            if (patch.value("reset",false) || patch.value("remove",false)) {
                need(known && !(source->contains(id) && patch.value("remove",false)),"Masquer une pièce d'origine.");
                modifiedMeshes.erase(id);edits.erase(id);continue;
            }
            Json v=known?get(id):Json{{"kind",patch.value("kind","wall")},{"name",id},{"level",""},
                {"a",{0.,0.}},{"b",{0.,0.}},{"height",3.6},{"thickness",.25},{"visible",true},{"follow",true},{"openings",Json::array()}};
            if (profiles && !known) {v["spine"]=Json::array();v["profile"]=Json::array();}
            if (patch.contains("topology")) reshape(id,v,patch.at("topology"));
            for (auto& [k,val]:patch.items()) {
                if (k=="id" || k=="reset" || k=="remove" || k=="topology") continue;
                need(v.contains(k) && (k!="kind" || val==v.at(k)) && k!="parts" && k!="faces" && k!="owner" && k!="part" && k!="frame",
                     "Réglage incompatible avec la sélection.");
                need(k!="model","La référence de maillage est immuable.");
                if (k=="sculpt") {
                    need(models && v.at("kind")=="hull","Aucun sommet éditable.");
                    v[k]=mesh(id,v).update(v,val);
                } else v[k]=val;
            }
            check(id,v,items,bounds);put(id,v);
        }
    }
};
} // namespace meshshade
