// SPDX-License-Identifier: GPL-3.0-or-later
// Inside Editor. Transport and the sectional drawing are view state only.
    struct DeliveryView {
        std::size_t destination{};
        int panel{}; // delivery / construction / opening / station / flight
        int layer{},shown_layer=-1;
        std::size_t flight{},shown_flight{};
        bool global{};
        double seconds{}, last{};
        bool playing{}, follow{}, cut{}, guides=true, roofs=false;
        std::uint64_t revision=UINT64_MAX, serial{};
        Json checks, segments;
        std::optional<Scene> preview;
        std::size_t shown_destination{};
        int shown_panel=-1;
        double shown_seconds{};
        bool shown_roofs{},shown_follow{};
        bool exploded{},shown_exploded{};
        float separation=4.f,shown_separation{};
        double coordinate{}, cached_coordinate{};
        std::string parameter,storey,shown_storey;
        std::size_t walk{},stair{};
        bool initialized{};
    } freight;

    const Scene& show_facility(const Scene& scene) {
        auto& ui=freight;
        const auto& f=*scene.plan->facility;
        if (ui.revision!=scene.revision) {
            ui.checks=check_deliveries(scene);
            ui.revision=scene.revision;
            ui.segments=nullptr;
            ui.playing=false;
            if (ui.destination>=f.deliveries.size()) ui.destination=0;
            if (ui.walk>=f.walks.size()) ui.walk=0;
            if (ui.stair>=f.stairs.size()) ui.stair=0;
            if (!f.levels.contains(ui.storey)) ui.storey.clear();
            if (f.deliveries.empty()) ui.panel=1;
            if (!ui.initialized) {
                if (f.station) ui.panel=3;
                if (!f.stairs.empty()) ui.coordinate=f.stairs.front().first.y;
                ui.initialized=true;
            }
        }
        if (ui.cut && (ui.segments.is_null() || ui.coordinate!=ui.cached_coordinate)) {
            ui.segments=section_segments(scene,1,ui.coordinate).at("segments");
            ui.cached_coordinate=ui.coordinate;
        }
        if (!ui.panel) {
            const auto& route=f.deliveries.at(ui.destination);
            const double now=glfwGetTime();
            if (ui.playing) {
                ui.seconds+=std::clamp(now-ui.last,0.,.20);
                const auto& report=ui.checks.at("routes")[ui.destination];
                const auto limit=report.at("clear")==true ? route.duration :
                    route.duration*report.at("first").at("progress").get<double>();
                if (ui.seconds>=limit) {ui.seconds=limit;ui.playing=false;}
            }
            ui.last=now;
            ui.seconds=std::min(ui.seconds,route.duration);
            const auto pose=freight_pose(route,ui.seconds);
            if (ui.follow) {
                orbit.target=vec3(pose.origin)+vec3(0,0,float(route.roller+route.deck+route.cargo.z*.5));
                orbit.distance=std::clamp(float(route.pallet.x*3.65),6.f,160.f);
                orbit.yaw=static_cast<float>(pose.heading)+(route.legs[pose.leg].kind=="receive" ? 1.10f : -2.08f);
                orbit.pitch=.52f;
            }
        }
#ifdef MESHSHADE_RADIAL_LAYOUT
        if (f.station && ui.panel==4) advance_flight(*f.station);
#endif
        const bool explode=ui.panel==1 && ui.exploded && !ui.cut && ui.storey.empty() && f.levels.size()>1;
        if (ui.preview && ui.preview->revision==scene.revision && ui.shown_destination==ui.destination &&
            ui.shown_exploded==explode && ui.shown_separation==ui.separation &&
            ui.shown_layer==ui.layer && ui.shown_flight==ui.flight &&
            ui.shown_seconds==ui.seconds && ui.shown_roofs==ui.roofs && ui.shown_panel==ui.panel &&
            ui.shown_storey==ui.storey && ui.shown_follow==ui.follow) return *ui.preview;
        ui.shown_destination=ui.destination;
        ui.shown_exploded=explode;
        ui.shown_separation=ui.separation;
        ui.shown_layer=ui.layer;
        ui.shown_flight=ui.flight;
        ui.shown_seconds=ui.seconds;
        ui.shown_roofs=ui.roofs;
        ui.shown_panel=ui.panel;
        ui.shown_follow=ui.follow;
        ui.shown_storey=ui.storey;
        ui.preview=scene;
        auto& displayed=*ui.preview;
#ifdef MESHSHADE_RADIAL_LAYOUT
        if (f.station) station_view(displayed,*f.station);
#endif
        if (!ui.panel) {
            const auto& route=f.deliveries.at(ui.destination);
            const auto pose=freight_pose(route,ui.seconds);
            display_delivery(displayed,route,pose,!ui.roofs);
            if (ui.follow) {
                // Hide only the enclosure in the working view. Never remove obstacles from validation.
                for (auto& obj : displayed.objects) if (obj.design) {
                    const auto role=obj.design->value("role","");
                    if ((role=="wall" && !bound_bay(scene,obj.id)) ||
                        (role=="floor" && obj.position.z>pose.origin.z+2.)) obj.visible=false;
                }
            }
        } else if (ui.panel==1) {
            std::vector<double> levels;
            if (explode) {
                for (const auto& entry:f.levels) levels.push_back(entry.second);
                std::ranges::sort(levels);
                levels.erase(std::unique(levels.begin(),levels.end()),levels.end());
            }
            double base=-1e30,limit=1e30;
            if (!ui.storey.empty()) {
                base=f.levels.at(ui.storey);
                for (const auto& [key,z]:f.levels) if (z>base) limit=std::min(limit,z);
            }
            for (auto& obj : displayed.objects) if (obj.design && obj.design->contains("component")) {
                const auto role=obj.design->value("role","");
                if (!ui.roofs && ((role=="ceiling" && obj.design->at("holes").empty()) || role=="roof"))
                    obj.visible=false;
                if (ui.storey.empty() && !explode) continue;
                // Profiles and handrails need not be centred at their pivot.
                double lo=1e30,hi=-1e30;
                for (const auto& v:effective_mesh(obj)->vertices) {
                    const double z=obj.position.z+v.position.z;
                    lo=std::min(lo,z);
                    hi=std::max(hi,z);
                }
                const double dz=obj.array_step.z*(obj.array_count-1);
                lo+=std::min(0.,dz);
                hi+=std::max(0.,dz);
                if (role=="floor") lo=hi;
                if (explode) {
                    // Offset the displayed copy only. Group by support elevation, including
                    // the slab below a landing. Cross-storey pieces stay with their base.
                    const auto above=std::upper_bound(levels.begin(),levels.end(),lo+.001);
                    const auto index=std::max<std::ptrdiff_t>(0,above-levels.begin()-1);
                    obj.position.z+=float(index-.5*(levels.size()-1))*ui.separation;
                    continue;
                }
                if (lo>=limit-.001 || hi<base-.001 ||
                    (hi<=base+.001 && role!="floor" && role!="stair")) obj.visible=false;
            }
        }
        displayed.display_revision=(1ULL<<58) | ++ui.serial;
        return displayed;
    }

    void freight_camera(glm::dvec3 centre, float yaw,float pitch,float distance) {
        freight.follow=false;
        orbit.target=vec3(centre);
        orbit.yaw=yaw;
        orbit.pitch=pitch;
        orbit.distance=distance;
        save_camera({},true);
    }

    void facility_field(const Scene& scene,const Json& item,const char* key,const char* title) {
        if (!item.contains(key)) return;
        auto value=item.at(key).get<double>();
        ImGui::SetNextItemWidth(100);
        if (ImGui::InputDouble(title,&value,0,0,"%.3f",ImGuiInputTextFlags_EnterReturnsTrue|ImGuiInputTextFlags_AutoSelectAll)) {
            Json change{{"id",item.at("id")}};
            if (std::string_view(key)=="steps") change[key]=static_cast<int>(std::clamp(value,2.,128.));
            else change[key]=value;
            invoke("plan.apply",{{"expected_revision",scene.revision},{"changes",Json::array({change})}},"Construction recalculée");
        }
    }

    void circulation_inspector(const Scene& scene) {
        const auto& f=*scene.plan->facility;
        auto& ui=freight;
        ImGui::Spacing();
        ImGui::TextUnformatted("Niveau visible");
        ImGui::SetNextItemWidth(-1);
        if (ImGui::BeginCombo("##storey",ui.storey.empty()?"Ensemble":ui.storey.c_str())) {
            if (ImGui::Selectable("Ensemble",ui.storey.empty())) ui.storey.clear();
            for (const auto& item:scene.plan->definition.at("levels")) {
                const auto key=item.at("id").get<std::string>();
                char label[128];
                std::snprintf(label,sizeof label,"%s    /    Z %+.2f m",key.c_str(),f.levels.at(key));
                if (ImGui::Selectable(label,ui.storey==key)) {ui.storey=key;ui.roofs=false;ui.exploded=false;}
            }
            ImGui::EndCombo();
        }
        const auto& path=f.walks.at(ui.walk);
        const auto& report=ui.checks.at("walks").at(ui.walk);
        ImGui::SetNextItemWidth(-1);
        if (ImGui::BeginCombo("##walk",path.name.c_str())) {
            for (std::size_t j=0;j<f.walks.size();++j)
                if (ImGui::Selectable(f.walks[j].name.c_str(),j==ui.walk)) {ui.walk=j;ui.guides=true;}
            ImGui::EndCombo();
        }
        const bool ok=report.at("clear")==true;
        ImGui::TextColored(cyui::vec(ok?clear_ink:fault_ink),"%s    /    %.2f × %.2f m",
            ok?"Accès libre":"Accès bloqué",path.width,path.height);
        if (!ok) {
            const auto& failure=report.at("first");
            ImGui::TextWrapped("%s   %s",failure.value("code","").c_str(),failure.value("obstacle","").c_str());
            if (cyui::ghostButton("Voir le défaut")) {
                ui.exploded=false;
                const auto& p=failure.contains("position")?failure.at("position"):failure.at("start");
                freight_camera({p[0].get<double>(),p[1].get<double>(),p[2].get<double>()+1.},-1.17f,.68f,9);
                ui.guides=true;
                ui.cut=false;
                if (failure.contains("object")) invoke("object.select",{{"id",failure.at("object")}});
            }
        }
        ImGui::BeginDisabled(ui.exploded);
        ImGui::Checkbox("Parcours",&ui.guides);
        ImGui::EndDisabled();
        ImGui::SameLine();
    }

    bool circulation_overlay(const ViewRect& rect,const ViewCamera& view,const Facility& f,ImDrawList& draw) {
        const auto& ui=freight;
        if (!ui.guides || f.walks.empty() || ui.shown_exploded) return false;
        const auto& path=f.walks.at(ui.walk);
        const auto& report=ui.checks.at("walks").at(ui.walk);
        const auto project=[&](glm::dvec3 p){return view_point(rect,view,vec3(p)+vec3(0,0,.09f));};
        const auto circle=[&](glm::dvec3 p,ImU32 ink) {
            if (auto q=project(p)) {
                draw.AddCircleFilled(*q,5.5f,panel_ink);
                draw.AddCircleFilled(*q,3.8f,ink);
            }
        };
        for (std::size_t i=0;i<path.legs.size();++i) {
            const auto& e=path.legs[i];
            if (!ui.storey.empty()) {
                const double z=f.levels.at(ui.storey);
                if (std::abs(e.a.z-z)>.001 && std::abs(e.b.z-z)>.001) continue;
            }
            const auto& stage=report.at("stages")[i];
            const bool ok=stage.at("clear")==true;
            const auto ink=ok?(e.kind=="stair"?lane_ink:clear_ink):fault_ink;
            const auto a=project(e.a),b=project(e.b);
            if (a && b) {
                draw.AddLine(*a,*b,panel_ink,6);
                draw.AddLine(*a,*b,ink,3.2f);
                const auto x=b->x-a->x,y=b->y-a->y,len=std::hypot(x,y);
                if (len>40) {
                    const float u=x/len,v=y/len,l=(a->x+b->x)*.5f,h=(a->y+b->y)*.5f;
                    draw.AddTriangleFilled({l+7*u,h+7*v},{l-5*u-6*v,h-5*v+6*u},{l-5*u+6*v,h-5*v-6*u},ink);
                }
            }
            circle(e.a,ink); circle(e.b,ink);
            if (!ok && stage.contains("position")) {
                const auto& p=stage.at("position");
                if (auto q=project({p[0].get<double>(),p[1].get<double>(),p[2].get<double>()}))
                    draw.AddCircle(*q,12,fault_ink,24,3.f);
            }
        }
        const auto color=report.at("clear")==true?clear_ink:fault_ink;
        const auto name=f.walks.at(ui.walk).name+"    /    "+(ui.storey.empty()?"Ensemble":ui.storey);
        door_tag(draw,{rect.x+rect.width*.5f,rect.y+rect.height-42},color,name.c_str(),17);
        return false;
    }

    void construction_inspector(const Scene& scene) {
        auto& ui=freight;
        const auto& f=*scene.plan->facility;
        const auto& def=scene.plan->definition;
        ImGui::Spacing();
        section_title("Construction");
        if (!f.walks.empty()) circulation_inspector(scene);
        ImGui::Checkbox("Tous les plafonds",&ui.roofs);
        if (!f.stairs.empty()) {
            if (f.stairs.size()>1) {
                ImGui::SetNextItemWidth(-1);
                if (ImGui::BeginCombo("##flight-of-stairs",f.stairs[ui.stair].id.c_str())) {
                    for (std::size_t j=0;j<f.stairs.size();++j)
                        if (ImGui::Selectable(f.stairs[j].id.c_str(),ui.stair==j)) {
                            ui.stair=j;ui.parameter=f.stairs[j].id;ui.coordinate=f.stairs[j].first.y;
                        }
                    ImGui::EndCombo();
                }
            }
            const auto& stair=f.stairs[ui.stair];
            if (cyui::ghostButton("Escalier 3D")) {
                ui.exploded=false;
                ui.cut=false;
                ui.roofs=false;
                freight_camera(stair.first+glm::dvec3(stair.tread*stair.steps*.5,0,stair.rise*stair.steps*.72),-2.05f,1.26f,21);
            }
            ImGui::SameLine();
            if (cyui::ghostButton("Coupe verticale")) {
                ui.exploded=false;
                ui.cut=!ui.cut;
                ui.coordinate=stair.first.y;
            }
            if (ui.cut) {
                float value=static_cast<float>(ui.coordinate);
                ImGui::SetNextItemWidth(-1);
                if (ImGui::SliderFloat("##section-plane",&value,static_cast<float>(stair.first.y-stair.width),
                    static_cast<float>(stair.first.y+stair.width),"Y  %.2f m")) ui.coordinate=value;
            }
            const auto& report=ui.checks.at("stairs")[ui.stair];
            const bool clear=report.at("clear").get<bool>();
            ImGui::TextColored(cyui::vec(clear ? clear_ink : fault_ink),"%s",
                clear?"Paliers et hauteur libre vérifiés":report.value("code","").c_str());
            ImGui::Text("%d marches de %.3f m",stair.steps,stair.rise);
            ImGui::Text("Giron %.3f m   /   Échappée %.2f m",stair.tread,stair.headroom);
        }
        ImGui::Spacing();
        ImGui::Separator();
        if (f.levels.size()>1) {
            if (ImGui::Checkbox("Vue éclatée",&ui.exploded) && ui.exploded) {
                ui.storey.clear();
                ui.cut=false;
            }
            if (ui.exploded) {
                ImGui::SameLine();
                ImGui::SetNextItemWidth(-1);
                ImGui::SliderFloat("##level-spacing",&ui.separation,.25f,12.f,"%.2f m");
                ImGui::TextDisabled("Décalage visuel uniquement");
            }
        }
        section_title("Paramètres");
        const auto collections={"reservations","rooms","levels","slabs","profiles","links","nodes","walls","openings","walks","routes"};
        if (ui.parameter.empty() && !f.stairs.empty()) ui.parameter=f.stairs.front().id;
        ImGui::SetNextItemWidth(-1);
        if (ImGui::BeginCombo("##element",ui.parameter.empty()?"Élément":ui.parameter.c_str())) {
            for (auto key : collections) if (def.contains(key)) for (const auto& item : def.at(key)) {
                const auto id=item.at("id").get<std::string>();
                if (ImGui::Selectable(id.c_str(),ui.parameter==id)) ui.parameter=id;
            }
            ImGui::EndCombo();
        }
        for (auto collection : collections) if (def.contains(collection)) for (const auto& item : def.at(collection)) if (item.at("id")==ui.parameter) {
            for (const auto& [key,title] : {std::pair{"height","Hauteur (m)"},{"steps","Marches"},{"headroom","Échappée (m)"},
                {"elevation","Niveau Z (m)"},{"width","Largeur (m)"},{"thickness","Épaisseur (m)"},{"x","X (m)"},{"y","Y (m)"},
                {"z","Décalage Z (m)"},{"sill","Allège (m)"},{"center_from_start","Centre (m)"},{"seconds","Durée (s)"},
                {"extension","Prolongement (m)"},{"trim_x","Demi-table X (m)"},{"trim_y","Demi-table Y (m)"}})
                facility_field(scene,item,key,title);
            if (std::string_view(collection)=="links") {
                auto link=item;
                if (!link.contains("offset")) link["offset"]=0.;
                facility_field(scene,link,"offset","Décalage Z (m)");
                bool enabled=item.value("enabled",true);
                if (ImGui::Checkbox("En service",&enabled))
                    invoke("plan.apply",{{"expected_revision",scene.revision},
                        {"changes",Json::array({{{"id",ui.parameter},{"enabled",enabled}}})}});
            }
            if (item.contains("bounds")) {
                auto bounds=item.at("bounds");
                for (int i=0;i<4;++i) {
                    const char* names[]={"X min","Y min","X max","Y max"};
                    double value=bounds[i].get<double>();
                    ImGui::SetNextItemWidth(100);
                    if (ImGui::InputDouble(names[i],&value,0,0,"%.2f",ImGuiInputTextFlags_EnterReturnsTrue)) {
                        bounds[i]=value;
                        invoke("plan.apply",{{"expected_revision",scene.revision},
                            {"changes",Json::array({{{"id",ui.parameter},{"bounds",bounds}}})}},"Emprise recalculée");
                    }
                }
            }
        }
        ImGui::TextDisabled("Entrée pour appliquer");
        ImGui::Separator();
        section_title("Réservations");
        for (const auto& cut : f.cuts) ImGui::Text("%s  /  %s",cut.value("slab","").c_str(),cut.value("reservation","").c_str());
    }

    bool facility_inspector(const Scene& scene) {
        auto& ui=freight;
        const auto& f=*scene.plan->facility;
        if (f.deliveries.empty()) {
            construction_inspector(scene);
            return true;
        }
#ifdef MESHSHADE_RADIAL_LAYOUT
        if (f.station) {
            station_tabs(scene);
            if (ui.panel==3) {station_inspector(scene);return true;}
            if (ui.panel==4) {flight_inspector(scene);return true;}
        }
#endif
        const float third=(ImGui::GetContentRegionAvail().x-6)/3;
        const char* labels[]={"Desserte","Structure","Porte"};
        if (!f.station) for (int i=0;i<3;++i) {
            if (i) ImGui::SameLine(0,3);
            if (underline_tab(labels[i],ui.panel==i,{third,28})) {
                ui.panel=i;
                ui.playing=ui.follow=ui.cut=door_section=false;
                door_tools=door_guides=true;
                if (i==2) {
                    const auto& b=f.deliveries[ui.destination].bay;
                    invoke("object.select",{{"id",b.object}});
                    freight_camera(b.world(b.centre,0,(b.sill+b.head)*.5),-1.570796f,0,passage_distance(b));
                }
            }
        }
        if (ui.panel==1) {
            construction_inspector(scene);
            return true;
        }
        ImGui::Spacing();
        ImGui::SetNextItemWidth(-1);
        if (ImGui::BeginCombo("##route",f.deliveries[ui.destination].name.c_str())) {
            for (std::size_t i=0;i<f.deliveries.size();++i) if (ImGui::Selectable(f.deliveries[i].name.c_str(),ui.destination==i)) {
                const auto& trip=f.deliveries[i];
                ui.destination=i;
                ui.seconds=0;
                ui.playing=false;
                door_fault=false;
                invoke("object.select",{{"id",trip.bay.object}});
                if (ui.panel==2) freight_camera(trip.bay.world(trip.bay.centre,0,(trip.bay.sill+trip.bay.head)*.5),
                    glm::radians(float(trip.bay.yaw)-90.f),0,passage_distance(trip.bay));
                else freight_camera(trip.legs.front().a+glm::dvec3(10,0,1),-1.38f,.67f,37);
            }
            ImGui::EndCombo();
        }
        if (ui.panel==2) return false;
        const auto& trip=f.deliveries[ui.destination];
        const auto& check=ui.checks.at("routes")[ui.destination];
        const bool ok=check.at("clear").get<bool>();
        ImGui::TextColored(cyui::vec(ok?clear_ink:fault_ink),"%s",ok?"Trajet libre":"Trajet bloqué");
        if (!ok) {
            const auto& issue=check.at("first");
            ImGui::TextWrapped("%s  /  %s",issue.value("link","").c_str(),issue.value("obstacle","").c_str());
            if (cyui::ghostButton("Cadrer le premier conflit")) {
                ui.seconds=issue.at("progress").get<double>()*trip.duration;
                ui.playing=false;
                ui.follow=true;
                if (issue.at("object")!=0) invoke("object.select",{{"id",issue.at("object")}});
            }
        }
        if (cyui::primaryButton(ui.playing?"Pause":"Lancer")) {
            if (ui.seconds>=trip.duration) ui.seconds=0;
            ui.playing=!ui.playing;
            if (ui.playing) ui.follow=true;
            ui.last=glfwGetTime();
        }
        ImGui::SameLine();
        if (cyui::ghostButton("Début")) {ui.playing=false;ui.seconds=0;}
        ImGui::SameLine();
        if (cyui::ghostButton("Arrivée")) {ui.playing=false;ui.seconds=trip.duration;ui.follow=true;}
        float time=static_cast<float>(ui.seconds);
        ImGui::SetNextItemWidth(-1);
        if (ImGui::SliderFloat("##course",&time,0,static_cast<float>(trip.duration),"%.2f s")) {
            ui.playing=false;
            ui.seconds=time;
        }
        ImGui::Checkbox("Suivre la charge",&ui.follow);
        ImGui::SameLine();
        ImGui::Checkbox("Repères",&ui.guides);
        if (cyui::ghostButton("Vue du trajet")) {
            const auto a=trip.legs.front().a,b=leg_point(trip,trip.legs.size()-1,trip.legs.back().b);
            freight_camera((a+b)*.5,glm::radians(float(trip.bay.yaw))-1.62f,1.11f,std::min(farthest_view,static_cast<float>(glm::distance(a,b)*1.32)));
        }
        ImGui::SameLine();
        bool open=trip.open;
        if (ImGui::Checkbox("Porte ouverte",&open))
            invoke("plan.apply",{{"expected_revision",scene.revision},{"changes",Json::array({{{"id",trip.bay.opening},{"open",open}}})}});
        const auto p=freight_pose(trip,ui.seconds);
        ImGui::Separator();
        ImGui::Text("X %.2f    Y %.2f    Z %.2f",p.origin.x,p.origin.y,p.origin.z);
        ImGui::Text("Pente %+.2f %%   /   Cap %.1f°",std::tan(p.pitch)*100,glm::degrees(p.heading));
        ImGui::Spacing();
        section_title("Étapes");
        for (std::size_t i=0;i<trip.legs.size();++i) {
            const auto& e=trip.legs[i];
            const auto& stage=check.at("stages")[i];
            const bool conflict=stage.at("clear")==false;
            if (conflict) ImGui::PushStyleColor(ImGuiCol_Text,cyui::vec(fault_ink));
            const auto name=(conflict?"!  ":"")+e.name;
            if (ImGui::Selectable(name.c_str(),p.leg==i)) {
                ui.seconds=e.kind=="receive"?e.end:e.kind=="shift" && i+2==trip.legs.size()?e.end:(e.begin+e.end)*.5;
                ui.follow=true; ui.playing=false;
            }
            if (conflict) ImGui::PopStyleColor();
        }
        ImGui::Spacing();
        ImGui::TextDisabled("Durée de démonstration   %.1f s",trip.duration);
        return true;
    }
    bool facility_overlay(const ViewRect& rect,const ViewCamera& view,const Scene& scene) {
        const auto& ui=freight;
        const auto& f=*scene.plan->facility;
        auto& draw=*ImGui::GetWindowDrawList();
#ifdef MESHSHADE_RADIAL_LAYOUT
        if (f.station && ui.panel>=3) return station_overlay(rect,view,*f.station,draw);
#endif
        const float cx=rect.x+rect.width*.5f,cy=rect.y+rect.height*.5f;
        if (ui.panel==1 && ui.cut && !f.stairs.empty() && ui.segments.is_array()) {
            const auto& stair=f.stairs[ui.stair];
            const auto end=stair.first+glm::dvec3(stair.tread*stair.steps,0,stair.rise*stair.steps);
            const auto mid=(stair.first+end)*.5;
            const auto scale=std::min(rect.width*.87/(end.x-stair.first.x+7),rect.height*.69/(end.z-stair.first.z+5));
            const auto project=[&](double x,double z) {
                return ImVec2{cx+static_cast<float>((x-mid.x)*scale),cy-static_cast<float>((z-mid.z-.75)*scale)};
            };
            draw.AddRectFilled({rect.x,rect.y},{rect.x+rect.width,rect.y+rect.height},IM_COL32(29,38,51,255));
            for (float j=0;j<rect.width*.5f;j+=static_cast<float>(scale)) for (float s : {-1.f,1.f})
                draw.AddLine({cx+s*j,rect.y},{cx+s*j,rect.y+rect.height},IM_COL32(51,62,76,255));
            for (int j=-3;j<12;++j) {
                auto p=project(mid.x,stair.first.z+j);
                draw.AddLine({rect.x,p.y},{rect.x+rect.width,p.y},IM_COL32(51,62,76,255));
            }
            const auto coord=[&](const Json& v){return project(v[0].get<double>(),v[2].get<double>());};
            for (const auto& line : ui.segments) {
                const bool selected=line.at("component")==stair.id;
                draw.AddLine(coord(line.at("a")),coord(line.at("b")),selected?lane_ink:paper_ink,selected?2.7f:1.6f);
            }
            const bool clear=ui.checks.at("stairs")[ui.stair].at("clear")==true;
            const auto ink=clear?clear_ink:fault_ink;
            if (std::abs(ui.coordinate-stair.first.y)<stair.width*.5) {
                for (int i=0;i<stair.steps;++i) {
                    const double x=stair.first.x+i*stair.tread,z=stair.first.z+(i+1)*stair.rise;
                    draw.AddRectFilled(project(x,z+stair.headroom),project(x+stair.tread,z),cyui::alpha(ink,.11f));
                    draw.AddLine(project(x,z+stair.headroom),project(x+stair.tread,z+stair.headroom),ink,2);
                }
                char title[128];
                std::snprintf(title,sizeof title,"Hauteur requise   %.2f m",stair.headroom);
                door_tag(draw,project(mid.x,mid.z+stair.headroom+1.05),ink,title);
            }
            char text[128];
            std::snprintf(text,sizeof text,"COUPE   Y %.2f m      /      %s      /      %d marches",ui.coordinate,stair.id.c_str(),stair.steps);
            door_tag(draw,{cx,rect.y+85},paper_ink,text,18);
            std::snprintf(text,sizeof text,"Départ   %.2f m      /      Arrivée   %.2f m      /      Grille 1 m",stair.first.z,end.z);
            door_tag(draw,{cx,rect.y+rect.height-45},ink,text,17);
            return true;
        }
        if (ui.panel==1) return circulation_overlay(rect,view,f,draw);
        if (ui.panel!=0 || !ui.guides || f.deliveries.empty()) return false;
        const auto& trip=f.deliveries[ui.destination];
        const auto pose=freight_pose(trip,ui.seconds);
        const auto& report=ui.checks.at("routes")[ui.destination];
        const auto screen=[&](glm::dvec3 pt) {return view_point(rect,view,vec3(pt)+vec3(0,0,.19f));};
        for (std::size_t i=0;i<trip.legs.size();++i) {
            const auto& e=trip.legs[i];
            const auto a=screen(leg_point(trip,i,e.a)),b=screen(leg_point(trip,i,e.b));
            const auto color=report.at("stages")[i].at("clear")==true?lane_ink:fault_ink;
            if (a && b) draw.AddLine(*a,*b,cyui::alpha(color,.85f),i==pose.leg?3.f:1.6f);
            if (b) draw.AddCircleFilled(*b,4,color);
        }
        if (const auto dot=screen(pose.origin)) {
            draw.AddCircle(*dot,8,paper_ink,24,2);
            draw.AddCircleFilled(*dot,4,lane_ink);
        }
        if (report.contains("first")) {
            const auto& issue=report.at("first");
            const double time=issue.at("progress").get<double>()*trip.duration;
            if (std::abs(time-ui.seconds)<.15) {
                // Outline the tested envelope. A millimetric obstacle can be
                // subpixel or hidden behind the container even at contact.
                const auto& p=trip.bay;
                const double c=std::cos(pose.pitch),s=std::sin(pose.pitch);
                const auto corner=[&](int i) {
                    const double x=(i&1)?p.half_width:-p.half_width;
                    const double y=(i&2)?p.half_depth:-p.half_depth;
                    const double z=(i&4)?p.top:p.bottom;
                    return view_point(rect,view,vec3(pose.origin+rotate_z({c*x-s*z,y,s*x+c*z},pose.heading)));
                };
                for (int i=0;i<8;++i) for (int bit : {1,2,4}) if (!(i&bit)) {
                    const auto a=corner(i),b=corner(i|bit);
                    if (a && b) draw.AddLine(*a,*b,fault_ink,1.8f);
                }
                const auto id=issue.at("object").get<std::uint64_t>();
                const auto obj=std::ranges::find(scene.objects,id,&Object::id);
                if (obj!=scene.objects.end()) if (auto q=view_point(rect,view,obj->position)) {
                    draw.AddCircle(*q,10,fault_ink,24,2.5f);
                    const ImVec2 label{q->x+55,q->y-65};
                    draw.AddLine(*q,label,fault_ink,2.f);
                    door_tag(draw,label,fault_ink,issue.at("obstacle").get<std::string>().c_str());
                }
            }
        }
        char caption[160];
        std::snprintf(caption,sizeof caption,"%s    /    %s    /    Z %.2f m",trip.name.c_str(),
            ui.seconds>=trip.duration?"Réception":trip.legs[pose.leg].name.c_str(),pose.origin.z);
        door_tag(draw,{cx,rect.y+85},paper_ink,caption,18);
        const float left=rect.x+55,right=rect.x+rect.width-96,y=rect.y+rect.height-40;
        draw.AddRectFilled({left-18,y-25},{right+18,y+21},panel_ink,7);
        const auto x=[&](double seconds){return left+static_cast<float>(seconds/trip.duration)*(right-left);};
        for (std::size_t i=0;i<trip.legs.size();++i) {
            const auto& e=trip.legs[i];
            const auto ink=report.at("stages")[i].at("clear")==false?fault_ink:i<=pose.leg?lane_ink:IM_COL32(92,112,130,255);
            draw.AddRectFilled({x(e.begin)+1,y-2},{x(e.end)-1,y+2},ink);
            draw.AddCircleFilled({x(e.begin),y},4,ink);
        }
        draw.AddCircleFilled({x(ui.seconds),y},7,paper_ink);
        if (ImGui::IsWindowHovered() && ImGui::IsMouseHoveringRect({left-12,y-22},{right+12,y+20})) {
            ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
            if (ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
                freight.seconds=std::clamp((ImGui::GetIO().MousePos.x-left)/(right-left),0.f,1.f)*trip.duration;
                freight.playing=false;
            }
            return true;
        }
        return false;
    }
