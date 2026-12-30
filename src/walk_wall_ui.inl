// SPDX-License-Identifier: GPL-3.0-or-later
// Inside contour_panel. Reuse its projection, level, floor and route.
const auto& env=*b.envelope;
std::optional<XY> jointFocus;
auto change=[&](Json delta) {
    delta["id"]=s.selection;
    edit=std::move(delta); wall_edit=true;
};
auto axisPoint=[&](const Json& v,int index) {
    if (v.at("kind")=="hull") return XY(v.at("x").get<double>(),v.at("y").get<double>());
    return layout->panelPoint(v,WalkEnvelope::point(v,index?"b":"a"));
};
auto midpoint=[&](const Json& v) {return (axisPoint(v,0)+axisPoint(v,1))*.5;};
auto eligible=[&](const Json& v) {
    return s.hull?v.at("kind")=="hull":v.contains("level") && v.at("level")==key;
};
auto select=[&](const std::string& id) {
    if (s.selection!=id) s.sculpture={};
    s.selection=id;s.aperture=s.handle=0;s.moving=false;edit_error.clear();
};
auto closest=[&] {
    double best=1.e20;
    std::string found;
    env.each([&](auto& id,auto& v){
        if (!eligible(v)) return;
        auto d=glm::distance(midpoint(v),s.center)+(s.hull?std::abs(v.at("z").template get<double>()-z):0.);
        if (d<best) {best=d;found=id;}
    });
    select(found);
};
if ((!env.edits.contains(s.selection) && !env.source->contains(s.selection)) || !eligible(env.get(s.selection))) closest();
if (over && ImGui::IsMouseClicked(0)) {
    auto at=world(io.MousePos);
    double best=12.;
    std::string found;
    env.each([&](const std::string& id,const Json& v){
        if (!eligible(v)) return;
        auto a=axisPoint(v,0),d=axisPoint(v,1)-a;
        double t=s.hull?0.:std::clamp(glm::dot(at-a,d)/glm::dot(d,d),0.,1.);
        double gap=glm::distance(at,a+d*t)*s.scale;
        if (gap<best) {found=id;best=gap;}
    });
    if (!found.empty()) {
        select(found);
        const auto& v=env.get(found);
        s.handle=glm::distance(at,axisPoint(v,1))<glm::distance(at,axisPoint(v,0));
        s.drag=axisPoint(v,s.handle);
        s.moving=glm::distance(s.drag,at)*s.scale<12.;
    }
}
if (s.moving && !s.selection.empty()) {
    if (ImGui::IsMouseDragging(0,2)) s.drag=cursor;
    if (!ImGui::IsMouseDown(0)) {
        auto& v=env.get(s.selection);
        if (glm::distance(axisPoint(v,s.handle),s.drag)>.001) {
            if (s.hull) change({{"x",s.drag.x},{"y",s.drag.y}});
            else {
                auto p=layout->panelPoint(v,s.drag,true);
                change({{s.handle?"b":"a",{p.x,p.y}}});
            }
        }
        s.moving=false;
    }
}
auto drawPiece=[&](const std::string& id,const Json& v) {
    const bool active=id==s.selection;
    const auto tone=!v.value("visible",true)?IM_COL32(160,155,158,150):active?amber:white;
    auto tip=[&](int i){return active && s.moving && s.handle==i?s.drag:axisPoint(v,i);};
    auto a=tip(0);
    if (v.at("kind")=="hull") {
        if (!active && std::abs(v.at("z").get<double>()-z)>10.) return;
        auto q=screen(a);
        float r=active?7.f:4.f;
        paint->AddQuadFilled({q.x,q.y-r},{q.x+r,q.y},{q.x,q.y+r},{q.x-r,q.y},tone);
        if (active) label(paint,q.x+11,q.y-10,v.at("name").get<std::string>(),amber,16,true);
        return;
    }
    auto c=tip(1);
    auto weight=std::clamp(float(v.at("thickness").get<double>()*s.scale),2.f,16.f);
    WalkProfile curve(v);
    auto pathPoint=[&](double t) {
        auto p=a+(c-a)*t;
        if (curve.active() && glm::distance(a,c)>.01)
            p+=glm::normalize(XY(a.y-c.y,c.x-a.x))*curve.offset(t,0);
        return p;
    };
    auto last=pathPoint(0.);
    for (auto k:curve.spine) {
        auto next=pathPoint(k.x);
        if (next!=last) paint->AddLine(screen(last),screen(next),tone,weight);
        last=next;
    }
    if (last!=pathPoint(1.)) paint->AddLine(screen(last),screen(pathPoint(1.)),tone,weight);
    if (active) for (auto pt:{a,c}) {
        paint->AddCircleFilled(screen(pt),7,amber);paint->AddCircleFilled(screen(pt),3,card);
    }
    if (glm::distance(a,c)>.1) for (auto& door:v.at("openings")) {
        auto t=door.at("at").get<double>(),r=.5*door.at("width").get<double>()/glm::distance(a,c);
        bool open=door.at("open").get<bool>() && door.at("sill")<=.285 && door.at("height")>=1.98;
        paint->AddLine(screen(pathPoint(t-r)),screen(pathPoint(t+r)),card,weight+1);
        paint->AddLine(screen(pathPoint(t-r)),screen(pathPoint(t+r)),open?teal:IM_COL32(250,113,80,255),3.f);
    }
};
if (s.hull && env.seal) {
    const auto& nodes=seal_nodes();
    double best=1.e20;
    const auto gaps=env.skin_status().at("missing");
    if (env.fine()) {
        const auto scan=structure_report().at("seal");
        for (auto& gap:scan.at("fine_gaps")) {
            auto& at=gap.at("point");
            auto p=screen(XY(at[0].get<double>(),at[1].get<double>()));
            paint->AddCircle(p,10,IM_COL32(255,103,71,255),24,2.5f);
            paint->AddCircleFilled(p,3,IM_COL32(255,103,71,255));
            char msg[100];
            const auto amount=liningDimension(gap.at("width_mm").get<double>());
            if (amount.decimals(2)>18)
                std::snprintf(msg,sizeof(msg),"%.8g m    /    Z %.2f m",gap.at("width_mm").get<double>()*.001,at[2].get<double>());
            else std::snprintf(msg,sizeof(msg),"%.*f %s    /    Z %.2f m",amount.decimals(2),amount.value,amount.unit,at[2].get<double>());
            if (p.x>=corner.x && p.x<=end.x && p.y>=corner.y && p.y<=end.y) {
                float tx=p.x+180.f>end.x?p.x-171.f:p.x+15.f;
                label(paint,tx,std::clamp(p.y-10.f,corner.y+2.f,end.y-21.f),msg,IM_COL32(255,146,97,255),16,true);
            }
        }
    }
    for (auto& f:env.seal->at("faces")) {
        const auto& id=f[0].get_ref<const std::string&>();
        auto& panelItem=env.get(id);
        bool reserved=panelItem.at("lining")=="open";
        bool damaged=!reserved && (panelItem.at("lining")=="missing" || !panelItem.at("visible").get<bool>());
        auto tone=damaged?IM_COL32(255,98,72,255):reserved?IM_COL32(84,193,248,255):
            id==s.selection?amber:IM_COL32(73,186,173,170);
        glm::dvec3 p[3];
        for (int j=0;j<3;++j) p[j]=nodes.at(f[j+1].get<unsigned>());
        if (damaged) {
            double d=std::abs(p[0].z-z-1.);
            if (d<best && !gaps.empty() && id==gaps.front().get_ref<const std::string&>()) {
                jointFocus=XY((p[0]+p[1]+p[2])/3.);best=d;
            }
            paint->AddTriangleFilled(screen(XY(p[0])),screen(XY(p[1])),screen(XY(p[2])),IM_COL32(252,87,64,55));
        }
        XY hit[2];
        int n=0;
        for (int j=0;j<3;++j) {
            auto a=p[j],c=p[(j+1)%3];
            if ((a.z>z+1)!=(c.z>z+1)) hit[n++]=XY(a+(c-a)*((z+1-a.z)/(c.z-a.z)));
        }
        if (n==2) paint->AddLine(screen(hit[0]),screen(hit[1]),tone,damaged?5.f:2.5f);
    }
}
env.each([&](const std::string& id,const Json& v){
    if (id!=s.selection && v.contains("level") && v.at("level")==key) drawPiece(id,v);
    if (id!=s.selection && s.hull && v.at("kind")=="hull") drawPiece(id,v);
});
if (!s.selection.empty()) drawPiece(s.selection,env.get(s.selection));
#include "walk_micro_detail.inl"
paint->AddLine({corner.x+20,end.y-22},{corner.x+20+float(step*s.scale),end.y-22},white,2);
label(paint,corner.x+28+float(step*s.scale),end.y-32,std::to_string(int(step))+" m",white,14);
paint->PopClipRect();
if (over) ImGui::TextColored(dim,"X   %.2f m     Y   %.2f m      /     Pas   0,25 m",cursor.x,cursor.y);
else ImGui::TextColored(dim,"%s",s.hull && env.seal?"Coupe des joints à 1 m    /    Rouge   Joint absent    /    Bleu   Passage réservé":s.hull?"Losanges   Points de montage   /   Or   Module actif":
    "Or   Sélection      Vert   Ouverture      Rouge   Fermeture ou allège      Blanc   Autres parois");
ImGui::End();
begin("##wall-tools",width-right-14,right);
ImGui::PushStyleVar(ImGuiStyleVar_FramePadding,{8,4});
const float full=ImGui::GetContentRegionAvail().x,half=(full-8)*.5f,third=(full-16)/3;
ImGui::PushFont(cyui::boldFont(),22); ImGui::TextUnformatted("Enveloppe"); ImGui::PopFont();
ImGui::SameLine(right-133);
bool leave=button("Visite   F8",106,false,30);
auto switchTab=[&](bool hull){s.hull=hull;s.filter[0]=0;closest();};
if (button("Parois",half,!s.hull,30)) switchTab(false);
ImGui::SameLine(); if (button("Coque",half,s.hull,30)) switchTab(true);
auto title=[&](const std::string& id){return b.items.at(id).at("name").get<std::string>()+"    /    "+level(b.z(id));};
std::string choice;
ImGui::SetNextItemWidth(-1);
if (ImGui::BeginCombo("##niveau",title(key).c_str())) {
    for (auto& [id,v]:b.items.items()) if (v.at("type")=="level" &&
        ImGui::Selectable((title(id)+"##"+id).c_str(),key==id)) choice=id;
    ImGui::EndCombo();
}
auto centerOn=[&](const Json& v) {
    s.center=midpoint(v);
    s.scale=std::min(area.x/40.,.74*area.y/std::max(1.,glm::distance(axisPoint(v,0),axisPoint(v,1))));
};
auto describe=[&](const std::string& id){return id+"   /   "+env.get(id).at("name").get<std::string>();};
ImGui::SetNextItemWidth(-1);
if (ImGui::BeginCombo("##pieces",s.selection.empty()?"Aucune paroi":describe(s.selection).c_str(),ImGuiComboFlags_HeightLarge)) {
    ImGui::SetNextItemWidth(-1);
    ImGui::InputTextWithHint("##find","Nom ou identifiant",s.filter,sizeof(s.filter));
    auto term=fold(s.filter);
    env.each([&](const std::string& id,const Json& v){
        if (eligible(v) && (term.empty() || fold(describe(id)).find(term)!=std::string::npos) &&
            ImGui::Selectable(describe(id).c_str(),s.selection==id)) {select(id);centerOn(v);}
    });
    ImGui::EndCombo();
}
if (button("Niveau",third,false,28)) {
    XY a=ring[0],c=a;
    for (auto& r:shape.rings) for (auto p:r) {a=glm::min(a,p);c=glm::max(c,p);}
    fit(a,c);
}
ImGui::SameLine();if (button("Sélection",third,false,28) && !s.selection.empty()) centerOn(env.get(s.selection));
ImGui::SameLine();if (button("Visiteur",third,false,28)) {s.center=here.xy;s.scale=area.x/54.;}
if (!s.hull) {
    auto create=[&](bool facade) {
        XY a,c;
        if (facade) {
            a=ring[s.vertex]; c=ring[(s.vertex+1)%ring.size()];
        } else {
            auto pos=glm::round((s.center+XY(std::cos(yaw),std::sin(yaw))*10.)/5.)*5.;
            a=pos-XY(0,6);c=pos+XY(0,6);
        }
        int n=1;
        std::string id;
        do id=std::string(facade?"facade.":"wall.")+std::to_string(n++);
        while (env.source->contains(id) || env.edits.contains(id));
        select(id);
        Json d={{"kind",facade?"facade":"wall"},{"level",key},{"name",facade?"Façade":"Cloison"},
                {"a",{a.x,a.y}},{"b",{c.x,c.y}},{"height",facade?5.8:3.6},{"thickness",facade?.45:.25}};
        if (!facade) d["openings"]=Json::array({{{"at",.5},{"width",2.4},{"height",2.7},{"sill",0.},{"open",true}}});
        change(d);
        centerOn(d);
    };
    bool add=button("+ Cloison",half,true,30);
    ImGui::SameLine();bool skin=button("+ Façade",half,false,30);
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Remplace le bord choisi sous F7 dans une bande de 3 m.");
    if (add || skin) create(skin);
}
if (!s.selection.empty() && (env.edits.contains(s.selection) || env.source->contains(s.selection))) {
    const auto& v=env.get(s.selection);
    bool visible=v.value("visible",true),follow=v.value("follow",true);
    if (ImGui::Checkbox("Visible",&visible)) change({{"visible",visible}});
    ImGui::SameLine(); if (ImGui::Checkbox("Suivre le plancher",&follow)) change({{"follow",follow}});
    auto field=[&](const char* text,double value,auto apply) {
        ImGui::AlignTextToFramePadding(); ImGui::TextUnformatted(text); ImGui::SameLine(0,6);
        ImGui::SetNextItemWidth(half-ImGui::CalcTextSize(text).x-6);
        double n=value;
        if (ImGui::InputDouble((std::string("##")+text).c_str(),&n,0,0,"%.3f",ImGuiInputTextFlags_EnterReturnsTrue)
            && std::abs(n-value)>1e-7) apply(n);
    };
    auto prop=[&](const char* text,const char* k) {
        field(text,v.at(k).get<double>(),[&](double n){change({{k,n}});});
    };
    if (s.hull) {
        ImGui::TextColored(bright,"%zu pièce(s)   /   Pivot en mètres",v.at("parts").size());
        prop("X","x");ImGui::SameLine();prop("Y","y");
        prop("Z","z");ImGui::SameLine();prop("Angle °","yaw");
        ImGui::TextColored(dim,"Échelle locale");
        prop("Long.","sx");ImGui::SameLine();prop("Larg.","sy");
        prop("Haut.","sz");
    } else {
        const double len=glm::distance(WalkEnvelope::point(v,"a"),WalkEnvelope::point(v,"b"));
        ImGui::TextColored(bright,"%s    /    %.2f m",v.at("kind")=="wall"?"Paroi":"Façade",len);
        auto point=[&](const char* title,const char* k,int i) {
            auto pos=axisPoint(v,k[0]=='b');
            field(title,pos[i],[&](double n){
                pos[i]=n;auto q=layout->panelPoint(v,pos,true);change({{k,{q.x,q.y}}});
            });
        };
        point("A X","a",0);ImGui::SameLine();point("A Y","a",1);
        point("B X","b",0);ImGui::SameLine();point("B Y","b",1);
        prop("Haut.","height");ImGui::SameLine();prop("Ép.","thickness");
    }
    if (!s.hull || env.profiles) {
        const double len=s.hull?WalkProfile::extent(v,v.at("frame").at("axis").get<int>()):
            glm::distance(WalkEnvelope::point(v,"a"),WalkEnvelope::point(v,"b"));
        const double rise=s.hull?WalkProfile::extent(v,2):v.at("height").get<double>();
        ImGui::Separator();
        auto holes=v.at("openings");
        s.aperture=std::clamp(s.aperture,0,std::max(0,int(holes.size())-1));
        ImGui::BeginDisabled(holes.empty());
        ImGui::SetNextItemWidth(half);
        auto aperture=[](int i){return "Baie "+std::to_string(i+1);};
        if (ImGui::BeginCombo("##ouverture",holes.empty()?"Pleine":aperture(s.aperture).c_str())) {
            for (int i=0;i<int(holes.size());++i)
                if (ImGui::Selectable(aperture(i).c_str(),i==s.aperture)) s.aperture=i;
            ImGui::EndCombo();
        }
        ImGui::EndDisabled();
        ImGui::SameLine();
        if (button("+ Ouverture",half,true,28)) {
            std::vector<std::pair<double,double>> used;
            for (auto& hole:holes) {
                double d=hole.at("at").get<double>()*len,r=hole.at("width").get<double>()*.5;
                used.emplace_back(d-r,d+r);
            }
            used.emplace_back(len,len);
            std::ranges::sort(used);
            double best=0,center=0,last=0;
            for (auto [a,c]:used) {
                if (a-last>best) {best=a-last;center=(a+last)*.5;}
                last=c;
            }
            if (best<.41 || rise<.3) edit_error="Espace insuffisant pour une autre baie.";
            else {
                s.aperture=int(holes.size());
                holes.push_back({{"at",center/len},{"width",std::min(2.4,best-.11)},
                    {"height",std::min(2.7,rise)},{"sill",0.},{"open",true}});
                change({{"openings",holes}});
            }
        }
        if (!holes.empty()) {
            auto& current=holes.at(s.aperture);
            auto parameter=[&](const char* text,const char* k,double factor=1) {
                field(text,current.at(k).get<double>()*factor,[&](double n){
                    current[k]=n/factor;change({{"openings",holes}});
                });
            };
            parameter("Centre %","at",100); ImGui::SameLine(); parameter("Largeur","width");
            parameter("Hauteur","height");ImGui::SameLine();parameter("Allège","sill");
            bool open=current.value("open",true);
            if (ImGui::Checkbox("Ouverte",&open)) {current["open"]=open;change({{"openings",holes}});}
            ImGui::SameLine(half+ImGui::GetStyle().WindowPadding.x+8);
            if (button("Retirer la baie",half,false,28)) {holes.erase(s.aperture);change({{"openings",holes}});}
        }
    }
    ImGui::Separator();
    if (button("Annuler",third,false,28)) history=-1;
    ImGui::SameLine(); if (button("Rétablir",third,false,28)) history=1;
    ImGui::SameLine();
    bool original=env.source->contains(s.selection);
    if (button(original?"Origine":"Supprimer",third,false,28)) change({{original?"reset":"remove",true}});
    if (env.profiles && button("Forme libre et profil",full,true,32)) {
        s.shaping=true;s.sculptDrag=false;s.curve=0;s.knot=1;edit_error.clear();
    }
    if (env.models && s.hull && button("Sculpter les sommets",full,false,32)) {
        s.sculpture={}; s.sculpture.show=true;
        if (v.at("frame").at("axis")==1) s.sculpture.azimuth+=glm::radians(90.);
        if (!v.at("sculpt").empty()) s.sculpture.vertex=v.at("sculpt").front().at("vertex").get<int>();
        edit_error.clear();
    }
    if (env.topology && s.hull && button("Modifier la topologie",full,true,32)) {
        s.sculpture={};s.sculpture.show=true;s.sculpture.mode=3;
        if (v.at("frame").at("axis")==1) s.sculpture.azimuth+=glm::radians(90.);
        edit_error.clear();
    }
    if (env.integrity && s.hull && button("Étanchéité et intersections",full,false,32)) {
        s.sculpture={};s.sculpture.show=true;s.sculpture.mode=4;
        if (v.at("frame").at("axis")==1) s.sculpture.azimuth+=glm::radians(90.);
        edit_error.clear();
    }
    if (env.seal && s.hull) {
        auto state=env.skin_status();
        auto& gaps=state.at("missing");
        auto jointLabel="Joints de coque    /    "+std::to_string(gaps.size());
        if (button(jointLabel.c_str(),env.fine()?half:full,!gaps.empty(),30)) ImGui::OpenPopup("Joints de coque");
        if (ImGui::BeginPopup("Joints de coque")) {
            ImGui::TextColored(bright,"Étanchéité globale");
            ImGui::Text("%d modules reliés    /    %d entrées libres",state.at("modules").get<int>(),state.at("ports").get<int>());
            ImGui::Text("%d panneaux réservés au passage",int(state.at("protected").size()));
            ImGui::Separator();
            if (!gaps.empty() && button("Localiser une fuite",full,true,30)) {
                select(gaps.front().get<std::string>());centerOn(env.get(s.selection));
                if (jointFocus) {s.center=*jointFocus;s.scale=area.x/120.;}
                ImGui::CloseCurrentPopup();
            }
            ImGui::TextUnformatted(describe(s.selection).c_str());
            auto& current=env.get(s.selection);
            if (current.contains("lining")) {
                auto action=[&](const char* title,const char* mode) {
                    if (button(title,full,false,30)) {
                        Json d={{"lining",mode}};
                        if (std::string_view(mode)=="sealed") d["visible"]=true;
                        change(d);ImGui::CloseCurrentPopup();
                    }
                };
                if (current.at("lining")=="open") {
                    ImGui::TextColored(gold,"Passage volontaire");
                    action("Libérer et refermer","sealed");
                } else {
                    if (current.at("lining")=="missing" || !current.at("visible").get<bool>()) action("Réparer le joint","sealed");
                    else action("Retirer le panneau","missing");
                    action("Réserver un passage","open");
                }
            } else ImGui::TextColored(dim,"Aucun joint sur cette pièce.");
            ImGui::EndPopup();
        }
        if (env.fine()) {
#include "walk_micro_ui.inl"
        }
    }
}
if (!edit_error.empty()) {ImGui::PushStyleColor(ImGuiCol_Text,gold); ImGui::TextWrapped("%s",edit_error.c_str()); ImGui::PopStyleColor();}
else ImGui::TextColored(dim,"Entrée   Valider     Ctrl+S   Enregistrer");
ImGui::Checkbox("Afficher les passages libres",&s.access);
if (isolated) ImGui::TextColored(gold,"%d palier(s) indisponible(s)",isolated);
if (target>=0) {
    ImGui::TextColored(gold,"%s    /    %.2f m",places[target].name.c_str(),meters);
    if (blocked) ImGui::TextColored(gold,"Trajet interrompu");
}
ImGui::PopStyleVar();ImGui::End();
if (!choice.empty()) {s={};s.level=structure_key=choice;s.walls=true;structure_name[0]=0;edit_error.clear();}
if (leave) {s={};building_panel=false;}
