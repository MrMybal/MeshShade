// SPDX-License-Identifier: GPL-3.0-or-later
// Included by walk_ui.cpp. Keep the drag preview private until button release.
void Walk::contour_panel(float width,float height) {
    using Json=cymcp::Json;
    auto& b=*layout->building;
    auto& s=outline;
    const auto key=s.level;
    const auto& item=b.items.at(key);
    Json rectangle;
    if (!item.contains("contours")) {
        double angle=glm::radians(item.at("yaw").get<double>());
        XY axis(std::cos(angle),std::sin(angle)),center(item.at("x").get<double>(),item.at("y").get<double>());
        Json corners=Json::array();
        for (double i:{-1.,1.}) for (double j:{-1.,1.}) {
            auto q=center+axis*(i*.5*item.at("width").get<double>())+XY(-axis.y,axis.x)*(i*j*.5*item.at("depth").get<double>());
            corners.push_back({q.x,q.y});
        }
        rectangle=Json::array({corners});
    }
    const auto& data=rectangle.is_null()?item.at("contours"):rectangle;
    const auto& sourceData=rectangle.is_null()?b.source.at(key).at("contours"):rectangle;
    const double z=b.z(key);
    FloorOutline shape(data),reference(sourceData);
    const float right=std::min(400.f,width*.42f),w=width-right-42,h=height-32;
    const auto dim=ImGui::ColorConvertU32ToFloat4(muted);
    const auto bright=ImGui::ColorConvertU32ToFloat4(teal);
    const auto gold=ImGui::ColorConvertU32ToFloat4(amber);
    auto& io=ImGui::GetIO();
    auto begin=[&](const char* title,float x,float size) {
        ImGui::SetNextWindowPos({x,16}); ImGui::SetNextWindowSize({size,h});
        ImGui::Begin(title,nullptr,ImGuiWindowFlags_NoTitleBar|ImGuiWindowFlags_NoResize|
                     ImGuiWindowFlags_NoMove|ImGuiWindowFlags_NoSavedSettings|ImGuiWindowFlags_NoCollapse);
    };
    if (s.sculpture.show && s.walls && s.hull && b.envelope && b.envelope->models &&
        b.envelope->source->contains(s.selection)) {
#include "walk_sculpt_ui.inl"
        return;
    }
    s.sculpture.show=false;
    if (s.shaping && s.walls && b.envelope && b.envelope->profiles &&
        (b.envelope->edits.contains(s.selection) || b.envelope->source->contains(s.selection))) {
#include "walk_profile_ui.inl"
        return;
    }
    s.shaping=false;
    auto commit=[&](const Json& contours) {
        try {
            FloorOutline(contours).validate(b.bounds);
            edit_error.clear();
            if (data!=contours) edit=Json::array({{{"id",key},{"contours",contours}}});
            return true;
        } catch (const cymcp::Error& e) { edit_error=e.what(); return false; }
    };
    if (s.scale==0) {
        double nearest=1.e30;
        for (int n=0;n<int(shape.rings.size());++n) {
            const auto& polygon=shape.rings[n];
            if (FloorOutline::inside(polygon,here.xy)) { s.ring=n; break; }
            for (auto v:polygon) if (double d=glm::distance(v,here.xy);d<nearest) {nearest=d;s.ring=n;}
        }
    }
    s.ring=std::clamp(s.ring,0,int(shape.rings.size())-1);
    auto bounds=[](const auto& polygon) {
        auto a=polygon.front(),b=a;
        for (auto p:polygon) { a=glm::min(a,p); b=glm::max(b,p); }
        return std::pair{a,b};
    };
    begin("##deck-canvas",14,w);
    ImGui::PushFont(cyui::boldFont(),22);
    ImGui::TextUnformatted(s.walls?"Parois et coque":"Contours des planchers");
    ImGui::PopFont();
    ImGui::SameLine();
    ImGui::TextColored(bright,"   %s    /    %s",item.at("name").get_ref<const std::string&>().c_str(),level(z).c_str());
    ImGui::TextColored(dim,"%s",s.walls?"Molette   Zoom      Clic droit   Déplacer le plan      Clic   Sélectionner      Glisser une poignée" :
        "Molette   Zoom      Clic droit   Déplacer le plan      Glisser un sommet pour le déplacer");
    const auto corner=ImGui::GetCursorScreenPos();
    ImVec2 area{ImGui::GetContentRegionAvail().x,std::max(155.f,ImGui::GetContentRegionAvail().y-34)};
    auto paint=ImGui::GetWindowDrawList();
    const auto end=ImVec2(corner.x+area.x,corner.y+area.y);
    const ImVec2 middle{corner.x+area.x*.5f,corner.y+area.y*.5f};
    const auto fit=[&](XY lo,XY hi) {
        s.scale=std::clamp(.83*std::min(area.x/(hi.x-lo.x),area.y/(hi.y-lo.y)),.12,80.);
        s.center=(lo+hi)*.5;
    };
    auto focus=[&] {auto [a,c]=bounds(shape.rings[s.ring]); fit(a,c);};
    if (s.scale==0 && s.walls && z==here.z) {s.center=here.xy;s.scale=area.x/54.;}
    if (s.scale==0) focus();
    auto screen=[&](XY p) {return ImVec2(middle.x+float((p.x-s.center.x)*s.scale),middle.y-float((p.y-s.center.y)*s.scale));};
    auto world=[&](ImVec2 p) {return s.center+XY(p.x-middle.x,middle.y-p.y)/s.scale;};
    auto snap=[](XY p) {return glm::round(p*4.)*.25;};
    ImGui::InvisibleButton("##map",area);
    const bool over=ImGui::IsItemHovered();
    if (over && io.MouseWheel) {
        const auto anchor=world(io.MousePos);
        s.scale=std::clamp(s.scale*std::pow(1.25,io.MouseWheel),.12,80.);
        s.center+=anchor-world(io.MousePos);
    }
    if (over && ImGui::IsMouseDragging(1)) s.center+=XY(-io.MouseDelta.x,io.MouseDelta.y)/s.scale;
    XY cursor=snap(world(io.MousePos));
    if (!s.walls && over && ImGui::IsMouseClicked(0)) {
        if (s.drawing) {
            if (s.points.empty() || s.points.back()!=cursor) s.points.push_back(cursor);
        } else {
            double best=12.;
            bool pickVertex=false;
            for (int i=0;i<int(shape.rings.size());++i) {
                auto& polygon=shape.rings[i];
                auto a=polygon.back();
                for (int j=0;j<int(polygon.size());++j) {
                    auto v=polygon[j],d=v-a;
                    auto at=world(io.MousePos);
                    auto dist=glm::distance(at,v)*s.scale;
                    auto t=std::clamp(glm::dot(d,at-a)/glm::dot(d,d),0.,1.);
                    auto edgeDistance=glm::distance(at,a+d*t)*s.scale;
                    if (dist<10 && (!pickVertex || dist<best)) {
                        s.ring=i; s.vertex=j; best=dist; pickVertex=true; s.drag=v;
                    } else if (!pickVertex && edgeDistance<best) {
                        s.ring=i; s.vertex=(j+int(polygon.size())-1)%int(polygon.size()); best=edgeDistance;
                    }
                    a=v;
                }
            }
            s.moving=pickVertex;
        }
    }
    auto& ring=shape.rings[s.ring];
    s.vertex=std::clamp(s.vertex,0,int(ring.size())-1);
    if (s.moving && !s.walls) {
        if (ImGui::IsMouseDragging(0,2)) s.drag=cursor;
        ring[s.vertex]=s.drag;
        if (!ImGui::IsMouseDown(0)) { s.moving=false; commit(shape.json()); }
    }
    paint->AddRectFilled(corner,end,IM_COL32(10,25,34,255),8);
    paint->PushClipRect(corner,end,true);
    const auto lo=world({corner.x,end.y}),hi=world({end.x,corner.y});
    const double step=s.scale>33?1:s.scale>7?5:s.scale>2?20:s.scale>.6?50:200;
    for (double x=std::ceil(lo.x/step)*step;x<hi.x;x+=step)
        paint->AddLine(screen({x,lo.y}),screen({x,hi.y}),x==0?edge:IM_COL32(28,48,57,255));
    for (double y=std::ceil(lo.y/step)*step;y<hi.y;y+=step)
        paint->AddLine(screen({lo.x,y}),screen({hi.x,y}),y==0?edge:IM_COL32(28,48,57,255));
    // Even-odd fill also displays concave contours and holes in the preview.
    std::vector<float> spans;
    for (float y=corner.y;y<end.y;y+=2) {
        spans.clear();
        double v=world({0,y}).y;
        for (auto& polygon:shape.rings) {
            auto a=polygon.back();
            for (auto c:polygon) {
                if ((a.y>v)!=(c.y>v)) spans.push_back(screen({a.x+(c.x-a.x)*(v-a.y)/(c.y-a.y),v}).x);
                a=c;
            }
        }
        std::ranges::sort(spans);
        for (std::size_t j=1;j<spans.size();j+=2)
            paint->AddRectFilled({spans[j-1],y},{spans[j],y+2},IM_COL32(37,114,118,135));
    }
    auto trace=[&](const auto& polygon,ImU32 tone,float weight){
        auto a=polygon.back();
        for (auto p:polygon) {paint->AddLine(screen(a),screen(p),tone,weight); a=p;}
    };
    // Overlay the actual pedestrian occupancy, including furniture and sealed
    // landings. Sample in screen space so zooming out does not expand the draw list.
    if (s.access) {
        const auto& mask=map.levels.at(z);
        const int stride=std::max(2,int(std::ceil(area.x/600.f)));
        for (float y=corner.y;y<end.y;y+=stride) {
            const int j=int(std::floor((world({0,y}).y+map.origin.y)*map.scale+.5));
            if (j<0 || j>=map.h) continue;
            float startX=-1;
            for (float x=corner.x;x<end.x+stride;x+=stride) {
                const int i=int(std::floor((world({x,0}).x+map.origin.x)*map.scale+.5));
                const int k=j*map.w+i;
                const bool open=x<end.x && i>=0 && i<map.w && (mask[k/8]&(1<<(k%8)));
                if (open && startX<0) startX=x;
                if (!open && startX>=0) {
                    paint->AddRectFilled({startX,y},{x,y+stride},IM_COL32(92,203,183,68));
                    startX=-1;
                }
            }
        }
    }
    for (auto& r:reference.rings) trace(r,IM_COL32(171,197,205,150),1);
    for (auto& r:shape.rings) trace(r,&r==&ring?teal:IM_COL32(96,174,181,255),&r==&ring?2.5f:1.5f);
    for (auto& p:places) if (p.at.z==z && p.active)
        paint->AddCircleFilled(screen(p.at.xy),2.6f,muted);
    int isolated=0;
    for (auto& lift:lifts) for (auto& p:lift.stops) if (p.z==z) {
        auto q=screen(p.xy);
        bool enabled=lift.serves(z) && map.open(map.cell(p.xy),z);
        if (!enabled) ++isolated;
        auto tone=enabled?teal:amber;
        paint->AddRectFilled({q.x-6,q.y-6},{q.x+6,q.y+6},card,2);
        paint->AddRect({q.x-6,q.y-6},{q.x+6,q.y+6},tone,2.f,2.f);
        if (s.scale>1.3) label(paint,q.x+10,q.y-10,lift.name,tone,15,true);
    }
    if (z==here.z) {
        XY a=here.xy;
        for (auto p:path) { paint->AddLine(screen(a),screen(p),amber,2.5f); a=p; }
        auto p=screen(here.xy);
        paint->AddCircleFilled(p,7,white);
        paint->AddCircleFilled(p,4,IM_COL32(27,52,63,255));
    }
    if (s.walls) {
#include "walk_wall_ui.inl"
        return;
    }
    for (int j=0;j<int(ring.size());++j) {
        auto p=screen(ring[j]);
        const bool active=j==s.vertex;
        paint->AddCircleFilled(p,active?8.f:5.f,active?amber:teal);
        paint->AddCircleFilled(p,active?4.f:2.6f,card);
    }
    if (s.drawing) for (std::size_t j=0;j<s.points.size();++j) {
        auto p=screen(s.points[j]); paint->AddCircleFilled(p,5,amber);
        if (j) paint->AddLine(screen(s.points[j-1]),p,amber,2);
        if (j+1==s.points.size() && over) paint->AddLine(p,screen(cursor),amber,2);
    }
    const float m=float(step*s.scale);
    paint->AddLine({corner.x+20,end.y-22},{corner.x+20+m,end.y-22},white,2);
    label(paint,corner.x+28+m,end.y-32,std::to_string(int(step))+" m",white,14);
    paint->PopClipRect();
    if (over) ImGui::TextColored(dim,"X   %.2f m     Y   %.2f m     /     Pas  0,25 m",cursor.x,cursor.y);
    else ImGui::TextColored(dim,"Carrés   Paliers      Points   Destinations      Blanc   Visiteur");
    ImGui::End();
    begin("##deck-tools",width-right-14,right);
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding,{8,5});
    const auto full=ImGui::GetContentRegionAvail().x,half=(full-8)*.5f,third=(full-16)/3;
    ImGui::PushFont(cyui::boldFont(),22); ImGui::TextUnformatted("Emprise"); ImGui::PopFont();
    ImGui::SameLine(right-133);
    bool leave=button("Visite   F7",106,false,30);
    ImGui::SetNextItemWidth(-1);
    std::string choice;
    auto title=[&](const std::string& id) {
        return b.items.at(id).at("name").get<std::string>()+"    /    "+level(b.z(id));
    };
    if (ImGui::BeginCombo("##pont",title(key).c_str())) {
        for (auto& [id,v]:b.items.items()) if (v.contains("contours") &&
            ImGui::Selectable((title(id)+"##"+id).c_str(),key==id)) choice=id;
        ImGui::EndCombo();
    }
    if (button("Tout le niveau",half,false,30)) {
        XY a=ring[0],c=a;
        for (auto& r:shape.rings) for (auto p:r) { a=glm::min(a,p); c=glm::max(c,p); }
        fit(a,c);
    }
    ImGui::SameLine();
    if (button("Près de moi",half,false,30)) {s.center=here.xy;s.scale=area.x/54.;}
    ImGui::Separator();
    int next=s.ring;
    auto nameOf=[&](int n) {
        auto& r=shape.rings[n];
        return "Contour "+std::to_string(n+1)+"    /    "+std::to_string(r.size())+" sommets";
    };
    ImGui::SetNextItemWidth(-1);
    if (ImGui::BeginCombo("##ring",nameOf(s.ring).c_str())) {
        for (int i=0;i<int(shape.rings.size());++i) if (ImGui::Selectable(nameOf(i).c_str(),s.ring==i)) next=i;
        ImGui::EndCombo();
    }
    auto [a,c]=bounds(ring);
    ImGui::TextColored(bright,"%.2f m²    /    %zu contours",std::abs(FloorOutline::area(ring)),shape.rings.size());
    auto field=[&](const char* text,double value,auto apply) {
        ImGui::AlignTextToFramePadding(); ImGui::TextUnformatted(text); ImGui::SameLine(0,6);
        ImGui::SetNextItemWidth(half-ImGui::CalcTextSize(text).x-6);
        double n=value;
        if (ImGui::InputDouble((std::string("##")+text).c_str(),&n,0,0,"%.3f",ImGuiInputTextFlags_EnterReturnsTrue)
            && std::abs(n-value)>1e-7) apply(n);
    };
    ImGui::BeginDisabled(s.drawing);
    auto resize=[&](int axis,double v,bool move) {
        if (!move && v<.1) { edit_error="Dimension trop petite."; return; }
        auto copy=shape;
        for (auto& p:copy.rings[s.ring])
            p[axis]=move?p[axis]+v-a[axis]:a[axis]+(p[axis]-a[axis])*v/(c[axis]-a[axis]);
        commit(copy.json());
    };
    field("X min",a.x,[&](double v){resize(0,v,true);}); ImGui::SameLine();
    field("Y min",a.y,[&](double v){resize(1,v,true);});
    field("Largeur",c.x-a.x,[&](double v){resize(0,v,false);}); ImGui::SameLine();
    field("Profondeur",c.y-a.y,[&](double v){resize(1,v,false);});
    ImGui::Separator();
    if (button("<",50,false,29)) s.vertex=(s.vertex+int(ring.size())-1)%int(ring.size());
    ImGui::SameLine(); if (button(">",50,false,29)) s.vertex=(s.vertex+1)%int(ring.size());
    ImGui::SameLine(); ImGui::TextColored(gold,"Sommet  %d / %zu",s.vertex+1,ring.size());
    field("X",ring[s.vertex].x,[&](double v){ring[s.vertex].x=v;commit(shape.json());}); ImGui::SameLine();
    field("Y",ring[s.vertex].y,[&](double v){ring[s.vertex].y=v;commit(shape.json());});
    if (button("+ Insérer après",half,false,30)) {
        auto copy=shape; auto& r=copy.rings[s.ring];
        const XY p=.5*(ring[s.vertex]+ring[(s.vertex+1)%ring.size()]);
        r.insert(r.begin()+s.vertex+1,p);
        if (commit(copy.json())) ++s.vertex;
    }
    ImGui::SameLine();
    if (button("Retirer le sommet",half,false,30)) {
        auto copy=shape; auto& r=copy.rings[s.ring]; r.erase(r.begin()+s.vertex);
        if (commit(copy.json())) s.vertex=0;
    }
    ImGui::EndDisabled();
    ImGui::Separator();
    auto addRing=[&](std::vector<XY> polygon) {
        auto copy=shape; copy.rings.push_back(std::move(polygon));
        if (commit(copy.json())) {
            s.points.clear(); s.drawing=false; next=int(shape.rings.size());
            auto [lower,upper]=bounds(copy.rings.back());
            s.center=(lower+upper)*.5;
            s.scale=std::min(area.x/40.,.75*std::min(area.x/(upper.x-lower.x),area.y/(upper.y-lower.y)));
        }
    };
    if (!s.drawing) {
        if (button("Tracer un contour",half,true,32)) { s.drawing=true;s.points.clear(); }
        ImGui::SameLine();
        if (button("Vide devant moi",half,false,32)) {
            const XY p=glm::round((here.xy+XY(std::cos(yaw),std::sin(yaw))*10.)/5.)*5.;
            if (shape.contains(p)) addRing({p+XY(-3,-2),p+XY(3,-2),p+XY(3,2),p+XY(-3,2)});
            else edit_error="Le centre doit être sur le plancher.";
        }
        if (button("Cadrer le contour",half,false,30)) focus();
        ImGui::SameLine();
        if (button("Supprimer le contour",half,false,30)) {
            auto copy=shape; copy.rings.erase(copy.rings.begin()+s.ring);
            if (commit(copy.json())) { next=0; s.vertex=0; }
        }
        ImGui::TextColored(dim,"À l’intérieur, un tracé crée un vide.");
        ImGui::TextColored(dim,"À l’extérieur, il ajoute une dalle.");
    } else {
        if (button("Fermer le tracé",half,true,32)) addRing(s.points);
        ImGui::SameLine();
        if (button("Abandonner",half,false,32)) {s.drawing=false;s.points.clear();}
        if (button("Retirer le dernier point",full,false,30) && !s.points.empty()) s.points.pop_back();
        ImGui::TextColored(gold,"%zu points    /    Cliquer dans le plan",s.points.size());
    }
    ImGui::Separator();
    if (button("Annuler",third,false,30)) history=-1;
    ImGui::SameLine(); if (button("Rétablir",third,false,30)) history=1;
    ImGui::SameLine(); if (button("Origine",third,false,30) && commit(sourceData)) { next=0; s.vertex=0; }
    if (!edit_error.empty()) { ImGui::PushStyleColor(ImGuiCol_Text,gold); ImGui::TextWrapped("%s",edit_error.c_str()); ImGui::PopStyleColor(); }
    else if (isolated) ImGui::TextColored(gold,"%d palier(s) indisponible(s)",isolated);
    else ImGui::TextColored(dim,"Entrée   Valider     Ctrl+S   Enregistrer");
    auto stats=structure_report();
    for (auto& delta:stats.at("contours")) if (delta.at("level")==key)
        ImGui::TextColored(bright,"Ajout   %.2f m²     Retrait   %.2f m²",delta.at("added_m2").get<double>(),delta.at("removed_m2").get<double>());
    ImGui::Separator();
    ImGui::Checkbox("Afficher les passages libres",&s.access);
    if (s.access) ImGui::TextColored(dim,"Turquoise clair   Sol praticable");
    if (target>=0) {
        ImGui::TextColored(gold,"%s",places[target].name.c_str());
        if (blocked) ImGui::TextColored(gold,"Trajet interrompu");
        else if (leg.lift>=0) ImGui::TextColored(dim,"%s    /    %.2f m",lifts[leg.lift].name.c_str(),meters);
        else ImGui::TextColored(dim,"Trajet à pied    /    %.2f m",meters);
    }
    ImGui::PopStyleVar(); ImGui::End();
    if (next!=s.ring) {
        s.ring=next; s.vertex=0;
        if (next<int(shape.rings.size())) focus();
    }
    if (!choice.empty()) {s={};s.level=structure_key=choice;structure_name[0]=0;edit_error.clear();}
    if (leave) {s={};building_panel=false;}
}
