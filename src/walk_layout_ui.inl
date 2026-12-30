// SPDX-License-Identifier: GPL-3.0-or-later
// Included by walk_ui.cpp inside namespace meshshade.
void Walk::layout_panel(float width,float height) {
    using cymcp::Json;
    const auto& base=*layout->catalogue;
    const char* type[]={"furniture","interior","lift","sign"};
    const char* labels[]={"Mobilier","Intérieurs","Ascenseurs","Panneaux"};
    auto& io=ImGui::GetIO();
    const float w=std::min(width-24,456.f), h=std::min(height-42,742.f);
    auto select=[&](const std::string& id) {
        chosen=id;
        auto& kind=base.at(id).at("kind");
        for (int i=0;i<4;++i) if (kind==type[i]) category=i;
        query[0]=0;
        edit_error.clear();
    };
    if (ImGui::IsMouseClicked(0) && !ImGui::IsWindowHovered(ImGuiHoveredFlags_AnyWindow) &&
        io.MousePos.x<width-w-20) {
        auto id=pick(2.*io.MousePos.x/width-1.,1.-2.*io.MousePos.y/height,width/height);
        if (!id.empty()) select(id);
    }
    if (nearby_items.empty()) {
        for (auto& [id,ref]:base.items()) {
            const auto v=layout->view(id);
            const auto d=XY(v.at("x").get<double>(),v.at("y").get<double>())-here.xy;
            auto dz=std::abs(v.at("z").get<double>()-here.z);
            if (v.contains("stops")) for (auto& z:v.at("stops")) dz=std::min(dz,std::abs(z.get<double>()-here.z));
            nearby_items.emplace_back(std::hypot(glm::length(d),dz),id);
        }
        std::ranges::sort(nearby_items);
    }
    ImGui::SetNextWindowPos({width-w-20,20});
    ImGui::SetNextWindowSize({w,h});
    ImGui::Begin("##walk-layout",nullptr,ImGuiWindowFlags_NoTitleBar|ImGuiWindowFlags_NoResize|
                 ImGuiWindowFlags_NoMove|ImGuiWindowFlags_NoSavedSettings|ImGuiWindowFlags_NoCollapse);
    ImGui::PushFont(cyui::boldFont(),22);
    ImGui::TextUnformatted("Aménagement");
    ImGui::PopFont();
    ImGui::SameLine(w-121);
    if (button("Fermer   F5",99,false,30)) furnishing=false;
    const auto tint=ImGui::ColorConvertU32ToFloat4(teal);
    const auto dim=ImGui::ColorConvertU32ToFloat4(muted);
    ImGui::TextColored(dim,"Cliquer sur un élément de la vue ou le choisir ici");
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding,{5,6});
    for (int i=0;i<4;++i) {
        if (i) ImGui::SameLine();
        if (button(labels[i],(w-55)*.25f,category==i,32) && i!=category) {
            category=i; chosen.clear(); query[0]=0;
        }
    }
    ImGui::SetNextItemWidth(-1);
    const bool filtered=ImGui::InputTextWithHint("##layout-search","Filtrer par nom, secteur ou identifiant",query,sizeof(query));
    const auto pattern=fold(query);
    auto title=[](const Json& ref) {
        auto text=ref.at("name").get<std::string>();
        if (ref.contains("zone")) text+="   /   "+ref.at("zone").get<std::string>();
        return text;
    };
    std::vector<std::pair<double,const std::string*>> hits;
    for (auto& [distance,id]:nearby_items) {
        const auto& ref=base.at(id);
        if (ref.at("kind")!=type[category]) continue;
        if (!pattern.empty() && fold(title(ref)+" "+id).find(pattern)==std::string::npos) continue;
        hits.emplace_back(distance,&id);
    }
    if (hits.empty()) chosen.clear();
    else if (chosen.empty() || (filtered && !pattern.empty())) chosen=*hits.front().second;
    ImGui::TextColored(dim,"%d éléments    /    Du plus proche au plus éloigné",int(hits.size()));
    ImGui::BeginChild("##walk-placements",{0,std::clamp(h-577.f,82.f,156.f)});
    if (filtered || ImGui::IsWindowAppearing()) ImGui::SetScrollY(0);
    ImGuiListClipper clip;
    clip.Begin(int(hits.size()),29.f);
    while (clip.Step()) for (int row=clip.DisplayStart;row<clip.DisplayEnd;++row) {
        const auto& [dist,key]=hits[row];
        const auto& id=*key;
        auto ref=layout->view(id);
        auto p=ImGui::GetCursorScreenPos();
        auto space=ImGui::GetContentRegionAvail().x;
        ImGui::PushID(id.c_str());
        if (ImGui::Selectable("##choose",id==chosen,0,{0,21})) chosen=id;
        auto* draw=ImGui::GetWindowDrawList();
        draw->PushClipRect(p,{p.x+space-70,p.y+23},true);
        bool shown=ref.value("visible",true) && ref.value("enabled",true);
        label(draw,p.x+5,p.y+2,title(ref),!shown ? amber : id==chosen ? teal : white,16,id==chosen);
        draw->PopClipRect();
        label(draw,p.x+space-64,p.y+3,std::to_string(int(std::round(dist)))+" m",muted,14);
        ImGui::PopID();
    }
    ImGui::EndChild();
    ImGui::Separator();
    if (!chosen.empty()) {
        ImGui::PushID(chosen.c_str());
        const auto item=layout->view(chosen);
        const bool lift=item.at("kind")=="lift";
        const bool active=item.value(lift?"enabled":"visible",true);
        ImGui::TextColored(tint,"%s",title(item).c_str());
        ImGui::TextColored(dim,"%s    /    %s",chosen.c_str(),sync_note.c_str());
        const auto apply=[&](Json values) {
            values["id"]=chosen;
            edit=std::move(values); layout_edit=true;
        };
        auto field=[&](const char* key,const char* text,float field_width,float fallback=1.f) {
            auto value=item.value(key,fallback);
            ImGui::AlignTextToFramePadding();
            ImGui::TextUnformatted(text);
            ImGui::SameLine(0,4);
            ImGui::SetNextItemWidth(field_width-ImGui::CalcTextSize(text).x-4);
            if (ImGui::InputFloat((std::string("##")+key).c_str(),&value,0,0,"%.2f",ImGuiInputTextFlags_EnterReturnsTrue) ||
                ImGui::IsItemDeactivatedAfterEdit()) {
                if (std::abs(value-item.value(key,fallback))>.00001f) apply({{key,value}});
            }
        };
        const float third=(w-60)/3, half=(w-52)/2;
        ImGui::TextUnformatted("Position en mètres");
        field("x","X",third); ImGui::SameLine(); field("y","Y",third); ImGui::SameLine();
        if (lift) field("yaw","Angle °",third);
        else field("z","Z",third);
        if (lift) {
            ImGui::TextUnformatted("Échelle de la cabine et vitesse relative");
            field("sx","X",third); ImGui::SameLine(); field("sy","Y",third); ImGui::SameLine(); field("speed","V",third);
        } else {
            ImGui::TextUnformatted("Échelle locale et rotation");
            const auto small=(w-70)/4;
            field("sx","X",small); ImGui::SameLine(); field("sy","Y",small); ImGui::SameLine(); field("sz","Z",small);
            ImGui::SameLine(); field("yaw","°",small);
        }
        if (button(lift?(active?"Mettre hors service":"Remettre en service"):(active?"Masquer":"Afficher"),half,true))
            apply({{lift?"enabled":"visible",!active}});
        ImGui::SameLine();
        if (lift) {
            if (button("Rouvrir les arrêts",half)) apply({{"enabled",true},{"closed",Json::array()}});
            ImGui::TextUnformatted("Arrêts desservis en turquoise");
            auto closed=item.value("closed",std::set<double>{});
            int n=0;
            ImGui::BeginDisabled(!active);
            for (double z:item.at("stops")) {
                if (n++%4) ImGui::SameLine();
                if (button(level(z).c_str(),(w-70)/4,!closed.contains(z),29)) {
                    if (!closed.erase(z)) closed.insert(z);
                    apply({{"closed",closed}});
                }
            }
            ImGui::EndDisabled();
        } else {
            if (button("Tourner de 90°",half)) apply({{"yaw",std::fmod(item.value("yaw",0.)+90.,360.)}});
            if (category==0 && button("Poser à 3 m devant moi",half*2+8)) {
                const auto p=here.xy+XY(std::cos(yaw),std::sin(yaw))*3.;
                apply({{"x",p.x},{"y",p.y},{"z",here.z},{"visible",true}});
            }
        }
        ImGui::Separator();
        if (button("Annuler",third)) history=-1;
        ImGui::SameLine();
        if (button("Rétablir",third)) history=1;
        ImGui::SameLine();
        if (button("Origine",third)) apply({{"reset",true}});
        if (!edit_error.empty()) ImGui::TextColored(ImGui::ColorConvertU32ToFloat4(amber),"%s",edit_error.c_str());
        else ImGui::TextColored(dim,"Entrée pour valider    /    Ctrl+S pour enregistrer");
        ImGui::PopID();
    } else ImGui::TextUnformatted("Aucun élément correspondant.");
    ImGui::PopStyleVar();
    ImGui::End();
}
