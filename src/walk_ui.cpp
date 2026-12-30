// SPDX-License-Identifier: GPL-3.0-or-later
#include "walk.hpp"
#include "walk_layout.hpp"
#include "walk_lining_math.hpp"
#include <imgui.h>
#include <cyui/Core.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cctype>
#include <utility>

namespace meshshade {
namespace {
using XY=Walk::XY;
constexpr ImU32 white=IM_COL32(239,247,247,255), muted=IM_COL32(171,197,205,255),
    teal=IM_COL32(95,235,207,255), amber=IM_COL32(255,191,79,255),
    card=IM_COL32(10,25,34,237), edge=IM_COL32(144,200,212,68);

std::string level(double z) {
    char buf[32];
    std::snprintf(buf,sizeof(buf),z>0 ? "+%.2f" : "%.2f",z);
    std::string value=buf;
    while (value.ends_with('0')) value.pop_back();
    if (value.ends_with('.')) value.pop_back();
    std::ranges::replace(value,'.',',');
    return value+" m";
}

std::string fold(const std::string& value) {
    std::string out;
    for (std::size_t i=0;i<value.size();++i) {
        auto c=static_cast<unsigned char>(value[i]);
        if (c==195 && i+1<value.size()) {
            auto k=static_cast<unsigned char>(value[++i]) & 31;
            out+="aaaaaaaceeeeiiiidnoooooxouuuuyty"[k];
        } else if (c<128 && std::isalnum(c)) out+=char(std::tolower(c));
    }
    return out;
}

void box(ImDrawList* draw, float x,float y,float w,float h) {
    draw->AddRectFilled({x,y},{x+w,y+h},card,12);
    draw->AddRect({x,y},{x+w,y+h},edge,12);
}
void label(ImDrawList* d, float x, float y, const std::string& text, ImU32 tone=white, float size=16, bool bold=false) {
    d->AddText(bold ? cyui::boldFont() : cyui::uiFont(),size,{x,y},tone,text.c_str());
}
bool button(const char* title, float width, bool accent=false, float height=34) {
    if (accent) {
        ImGui::PushStyleColor(ImGuiCol_Button,teal);
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered,IM_COL32(159,255,225,255));
        ImGui::PushStyleColor(ImGuiCol_ButtonActive,IM_COL32(66,206,173,255));
        ImGui::PushStyleColor(ImGuiCol_Text,IM_COL32(6,37,42,255));
    }
    const bool clicked=ImGui::Button(title,{width,height});
    if (accent) ImGui::PopStyleColor(4);
    return clicked;
}
void window(const char* id,float x,float y,float w,float h) {
    ImGui::SetNextWindowPos({x,y});
    ImGui::SetNextWindowSize({w,h});
    ImGui::Begin(id,nullptr,ImGuiWindowFlags_NoDecoration|ImGuiWindowFlags_NoMove|
        ImGuiWindowFlags_NoSavedSettings|ImGuiWindowFlags_NoNav|ImGuiWindowFlags_NoScrollWithMouse);
}
bool filter(const char* id, const char* all, const std::vector<std::string>& values,int& selected,float width) {
    bool changed=false;
    ImGui::SetNextItemWidth(width);
    if (ImGui::BeginCombo(id,selected ? values[selected-1].c_str() : all)) {
        for (int i=0;i<=int(values.size());++i) {
            if (ImGui::Selectable(i ? values[i-1].c_str() : all, i==selected)) { selected=i; changed=true; }
        }
        ImGui::EndCombo();
    }
    return changed;
}

void destinations(Walk& walk, ImVec2 size) {
    const float w=std::min(590.f,size.x-40), h=std::min(682.f,size.y-52);
    auto* overlay=ImGui::GetBackgroundDrawList();
    overlay->AddRectFilled({0,0},size,IM_COL32(1,10,18,126));
    window("##walklist",(size.x-w)*.5f,(size.y-h)*.5f,w,h);
    ImGui::PushFont(cyui::boldFont(),23);
    ImGui::TextUnformatted("Destinations");
    ImGui::PopFont();
    ImGui::SameLine(w-109);
    if (button("Fermer",94,false,29)) walk.picker=false;
    if (std::exchange(walk.focus_search,false)) ImGui::SetKeyboardFocusHere();
    ImGui::SetNextItemWidth(-1);
    bool changed=ImGui::InputTextWithHint("##find","Chercher un lieu, un bras ou une cabine",walk.search,sizeof(walk.search),
                                         ImGuiInputTextFlags_AutoSelectAll);
    const bool enter=ImGui::IsItemFocused() && ImGui::IsKeyPressed(ImGuiKey_Enter,false);
    const auto query=fold(walk.search);
    changed|=filter("##zone","Tous les secteurs",walk.zones,walk.zone,(w-36)*.5f);
    ImGui::SameLine();
    changed|=filter("##kind","Tous les usages",walk.kinds,walk.kind,(w-36)*.5f);
    std::vector<int> matches;
    for (int i=0;i<int(walk.places.size());++i) {
        const auto& p=walk.places[i];
        if ((walk.zone && p.zone!=walk.zones[walk.zone-1]) || (walk.kind && p.kind!=walk.kinds[walk.kind-1])) continue;
        if (!query.empty() && fold(p.name+" "+p.zone+" "+p.kind).find(query)==std::string::npos) continue;
        matches.push_back(i);
    }
    ImGui::TextColored(ImGui::ColorConvertU32ToFloat4(muted),"%d %s   /   Entrée pour guider vers le premier résultat",int(matches.size()),matches.size()==1?"lieu":"lieux");
    ImGui::Separator();
    ImGui::BeginChild("##walk-results",{0,-1});
    if (changed) ImGui::SetScrollY(0);
    if (matches.empty()) ImGui::TextUnformatted("Aucun lieu trouvé. Modifier la recherche ou les filtres.");
    ImGuiListClipper clipper;
    clipper.Begin(int(matches.size()),64);
    int guide=enter && !matches.empty() ? matches.front() : -1, jump=-1;
    while (clipper.Step()) for (int i=clipper.DisplayStart;i<clipper.DisplayEnd;++i) {
        int id=matches[i];
        ImGui::PushID(id);
        const auto& place=walk.places[id];
        const auto p=ImGui::GetCursorScreenPos();
        auto* draw=ImGui::GetWindowDrawList();
        const auto width=ImGui::GetContentRegionAvail().x;
        draw->PushClipRect(p,{p.x+width-206,p.y+59},true);
        label(draw,p.x+3,p.y+6,place.name,white,17,true);
        label(draw,p.x+3,p.y+31,place.zone+"   /   "+place.kind+"   /   "+level(place.at.z),muted,14);
        draw->PopClipRect();
        draw->AddLine({p.x,p.y+59},{p.x+width,p.y+59},edge);
        ImGui::SetCursorScreenPos({p.x+width-199,p.y+10});
        if (button("Guider",86,true)) guide=id;
        ImGui::SameLine();
        if (button("Sur place",102)) jump=id;
        ImGui::SetCursorScreenPos({p.x,p.y+56});
        ImGui::Dummy({1,0});
        ImGui::PopID();
    }
    ImGui::EndChild();
    ImGui::End();
    if (guide>=0) { walk.picker=false; walk.guide(guide,false); }
    if (jump>=0) { walk.picker=false; walk.jump(jump); }
}

// Local north-up map at 3.2 px/m. Sample the collision grid and coalesce horizontal runs.
void minimap(const Walk& w, ImDrawList* d,float x,float y) {
    constexpr int radius=94;
    constexpr double scale=3.2;
    const auto pos=[&](XY v) { return ImVec2{x+float((v.x-w.here.xy.x)*scale),y-float((v.y-w.here.xy.y)*scale)}; };
    box(d,x-radius-10,y-radius-10,2*radius+20,2*radius+20);
    d->PushClipRect({x-radius,y-radius},{x+radius,y+radius},true);
    for (int j=-radius;j<radius;j+=2) {
        int first=-radius;
        for (int i=-radius;i<=radius;i+=2) {
            if (i<radius && w.map.open(w.map.cell(w.here.xy+XY(i,-j)/scale),w.here.z)) continue;
            if (i>first) d->AddRectFilled({x+first,y+j},{x+i,y+j+2},IM_COL32(56,85,96,255));
            first=i+2;
        }
    }
    if (w.ride.lift<0) {
        ImVec2 prev{x,y};
        for (auto v:w.path) { d->AddLine(prev,pos(v),amber,3); prev=pos(v); }
        if (!w.path.empty()) d->AddCircleFilled(prev,5,amber);
        for (auto& l:w.lifts) {
            const int j=l.find(w.here.region);
            if (j<0) continue;
            auto p=pos(l.stops[j].xy);
            d->AddRectFilled({p.x-7,p.y-7},{p.x+7,p.y+7},amber,3);
            d->AddRectFilled({p.x-4,p.y-4},{p.x+4,p.y+4},card,1);
        }
    }
    const XY f(std::cos(w.yaw),std::sin(w.yaw)), s(-f.y,f.x);
    d->AddTriangleFilled(pos(w.here.xy+f*10.+s*7.),pos(w.here.xy+f*10.-s*7.),{x,y},IM_COL32(113,255,219,57));
    d->AddTriangleFilled(pos(w.here.xy+f*3.1),pos(w.here.xy-f*2.1+s*1.9),pos(w.here.xy-f*2.1-s*1.9),teal);
    label(d,x+74,y-90,"N",white,14,true);
    d->AddLine({x-85,y+83},{x-53,y+83},white,2);
    label(d,x-49,y+75,"10 m",white,13);
    d->PopClipRect();
}
// Shared by the hull list, map pin, protected passages and magnifier.
// Pick the unit before formatting so adjacent scales never show 0.00.
struct LiningDimension {
    double value;
    const char* unit;
    // Keep the significant fraction of a qm on the map and in the loupe.
    int decimals(int usual=3) const {
        if (!(value>0. && value<1.-1.e-10)) return usual;
        int digits=48;
        for (double scale:{1.e45,1.e42,1.e39,1.e36,1.e33,1.e30,1.e27,1.e24,1.e21,1.e18}) {
            const double ticks=value*scale;
            if (ticks<.999999 || std::abs(ticks-std::round(ticks))>std::max(1.e-5,ticks*2.e-15))
                return digits;
            digits-=3;
        }
        const auto ticks15=value*1.e15;
        if (ticks15<.999999 || std::abs(ticks15-std::round(ticks15))>1.e-5) return 18;
        const auto tinyTicks=value*1.e12;
        if (tinyTicks<.999999 || std::abs(tinyTicks-std::round(tinyTicks))>1.e-5) return 15;
        const auto fineTicks=value*1.e9;
        if (fineTicks<.999999 || std::abs(fineTicks-std::round(fineTicks))>1.e-5) return 12;
        const auto ticks=value*1.e6;
        if (ticks<.999999 || std::abs(ticks-std::round(ticks))>1.e-5) return 9;
        const auto milli=value*1000.;
        return milli<.999999 || std::abs(milli-std::round(milli))>1.e-7?6:3;
    }
};
LiningDimension liningDimension(double mm) {
    constexpr const char* labels[]={"mm","µm","nm","pm","fm","am","zm","ym","rm","qm"};
    unsigned k=0;
    while (mm>0. && mm<1.-1.e-10 && k+1<std::size(labels)) {mm*=1000.;++k;}
    return {mm,labels[k]};
}
} // namespace

#include "walk_layout_ui.inl"
#include "walk_contour_ui.inl"
#include "walk_levels_ui.inl"

ViewCamera Walk::display(double dt) {
    auto& io=ImGui::GetIO();
    const auto size=io.DisplaySize;
    const auto pressed=[](ImGuiKey key){return ImGui::IsKeyPressed(key,false);};
    const auto down=[](ImGuiKey key){return ImGui::IsKeyDown(key);};
    auto* d=ImGui::GetBackgroundDrawList();
    const bool small=size.x<1050 || size.y<620;
    const auto toggle_doors=[&] {
        if (door_index>=0) { door_index=-1; return; }
        double nearest=1e30;
        for (int i=0;i<int(doors.size());++i) {
            double distance=glm::distance(doors[i].centre,glm::dvec3(here.xy,here.z));
            if (distance<nearest) { door_index=i; nearest=distance; }
        }
        hud=true;
    };
    const auto open_list=[&] {
        if (ride.lift>=0) return;
        following=false; hud=true; picker=focus_search=true;
    };
    const auto toggle_layout=[&] {
        furnishing=!furnishing;
        if (furnishing) {
            door_index=-1; hud=true; following=resume=false; nearby_items.clear();
        }
    };
    auto toggle_levels=[&] {
        building_panel=!building_panel;
        outline={};
        if (building_panel) {
            door_index=-1; hud=true; following=resume=furnishing=false;
            edit_error.clear(); structure_name[0]=0;
        }
    };
    if (layout && layout->building && !picker && ride.lift<0 && pressed(ImGuiKey_F6)) toggle_levels();
    const bool wallsKey=layout && layout->building && layout->building->envelope && pressed(ImGuiKey_F8);
    if (layout && layout->building && !picker && ride.lift<0 && (pressed(ImGuiKey_F7) || wallsKey)) {
        if (!outline.level.empty() && outline.walls==wallsKey) toggle_levels();
        else {
            std::string chosenDeck;
            double best=1.e6;
            auto& b=*layout->building;
            for (auto& [id,v]:b.items.items()) if (v.contains("contours") || (wallsKey && v.at("type")=="level")) {
                double gap=std::abs(b.z(id)-here.z);
                if (building_panel && structure_key==id) gap=-1;
                if (gap<best) { best=gap; chosenDeck=id; }
            }
            if (!chosenDeck.empty()) {
                if (!building_panel) toggle_levels();
                PlanEdit next;
                if (outline.level==chosenDeck) {
                    next.center=outline.center; next.scale=outline.scale; next.ring=outline.ring; next.vertex=outline.vertex;
                }
                outline=next; outline.level=structure_key=chosenDeck; outline.walls=wallsKey;
                shaft_tab=false; structure_name[0]=0; edit_error.clear();
            }
        }
    }
    if (layout && !picker && ride.lift<0 && pressed(ImGuiKey_F5)) { outline={}; building_panel=false; toggle_layout(); }
    if (building_panel) {
        if (pressed(ImGuiKey_Escape)) {
            if (outline.sculpture.show) {outline.sculpture.show=outline.sculpture.drag=false;}
            else if (outline.shaping) {outline.shaping=outline.sculptDrag=false;}
            else if (outline.drawing) { outline.drawing=false; outline.points.clear(); }
            else if (!outline.level.empty()) outline={};
            else building_panel=false;
        }
        if (outline.level.empty() && !ImGui::IsWindowHovered(ImGuiHoveredFlags_AnyWindow) && ImGui::IsMouseDragging(1)) {
            yaw-=io.MouseDelta.x*.004;
            pitch=std::clamp(pitch-io.MouseDelta.y*.004,-1.47,1.47);
        }
    } else if (furnishing) {
        if (pressed(ImGuiKey_Escape)) furnishing=false;
        if (!ImGui::IsWindowHovered(ImGuiHoveredFlags_AnyWindow) && ImGui::IsMouseDragging(1)) {
            yaw-=io.MouseDelta.x*.004;
            pitch=std::clamp(pitch-io.MouseDelta.y*.004,-1.47,1.47);
        }
    } else if (picker) {
        if (pressed(ImGuiKey_Escape)) picker=false;
    } else {
        if (pressed(ImGuiKey_Escape)) {
            if (door_index>=0) door_index=-1;
            else if (target>=0 || !status.empty()) cancel();
            else if (!hud) hud=true;
            else exit=true;
        }
        if (pressed(ImGuiKey_H)) hud=!hud;
        if (pressed(ImGuiKey_F4) && !io.KeyAlt) toggle_doors();
        if (pressed(ImGuiKey_Home)) reset();
        if (pressed(ImGuiKey_M)) open_list();
        if (pressed(ImGuiKey_Space) && target>=0 && !arrived && ride.lift<0) guide(target,!following);
        if (!ImGui::IsWindowHovered(ImGuiHoveredFlags_AnyWindow) && !ImGui::IsAnyItemActive() &&
            (ImGui::IsMouseDragging(0) || ImGui::IsMouseDragging(1))) {
            yaw-=io.MouseDelta.x*.004;
            pitch=std::clamp(pitch-io.MouseDelta.y*.004,-1.47,1.47);
        }
        yaw+=dt*1.85*(int(down(ImGuiKey_LeftArrow))-int(down(ImGuiKey_RightArrow)));
        const int forward=int(down(ImGuiKey_W)||down(ImGuiKey_Z)||down(ImGuiKey_UpArrow))-int(down(ImGuiKey_S)||down(ImGuiKey_DownArrow));
        const int side=int(down(ImGuiKey_D))-int(down(ImGuiKey_A)||down(ImGuiKey_Q));
        if (!picker) tick(dt,io.KeyCtrl ? XY{} : XY(forward,side),io.KeyShift);
    }
    if (!hud) return camera(size.x/size.y);
    ImGui::PushStyleColor(ImGuiCol_WindowBg,card);
    ImGui::PushStyleColor(ImGuiCol_Border,edge);
    ImGui::PushStyleColor(ImGuiCol_Text,white);
    ImGui::PushStyleColor(ImGuiCol_Button,IM_COL32(41,68,79,255));
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered,IM_COL32(63,97,109,255));
    ImGui::PushStyleColor(ImGuiCol_ButtonActive,IM_COL32(34,98,93,255));
    ImGui::PushStyleColor(ImGuiCol_FrameBg,IM_COL32(27,52,63,255));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding,12);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize,1);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding,{14,12});
    ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding,6);
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding,{10,8});
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing,{8,8});
    ImGui::PushFont(cyui::uiFont(),16);
    if (building_panel && !outline.level.empty() && (!layout->building->items.contains(outline.level) ||
        (outline.walls && !layout->building->envelope))) outline={};
    if (building_panel && !outline.level.empty()) contour_panel(size.x,size.y);
    else if (picker) destinations(*this,size);
    else {
        const Place* nearest=nullptr;
        double best=1e9;
            for (auto& p:places) if (p.active && p.at.region==here.region) {
            double distance=glm::distance(p.at.xy,here.xy);
            if (p.area && distance>6) distance=6+(distance-6)*.18;
            if (distance<best) { nearest=&p; best=distance; }
        }
        const int lift=nearby();
        std::string zone_name=nearest ? nearest->zone : name;
        std::string location=nearest ? nearest->name : source;
        if (lift>=0) { zone_name=lifts[lift].zone; location="Ascenseur "+lifts[lift].name; }
        if (ride.lift>=0) { zone_name=lifts[ride.lift].zone; location="Ascenseur "+lifts[ride.lift].name; }
        box(d,20,20,360,87);
        label(d,38,33,name+"    /    "+zone_name+"    /    "+level(altitude),teal,15,true);
        label(d,38,56,location,white,22,true);
        label(d,38,83,layers ? "Projet synchronisé    ·    Vue à 1,68 m" : "Instantané "+source+"    ·    Vue à 1,68 m",muted,15);
        if (!building_panel && !furnishing && layout && ride.lift<0) {
            const bool narrow=size.x<1150;
            const auto span=(narrow?77.f:204.f)+(layout->building?(narrow?59.f:141.f):0.f);
            window("##walk-fit",size.x-396-span,20,span,59);
            if (button(narrow?"F5":"Aménagement   F5",narrow?48.f:175.f)) toggle_layout();
            if (layout->building) {
                ImGui::SameLine();
                if (button(narrow?"F6":"Niveaux   F6",narrow?50.f:132.f)) toggle_levels();
            }
            ImGui::End();
        }
        if (!building_panel && !furnishing && layers && ride.lift<0 && lift<0 && !doors.empty()) {
            window("##walk-edit",size.x-386,89,366,door_index>=0 ? 240.f : 56.f);
            ImGui::TextColored(ImGui::ColorConvertU32ToFloat4(teal),"%s",sync_note.c_str());
            ImGui::SameLine(248);
            if (button(door_index>=0 ? "Fermer   F4" : "Portes   F4",104,false,30)) toggle_doors();
            if (door_index>=0) {
                ImGui::Separator();
                ImGui::SetNextItemWidth(-1);
                if (ImGui::BeginCombo("##walk-door",doors[door_index].name.c_str())) {
                    for (int i=0;i<int(doors.size());++i)
                        if (ImGui::Selectable(doors[i].name.c_str(),i==door_index)) door_index=i;
                    ImGui::EndCombo();
                }
                const auto& door=doors[door_index];
                ImGui::Text("Largeur   %.2f m     /     %s",door.width,door.open?"Ouverte":"Fermée");
                if (button(door.open?"Fermer le rideau":"Ouvrir le rideau",158,true))
                    edit={{"id",door.id},{"open",!door.open}};
                ImGui::SameLine();
                if (button("- 1 m",82)) edit={{"id",door.id},{"width",door.width-1}};
                ImGui::SameLine();
                if (button("+ 1 m",82)) edit={{"id",door.id},{"width",door.width+1}};
                if (button("Annuler",158)) history=-1;
                ImGui::SameLine();
                if (button("Rétablir",172)) history=1;
                ImGui::TextColored(ImGui::ColorConvertU32ToFloat4(muted),"Modifie le projet   ·   Ctrl+S pour enregistrer");
            }
            ImGui::End();
        }
        if (!furnishing && !building_panel) {
        window("##walk-tools",size.x-386,20,366,59);
        ImGui::BeginDisabled(ride.lift>=0);
        if (button("Destinations   M",152,true)) open_list();
        ImGui::EndDisabled();
        ImGui::SameLine();
        if (button("Départ",76)) reset();
        ImGui::SameLine();
        if (button("Éditeur   F9",94)) exit=true;
        ImGui::End();
        }
        if (!small) minimap(*this,d,124,size.y-124);
        const float guide_y=119;
        if (target>=0) {
            const auto& goal=places[target];
            window("##walk-goal",20,guide_y,360,arrived ? 112.f : 136.f);
            ImGui::TextColored(ImGui::ColorConvertU32ToFloat4(amber),"%s   /   %s",goal.zone.c_str(),level(goal.at.z).c_str());
            ImGui::PushFont(cyui::boldFont(),19);
            ImGui::TextUnformatted(goal.name.c_str());
            ImGui::PopFont();
            if (arrived) {
                if (button("Destination atteinte   ·   Terminer",330,true)) cancel();
            } else {
                if (blocked) ImGui::TextUnformatted("Trajet bloqué   /   En attente");
                else if (ride.lift>=0) ImGui::Text("Vers %s",level(lifts[ride.lift].stops[ride.stop].z).c_str());
                else if (leg.lift>=0) {
                    const auto& l=lifts[leg.lift];
                    ImGui::Text("%.0f m   /   %s   /   %s",meters,l.name.c_str(),level(l.stops[leg.stop].z).c_str());
                } else ImGui::Text("%.0f m à pied sur ce pont",meters);
                ImGui::BeginDisabled(ride.lift>=0);
                if (button(blocked ? "Réessayer" : following ? "Pause   ·   Espace" : "Suivre   ·   Espace",183,true)) {
                    building_panel=furnishing=false; guide(target,!following);
                }
                ImGui::EndDisabled();
                ImGui::SameLine();
                if (button("Arrêter   Échap",138)) cancel();
            }
            ImGui::End();
            if (!path.empty()) {
                auto delta=path.front()-here.xy;
                const double a=yaw-std::atan2(delta.y,delta.x);
                const ImVec2 c{size.x*.5f,size.y-99};
                const auto tip=[&](double f,double s) {
                    return ImVec2{c.x+float(f*std::sin(a)+s*std::cos(a)),c.y+float(s*std::sin(a)-f*std::cos(a))};
                };
                d->AddCircleFilled(c,26,card);
                d->AddCircle(c,25,edge);
                d->AddTriangleFilled(tip(17,0),tip(-10,-10),tip(-10,10),amber);
                d->AddTriangleFilled(tip(-4,0),tip(-11,-10),tip(-11,10),card);
            }
        }
        if (ride.lift>=0) {
            const auto& l=lifts[ride.lift];
            window("##walk-ride",size.x-325,93,305,85);
            ImGui::Text("%s    /    %s",l.name.c_str(),level(l.stops[ride.stop].z).c_str());
            ImGui::ProgressBar(float(ride.elapsed/ride.seconds),{-1,13},"");
            ImGui::End();
        } else if (lift>=0 && !following && !furnishing && !building_panel) {
            const auto& l=lifts[lift];
            const int count=int(l.stops.size())-1;
            window("##walk-stops",size.x-325,93,305,51.f+42*((count+2)/3));
            ImGui::Text("Ascenseur   /   %s",l.name.c_str());
            int n=0;
            for (int j=int(l.stops.size())-1;j>=0;--j) if (l.stops[j].z!=here.z) {
                if (n++%3) ImGui::SameLine();
                ImGui::BeginDisabled(!l.serves(l.stops[j].z) || !map.open(map.cell(l.stops[j].xy),l.stops[j].z));
                if (button(level(l.stops[j].z).c_str(),86,lift==leg.lift && j==leg.stop)) board(lift,j);
                ImGui::EndDisabled();
            }
            ImGui::End();
        }
        if (furnishing) layout_panel(size.x,size.y);
        if (building_panel) levels_panel(size.x,size.y);
        const std::string hint=building_panel?"Clic droit   Regarder      F6   Revenir à la visite" :
            furnishing ? "Clic gauche   Sélectionner      Clic droit   Regarder" :
            !edit_error.empty() ? edit_error : !status.empty() ? status :
            (small ? "ZQSD / WASD   ·   Maj   ·   Glisser pour regarder   ·   H pour masquer" :
            layout && layout->building && layout->building->envelope ?
            "ZQSD / WASD   Marcher      Glisser   Regarder      F7   Planchers      F8   Parois et coque      H   Masquer" :
            "ZQSD / WASD   Marcher      Maj   Accélérer      Glisser   Regarder      H   Masquer");
        const auto w=ImGui::CalcTextSize(hint.c_str()).x+36;
        box(d,(size.x-w)*.5f,size.y-61,w,41);
        label(d,(size.x-w)*.5f+18,size.y-49,hint,status.empty() && edit_error.empty()?white:amber);
    }
    ImGui::PopFont();
    ImGui::PopStyleVar(6);
    ImGui::PopStyleColor(7);
    return camera(size.x/size.y);
}
} // namespace meshshade
