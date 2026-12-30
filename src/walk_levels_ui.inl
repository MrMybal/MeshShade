// SPDX-License-Identifier: GPL-3.0-or-later
// Included by walk_ui.cpp in namespace meshshade.
void Walk::levels_panel(float width,float height) {
    using cymcp::Json;
    auto& b=*layout->building;
    auto& items=b.items;
    std::vector<std::string> floors,cars;
    std::string current;
    for (auto& [id,v]:items.items()) {
        if (v.at("type")=="level") {
            floors.push_back(id);
            if (b.z(id)==here.z) current=id;
        } else cars.push_back(id);
    }
    std::ranges::sort(floors,{},[&](auto& key){return -b.z(key);});
    const auto select=[&](const std::string& id) {
        structure_key=id; structure_name[0]=0;
        edit_error.clear();
    };
    auto unique=[&](const char* prefix) {
        for (int n=1;;++n) {
            auto id=std::string(prefix)+std::to_string(n);
            if (!items.contains(id)) return id;
        }
    };
    const auto nearest=[&] {
        std::string id;
        double best=1e12;
        for (auto& k:cars) {
            auto& v=items.at(k);
            const auto d=glm::distance(here.xy,XY(v.value("x",0.),v.value("y",0.)));
            if (d<best) { best=d; id=k; }
        }
        return id;
    };
    const auto add=[&](bool pair) {
        const double x=std::round((here.xy.x+10*std::cos(yaw))/5.)*5.;
        const double y=std::round((here.xy.y+10*std::sin(yaw))/5.)*5.;
        auto next=[&](double z) {
            double h=z+5;
            for (auto it=floors.rbegin();it!=floors.rend();++it)
                if (std::abs(b.z(*it)-h)<3.3) h=b.z(*it)+4;
            return h;
        };
        auto create=[&](const std::string& id,double h,const std::string& title) {
            edit.push_back({{"id",id},{"name",title},{"type","level"},{"x",x},{"y",y},{"z",h},{"width",26},{"depth",16}});
        };
        edit=Json::array();
        if (pair || !shaft_tab) {
            auto low=unique("level.");
            const double z=next(here.z);
            create(low,z,"Terrasse "+low.substr(6));
            if (pair) {
                auto high=unique("upper."),car=unique("shaft.");
                create(high,next(z),"Belvédère "+high.substr(6));
                edit.push_back({{"id",car},{"name","Panorama "+car.substr(6)},{"type","shaft"},
                    {"x",x},{"y",y},{"levels",{current,low,high}}});
                shaft_tab=true; select(car);
            } else select(low);
        } else {
            auto key=unique("shaft.");
            auto other=floors.front();
            for (auto& k:floors) if (!b.source.contains(k) && k!=current) { other=k; break; }
            if (current==other) other=floors.back();
            edit.push_back({{"id",key},{"name","Ascenseur "+key.substr(6)},{"type","shaft"},
                {"x",x},{"y",y},{"levels",{current,other}}});
            select(key);
        }
    };
    const float w=std::min(width-24.f,480.f),h=std::min(height-40.f,816.f);
    ImGui::SetNextWindowPos({width-w-20,20});
    ImGui::SetNextWindowSize({w,h});
    ImGui::Begin("##walk-levels",nullptr,ImGuiWindowFlags_NoTitleBar|ImGuiWindowFlags_NoResize|
                 ImGuiWindowFlags_NoMove|ImGuiWindowFlags_NoSavedSettings|ImGuiWindowFlags_NoCollapse);
    const auto tint=ImGui::ColorConvertU32ToFloat4(teal);
    const auto dim=ImGui::ColorConvertU32ToFloat4(muted);
    const auto gold=ImGui::ColorConvertU32ToFloat4(amber);
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding,{7,6});
    const float half=(w-56)/2, third=(w-64)/3;
    ImGui::PushFont(cyui::boldFont(),22);
    ImGui::TextUnformatted("Niveaux et gaines");
    ImGui::PopFont();
    ImGui::SameLine(w-129);
    if (button("Fermer   F6",105,false,30)) building_panel=false;
    ImGui::TextColored(dim,"%d niveaux   /   %d gaines   /   %zu arrêts",int(floors.size()),int(cars.size()),
                       structure_report().value("stops",std::size_t{}));
    if (button("Niveaux",half,!shaft_tab,30) && shaft_tab) { shaft_tab=false; select(current); }
    ImGui::SameLine();
    if (button("Gaines",half,shaft_tab,30) && !shaft_tab) { shaft_tab=true; select(nearest()); }
    if (button(shaft_tab?"+ Nouvelle gaine":"+ Nouveau niveau",half,false,30)) add(false);
    ImGui::SameLine();
    if (button("+ 2 niveaux et ascenseur",half,false,30)) add(true);
    ImGui::Separator();
    if (!items.contains(structure_key)) {
        if (edit.is_null()) {
            structure_key=shaft_tab?nearest():current;
            structure_name[0]=0;
        }
    }
    if (items.contains(structure_key)) {
        auto& key=structure_key;
        auto& v=items.at(key);
        const bool imported=b.source.contains(key);
        auto display=[&](const std::string& id) {
            auto& ref=items.at(id);
            auto text=ref.at("name").get<std::string>();
            if (b.source.contains(id) && ref.at("type")=="shaft") text+="   /   "+layout->catalogue->at(id).at("zone").get<std::string>();
            if (ref.at("type")=="level") text+="   ·   "+level(b.z(id));
            return text;
        };
        ImGui::SetNextItemWidth(-1);
        if (ImGui::BeginCombo("##select-level",display(key).c_str())) {
            for (auto& id:(shaft_tab?cars:floors)) {
                if (ImGui::Selectable((display(id)+"##"+id).c_str(),key==id)) {
                    select(id); ImGui::EndCombo(); ImGui::PopStyleVar(); ImGui::End(); return;
                }
                if (key==id) ImGui::SetItemDefaultFocus();
            }
            ImGui::EndCombo();
        }
        auto change=[&](Json values){values["id"]=key; edit=Json::array({values});};
        ImGui::PushID(key.c_str());
        ImGui::TextColored(tint,"%s   /   %s",key.c_str(),imported?"Plan d'origine":"Ajout au projet");
        if (!ImGui::IsAnyItemActive() || !structure_name[0])
            std::snprintf(structure_name,sizeof(structure_name),"%s",v.at("name").get_ref<const std::string&>().c_str());
        ImGui::SetNextItemWidth(-1);
        if (ImGui::InputText("##title",structure_name,sizeof(structure_name),ImGuiInputTextFlags_EnterReturnsTrue) &&
            structure_name[0] && v.at("name")!=structure_name) change({{"name",structure_name}});
        auto field=[&](const char* k,const char* title,float span) {
            ImGui::AlignTextToFramePadding(); ImGui::TextUnformatted(title); ImGui::SameLine(0,5);
            ImGui::SetNextItemWidth(span-ImGui::CalcTextSize(title).x-5);
            double n=v.at(k).get<double>();
            if (ImGui::InputDouble((std::string("##")+k).c_str(),&n,0,0,"%.2f",ImGuiInputTextFlags_EnterReturnsTrue)
                || ImGui::IsItemDeactivatedAfterEdit()) {
                if (std::abs(n-v.at(k).get<double>())>1e-6) change({{k,n}});
            }
        };
        if (!shaft_tab) {
            field("z","Altitude",half);
            if (v.contains("contours")) {
                ImGui::SameLine();
                if (button("Modifier les contours   F7",half,true,30)) {
                    outline={}; outline.level=key;
                }
            }
            if (!imported) { ImGui::SameLine(); field("thickness","Épaisseur",half); }
        }
        if (!imported || shaft_tab) {
            field("x","X",third); ImGui::SameLine(); field("y","Y",third); ImGui::SameLine(); field("yaw","Angle °",third);
            field("width","Largeur",half); ImGui::SameLine(); field("depth","Profondeur",half);
        }
        if (shaft_tab) {
            field("speed","Vitesse ×",half); ImGui::SameLine();
            const bool enabled=v.at("enabled");
            if (button(enabled?"En service":"Hors service",half,enabled,29)) change({{"enabled",!enabled}});
            ImGui::Separator();
            auto list=b.ordered(v);
            auto suspended=v.at("closed").get<std::set<std::string>>();
            ImGui::TextColored(tint,"Desserte    /    %zu paliers",list.size());
            ImGui::SameLine(226);
            ImGui::SetNextItemWidth(-1);
            if (ImGui::BeginCombo("##serve","Ajouter un arrêt")) {
                for (auto& id:floors) if (!WalkBuilding::has(v.at("levels"),id) && ImGui::Selectable(display(id).c_str())) {
                    auto levels=list;
                    levels.push_back(id); change({{"levels",levels}});
                }
                ImGui::EndCombo();
            }
            const auto graphics=structure_report();
            const bool missing=std::ranges::any_of(graphics.at("isolated"),[&](const auto& issue){return issue.at("shaft")==key;});
            if (missing) ImGui::TextColored(gold,"Palier isolé. Rapprocher la gaine d'un sol praticable.");
            else ImGui::TextColored(dim,"Un niveau traversé reste protégé sans arrêt.");
            ImGui::BeginChild("##schedule",{0,std::clamp(h-575.f,119.f,218.f)});
            for (auto& id:floors) {
                const double z=b.z(id);
                const auto found=std::ranges::find(list,id);
                const bool served=found!=list.end();
                if (!served && std::ranges::none_of(graphics.at("openings"),[&](const auto& cut){
                    return cut.at("level")==id && cut.at("shaft")==key;
                })) continue;
                ImGui::PushID(id.c_str());
                auto draw=ImGui::GetWindowDrawList();
                const auto p=ImGui::GetCursorScreenPos();
                const bool isolated=std::ranges::any_of(graphics.at("isolated"),[&](const auto& issue) {
                    return issue.at("shaft")==key && issue.at("level")==id;
                });
                bool on=served && enabled && !suspended.contains(id) && !isolated;
                draw->AddLine({p.x+9,p.y-4},{p.x+9,p.y+35},edge,2);
                draw->AddCircleFilled({p.x+9,p.y+16},5,on?teal:amber);
                label(draw,p.x+23,p.y+7,level(z),on?white:amber,16,true);
                draw->PushClipRect({p.x+105,p.y},{p.x+224,p.y+31},true);
                label(draw,p.x+105,p.y+7,b.source.contains(id)?id:items.at(id).at("name").get<std::string>(),muted,15);
                draw->PopClipRect();
                ImGui::SetCursorPosX(226);
                if (served) {
                    ImGui::BeginDisabled(!enabled || isolated);
                    if (button(isolated?"Isolé":on?"Ouvert":"Fermé",87,on,30)) {
                        if (!suspended.erase(id)) suspended.insert(id);
                        change({{"closed",suspended}});
                    }
                    ImGui::EndDisabled();
                    ImGui::SameLine();
                    ImGui::BeginDisabled(list.size()<=2);
                    if (button("Retirer",82,false,30)) {
                        auto levels=list;
                        std::erase(levels,id);
                        change({{"levels",levels}});
                    }
                    ImGui::EndDisabled();
                } else if (button("Traversé   /   Desservir",177,false,30)) {
                    auto levels=list;
                    levels.push_back(id);
                    change({{"levels",levels}});
                }
                ImGui::PopID();
            }
            ImGui::EndChild();
        } else {
            ImGui::Separator();
            ImGui::TextColored(tint,"Gaines et paliers");
            int count=0;
            auto summary=structure_report();
            for (auto& id:cars) {
                auto& shaft=items.at(id);
                bool attached=WalkBuilding::has(shaft.at("levels"),key);
                if (!attached && std::ranges::none_of(summary.at("openings"),[&](const auto& cut){
                    return cut.at("level")==key && cut.at("shaft")==id;
                })) continue;
                ++count;
                auto state=!attached?"Traversé":!shaft.value("enabled",true) || WalkBuilding::has(shaft.at("closed"),key)?"Fermé":"Desservi";
                ImGui::Text("%s     /     %s",display(id).c_str(),state);
            }
            if (!count) ImGui::TextColored(gold,"Aucune desserte. Ajouter un arrêt dans Gaines.");
            if (!imported && button("Guider vers ce niveau",half*2+8,true)) {
                for (int i=0;i<int(places.size());++i) if (places[i].at.region=="added/"+key) {
                    guide(i,false); building_panel=false; break;
                }
            }
        }
        ImGui::Separator();
        if (button("Annuler",third)) history=-1;
        ImGui::SameLine();
        if (button("Rétablir",third)) history=1;
        ImGui::SameLine();
        if (button(imported?"Origine":"Supprimer",third)) change({{imported?"reset":"remove",true}});
        if (!edit_error.empty()) ImGui::TextColored(gold,"%s",edit_error.c_str());
        else ImGui::TextColored(dim,"Entrée pour valider    /    Ctrl+S pour enregistrer");
        ImGui::PopID();
    }
    ImGui::PopStyleVar();
    ImGui::End();
}
