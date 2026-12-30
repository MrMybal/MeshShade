// SPDX-License-Identifier: GPL-3.0-or-later
// Inside Editor. Station views are filters, never a second collision scene.
    static std::string flight_name(const Flight& f) {
        return "Entrée "+std::to_string(int(f.entry))+"°   /   Sortie "+std::to_string(int(f.exit))+"°";
    }

    void advance_flight(const Station& station) {
        auto& ui=freight;
        const auto& f=station.flights.at(ui.flight);
        const auto& check=ui.checks.at("flights")[ui.flight];
        const double now=glfwGetTime();
        if (ui.playing) {
            const double last=check.at("clear")==true?1.:check.at("first").at("progress").get<double>();
            ui.seconds+=std::clamp(now-ui.last,0.,.20);
            if (ui.seconds>=last*f.seconds) {ui.playing=false;ui.seconds=last*f.seconds;}
        }
        ui.last=now;
        if (ui.follow) {
            const auto pose=flight_pose(f,ui.seconds/f.seconds);
            orbit.target=vec3(pose.origin);
            orbit.distance=210;
            orbit.yaw=float(pose.heading)-2.36f;
            orbit.pitch=.88f;
        }
    }

    void station_view(Scene& view,const Station& station) {
        const auto& ui=freight;
        const auto frame=station.arms.at(ui.destination/2).at("id").get<std::string>();
        for (auto& obj:view.objects) if (obj.design && obj.design->contains("component")) {
            const auto& d=*obj.design;
            const auto role=d.value("role","");
            const auto part=d.value("frame","core");
            const bool core=part=="core";
            const bool arms=role=="public" || role=="technical" || role=="hull" || role=="keel";
            const bool high=role=="tower" || role=="lookout" || role=="expressPlatform" || role=="sky";
            const bool port=role=="portal" || role=="deck" || role=="beacon";
            const bool low=role=="ring" || role=="hall" || role=="guides" || role=="barrier" ||
                           role=="bridge" || role=="liftPlatform" || role=="arrival" || role=="accessLift";
            bool visible=true;
            if (ui.panel==4) visible=port || role=="hull" || role=="keel";
            else if (ui.panel==3) {
                if (ui.layer==1) visible=low || role=="lift" || d.value("prototype",std::string{}).starts_with("feed");
                if (ui.layer==2) visible=low || high;
                if (ui.layer>=3) visible=part==frame && role==(ui.layer==3?"public":"technical");
            } else {
                visible=!arms && !high && !port && role!="crown" && role!="canopy" &&
                    role!="shaft" && role!="accessLift" && role!="ceiling" && (core || part==frame);
                if (ui.panel==2) visible=visible && !core;
                if (ui.follow && ui.panel==0 && freight_pose(view.plan->facility->deliveries[ui.destination],ui.seconds).lift < -2 && low)
                    visible=false;
            }
            obj.visible=obj.visible && visible;
        }
        if (ui.panel==4) {
            const auto& f=station.flights.at(ui.flight);
            display_aircraft(view,f,flight_pose(f,ui.seconds/f.seconds));
        }
    }

    void frame_layer(int layer) {
        auto& ui=freight;
        ui.layer=layer;
        const double a=glm::radians(double(ui.destination/2)*120.);
        if (layer==0) freight_camera({-35,0,-12},3.141593f,1.05f,1550);
        if (layer==1) freight_camera({0,0,-40},-1.57f,1.48f,398);
        if (layer==2) freight_camera({0,0,20},-1.27f,.62f,448);
        if (layer>=3) freight_camera(rotate_z({335,layer==3?0.:-42.,layer==3?0.:-25.},a),float(a)-1.57f,1.32f,451);
    }

    void station_tabs(const Scene& scene) {
        auto& ui=freight;
        const auto& f=*scene.plan->facility;
        const float width=(ImGui::GetContentRegionAvail().x-9)/4;
        for (auto [i,label]:{std::pair{3,"Station"},{0,"Fret"},{4,"Vol"},{2,"Porte"}}) {
            if (i!=3) ImGui::SameLine(0,3);
            if (!underline_tab(label,ui.panel==i,{width,28}) || i==ui.panel) continue;
            ui.playing=ui.follow=ui.cut=door_section=door_fault=false;
            door_tools=door_guides=true;
            ui.panel=i;
            ui.seconds=0;
            if (i==3) frame_layer(ui.layer);
            if (i==0) freight_camera({-12,0,-39},-1.38f,.76f,46);
            if (i==2) {
                const auto& p=f.deliveries[ui.destination].bay;
                invoke("object.select",{{"id",p.object}});
                freight_camera(p.world(p.centre,0,(p.sill+p.head)*.5),glm::radians(float(p.yaw)-90.f),0,23);
            }
            if (i==4) {
                const auto& flight=f.station->flights[ui.flight];
                ui.seconds=flight.seconds*.5;
                freight_camera({0,0,-4.6},-1.42f,1.26f,545);
            }
        }
    }

    void station_inspector(const Scene& scene) {
        auto& ui=freight;
        const auto& f=*scene.plan->facility;
        const auto& arms=f.station->arms;
        const auto& report=ui.checks;
        const auto& walk=report.at("walking");
        const auto total=[&](const char* key) {
            return int(std::ranges::count_if(report.at(key),[](const Json& r){return r.at("clear")==true;}));
        };
        ImGui::Spacing();
        ImGui::TextColored(cyui::vec(report.at("clear")==true?clear_ink:fault_ink),
            "Fret  %d/6      Vol  %d/6      Accès  %s",total("routes"),total("flights"),walk.at("clear")==true?"OK":"!");
        if (walk.contains("first")) {
            const auto& issue=walk.at("first");
            ImGui::TextWrapped("%s  /  %s",issue.value("id","").c_str(),issue.value("obstacle","Sol discontinu").c_str());
            if (cyui::ghostButton("Voir le défaut")) {
                ui.layer=2;
                const auto& p=issue.contains("position")?issue.at("position"):issue.at("start");
                freight_camera({p[0].get<double>(),p[1].get<double>(),p[2].get<double>()},-1.45f,.68f,48);
            }
        }
        int i=0;
        for (auto name:{"Ensemble","Anneau","Vigie","Quartier","Maintenance"}) {
            if (i!=0 && i!=3) ImGui::SameLine(0,4);
            if (tab_button(name,ui.layer==i,{i<3?93.f:141.f,27})) frame_layer(i);
            ++i;
        }
        ImGui::Spacing();
        ImGui::SetNextItemWidth(-1);
        if (ImGui::BeginCombo("##arm",arms[ui.destination/2].at("name").get<std::string>().c_str())) {
            for (std::size_t j=0;j<arms.size();++j) {
                if (ImGui::Selectable(arms[j].at("name").get<std::string>().c_str(),ui.destination/2==j)) {
                    ui.destination=j*2+ui.destination%2;
                    if (ui.layer>=3) frame_layer(ui.layer);
                }
            }
            ImGui::EndCombo();
        }
        const auto& arm=arms[ui.destination/2];
        ImGui::Text("%d commerces   /   %d cabines   /   %d lits",arm.value("shops",0),arm.value("cabins",0),arm.value("beds",0));
        ImGui::TextDisabled("%d locaux techniques   /   2 quais",arm.value("technical",0));
        if (ui.layer>=3) {
            ImGui::SetNextItemWidth(-1);
            if (ImGui::BeginCombo("##unit","Cadrer un local")) {
                const auto& units=scene.plan->definition.at("arms")[ui.destination/2].at("units");
                for (std::size_t j=0;j<units.size();j++) {
                    const auto& unit=units[j];
                    if (unit.at("z")!=(ui.layer==3?0:-25)) continue;
                    const auto name=unit.at("name").get<std::string>()+"  /  "+std::to_string(j+1);
                    if (ImGui::Selectable(name.c_str())) {
                        const auto key=arm.at("id").get<std::string>()+".unit"+std::to_string(j+1);
                        const auto obj=std::ranges::find(scene.objects,f.ids.at(key),&Object::id);
                        invoke("object.select",{{"id",obj->id}});
                        freight_camera(obj->position,glm::radians(arm.value("yaw_deg",0.f)-90.f),1.04f,86);
                    }
                }
                ImGui::EndCombo();
            }
        }
        ImGui::Separator();
        section_title("Paramètres des quais");
        ImGui::Checkbox("Modifier le modèle commun",&ui.global);
        for (int j=0;j<2;++j) {
            const auto& p=f.deliveries[ui.destination/2*2+j].bay;
            const auto key=p.opening.substr(p.opening.find('.')+1);
            const auto& opening=scene.plan->definition.at("template").at("openings")[j];
            const bool local=arm.at("overrides").contains(key) && arm.at("overrides").at(key).contains("width");
            ImGui::PushID(j);
            double value=ui.global?opening.at("width").get<double>():p.width;
            ImGui::SetNextItemWidth(77);
            if (ImGui::InputDouble(j?"Lourd (m)":"Transit (m)",&value,0,0,"%.2f",ImGuiInputTextFlags_EnterReturnsTrue|ImGuiInputTextFlags_AutoSelectAll))
                invoke("plan.apply",{{"expected_revision",scene.revision},
                    {"changes",Json::array({{{"id",ui.global?key:p.opening},{"width",value}}})}});
            if (local) {
                ImGui::SameLine();
                if (cyui::ghostButton("Hériter"))
                    invoke("plan.apply",{{"expected_revision",scene.revision},
                        {"changes",Json::array({{{"id",p.opening},{"reset","width"}}})}});
            }
            ImGui::PopID();
        }
        ImGui::TextDisabled("Entrée pour appliquer");
        ImGui::Checkbox("Repères",&ui.guides);
    }

    void flight_inspector(const Scene& scene) {
        auto& ui=freight;
        const auto& station=*scene.plan->facility->station;
        ImGui::Spacing();
        ImGui::SetNextItemWidth(-1);
        if (ImGui::BeginCombo("##flight",flight_name(station.flights[ui.flight]).c_str())) {
            for (std::size_t j=0;j<station.flights.size();j++) {
                const auto& f=station.flights[j];
                if (ImGui::Selectable(flight_name(f).c_str(),j==ui.flight)) {
                    ui.flight=j;
                    ui.playing=false;
                    ui.seconds=f.seconds*.5;
                }
            }
            ImGui::EndCombo();
        }
        const auto& f=station.flights[ui.flight];
        const auto& report=ui.checks.at("flights")[ui.flight];
        const bool ok=report.at("clear")==true;
        ImGui::TextColored(cyui::vec(ok?clear_ink:fault_ink),"%s",ok?"Traversée libre":"Traversée bloquée");
        if (!ok) {
            const auto& fault=report.at("first");
            ImGui::TextWrapped("%s  /  %s",fault.value("link","").c_str(),fault.value("obstacle","").c_str());
            if (cyui::ghostButton("Cadrer le premier conflit")) {
                ui.playing=false;ui.follow=true;
                ui.seconds=fault.at("progress").get<double>()*f.seconds;
                invoke("object.select",{{"id",fault.at("object")}});
            }
        }
        if (cyui::primaryButton(ui.playing?"Pause":"Lancer")) {
            if (!ui.playing) {
                if (!ui.follow || ui.seconds>=f.seconds) ui.seconds=0;
                ui.follow=true;
            }
            ui.playing=!ui.playing;ui.last=glfwGetTime();
        }
        ImGui::SameLine();
        if (cyui::ghostButton("Hangar")) {
            ui.playing=false;ui.seconds=f.seconds*.5;
            freight_camera({0,0,f.height},-1.42f,1.26f,545);
        }
        ImGui::SameLine();
        if (cyui::ghostButton("Voies")) freight_camera({0,0,0},-1.57f,1.51f,1980);
        float seconds=float(ui.seconds);
        ImGui::SetNextItemWidth(-1);
        if (ImGui::SliderFloat("##flightTime",&seconds,0,float(f.seconds),"%.2f s")) {
            ui.seconds=seconds;
            ui.playing=false;
        }
        ImGui::Checkbox("Suivre le vol",&ui.follow);
        ImGui::SameLine();
        ImGui::Checkbox("Repères",&ui.guides);
        const auto pose=flight_pose(f,ui.seconds/f.seconds);
        section_title("Tellure");
        ImGui::Text("%.1f × %.1f × %.1f m",f.size.x,f.size.y,f.size.z);
        ImGui::Text("Rayon %.2f m   /   Pivot %+.0f°",report.value("pivot_radius",0.),report.value("turn_deg",0.));
        ImGui::Text("X %.1f   Y %.1f   Z %.1f",pose.origin.x,pose.origin.y,pose.origin.z);
        ImGui::Separator();
        for (std::size_t i=0;i<3;i++) {
            const auto& stage=report.at("stages")[i];
            const char* text=i==0?"Approche":i==1?"Pivot central":"Sortie";
            if (ImGui::Selectable(text,pose.leg==i)) {ui.playing=false;ui.seconds=f.seconds*(i==0?.33:i==1?.5:.67);ui.follow=true;}
            ImGui::SameLine(205);
            const bool clear=stage.at("clear")==true;
            ImGui::TextColored(cyui::vec(clear?clear_ink:fault_ink),"%s",clear?"Libre":"Conflit");
        }
        auto core=scene.plan->definition.at("core");
        core["id"]="core";
        facility_field(scene,core,"width","Ouvertures (m)");
        facility_field(scene,core,"elevation","Centre du vol (m)");
    }

    bool station_overlay(const ViewRect& rect,const ViewCamera& view,const Station& station,ImDrawList& draw) {
        auto& ui=freight;
        if (!ui.guides) return false;
        const float cx=rect.x+rect.width*.5f;
        const auto project=[&](glm::dvec3 p){return view_point(rect,view,vec3(p));};
        const auto line=[&](glm::dvec3 p,glm::dvec3 q,ImU32 ink,float t=2.f) {
            auto a=project(p),b=project(q);
            if (a && b) draw.AddLine(*a,*b,ink,t);
        };
        const auto pin=[&](glm::dvec3 p,ImU32 color,const std::string& label) {
            if (const auto pt=project(p)) {
                if (pt->x<rect.x+20 || pt->x>rect.x+rect.width-20 || pt->y<rect.y+25 || pt->y>rect.y+rect.height-25) return;
                draw.AddCircleFilled(*pt,5,color);
                draw.AddLine(*pt,{pt->x,pt->y-23},color,1.6f);
                door_tag(draw,{pt->x,pt->y-31},color,label.c_str(),16);
            }
        };
        if (ui.panel==3) {
            if (!ui.layer) {
                for (std::size_t i=0;i<3;++i) {
                    const auto& arm=station.arms[i];
                    const double a=glm::radians(arm.value("yaw_deg",0.));
                    const bool ok=ui.checks.at("routes")[2*i].at("clear")==true && ui.checks.at("routes")[2*i+1].at("clear")==true;
                    pin(rotate_z({390,0,26},a),ok?paper_ink:fault_ink,
                        arm.value("name","")+"    "+std::to_string(int(i)*120)+"°");
                    pin(rotate_z({220,0,10},a+glm::radians(60.)),lane_ink,std::to_string(60+120*int(i))+"°");
                }
            } else if (ui.layer<=2) {
                const auto& walk=ui.checks.at("walking");
                for (std::size_t i=0;i<station.walks.size();++i) {
                    const auto& leg=station.walks[i];
                    if (ui.layer==1 && std::max(leg.a.z,leg.b.z)>0) continue;
                    if (ui.layer==2 && (leg.kind=="ring" || leg.kind=="access")) continue;
                    auto color=walk.at("stages")[i].at("clear")==false ? fault_ink :
                        leg.kind=="ring" || leg.kind=="gallery"?clear_ink:lane_ink;
                    line(leg.a,leg.b,color,3);
                    if (auto q=project(leg.b)) draw.AddCircleFilled(*q,3.8f,color);
                }
                if (ui.layer==2) pin({0,0,90},clear_ink,"Vigie  +82 m");
                else door_tag(draw,{cx,rect.y+85},paper_ink,"Anneau    /    24 secteurs    /    9 accès agents");
            }
            const char* text[]={"Confluence    /    3 bras    /    6 quais","Halle de tri    /    Z −40 m",
                "Ascenseurs    /    Galerie +26 m    /    Vigie +82 m","Rue et logements    /    Z 0 m","Locaux techniques    /    Z −25 m"};
            door_tag(draw,{cx,rect.y+rect.height-44},paper_ink,text[ui.layer],17);
            return false;
        }
        const auto& f=station.flights[ui.flight];
        const auto& report=ui.checks.at("flights")[ui.flight];
        const auto pose=flight_pose(f,ui.seconds/f.seconds);
        const auto color=report.at("clear")==true?lane_ink:fault_ink;
        const auto centre=glm::dvec3(0,0,f.height);
        for (auto angle : {60,180,300}) {
            const auto a=glm::radians(double(angle));
            const bool used=angle==f.entry || angle==f.exit;
            if (used) line(centre,rotate_z({f.distance,0,f.height},a),color,2.4f);
            else for (int j=0;j<36;++j)
                line(rotate_z({j*17.,0,f.height},a),rotate_z({j*17.+8,0,f.height},a),clear_ink,1.5f);
            if (!ui.follow) pin(rotate_z({166,0,5},a),used?color:clear_ink,
                std::string(angle==f.entry?"Entrée  ":angle==f.exit?"Sortie  ":"")+std::to_string(angle)+"°");
        }
        const double radius=report.value("pivot_radius",0.);
        for (int i=0;i<96;i++) line(rotate_z({radius,0,f.height},glm::radians(i*3.75)),
            rotate_z({radius,0,f.height},glm::radians((i+1)*3.75)),cyui::alpha(color,.7f),1.6f);
        const auto corner=[&](int i) {
            return pose.origin+rotate_z(f.size*glm::dvec3(i&1?.5:-.5,i&2?.5:-.5,i&4?.5:-.5),pose.heading);
        };
        for (int i=0;i<8;i++) for (int bit:{1,2,4}) if (!(i&bit))
            line(corner(i),corner(i|bit),cyui::alpha(color,.8f),1.4f);
        door_tag(draw,{cx,rect.y+85},paper_ink,flight_name(f).c_str(),18);
        char tag[128];
        std::snprintf(tag,sizeof tag,"%s    /    Cap %.1f°    /    %.2f s",
            pose.leg==0?"Approche":pose.leg==1?"Pivot central":"Sortie",
            std::remainder(glm::degrees(pose.heading),360.),ui.seconds);
        door_tag(draw,{cx,rect.y+rect.height-44},color,tag,17);
        return false;
    }
