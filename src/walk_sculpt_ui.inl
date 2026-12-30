// SPDX-License-License-Identifier: GPL-3.0-or-later
// Inside contour_panel. Edit the uncut local mesh. Only release commits a drag.
using P3=WalkSculpt::P;
auto& u=s.sculpture;
const auto& v=b.envelope->get(s.selection);
const auto& mesh=b.envelope->mesh(s.selection,v);
const WalkTopology* graph=nullptr;
if (u.mode) {
    if (v.contains("topology")) graph=b.envelope->modifiedMeshes.at(s.selection).get();
    else {
        if (!u.original) u.original=b.envelope->graph(s.selection);
        graph=u.original.get();
    }
}
auto moves=mesh.read(v);
const bool checking=u.mode==4;
const Json* issue=nullptr;
if (checking) {
    if (u.inspected.lock()!=layout || !u.audit.contains("summary")) {
        u.audit=WalkIntegrity::inspect(*graph,v);
        auto visible=check_hull(s.selection);
        u.audit["summary"]["visible_pairs"]=visible.at("within_modules");
        if (visible.contains("unclassified_pairs"))
            u.audit["summary"]["visible_review"]=visible.at("unclassified_pairs");
        u.inspected=layout;
        auto& sets=u.audit["sets"]=Json::array();
        for (int i=0;i<7;++i) sets.push_back(Json::array());
        for (auto& row:u.audit.at("issues")) {
            const auto idx=row.at("issue").get<int>();
            auto& k=row.at("kind");
            sets[0].push_back(idx);
            if (row.value("assembly",false)) sets[6].push_back(idx);
            else if (k=="loop" || k=="missing" || k=="branch") sets[1].push_back(idx);
            else if (k=="crossing" || k=="overlap") sets[row.value("separate",false)?3:2].push_back(idx);
            else sets[4].push_back(idx);
            if (row.value("protected",false)) sets[5].push_back(idx);
        }
        u.issue=0;
    }
    const auto& group=u.audit.at("sets")[u.filter];
    if (!group.empty()) {
        u.issue=std::clamp(u.issue,0,int(group.size())-1);
        issue=&u.audit.at("issues").at(group[u.issue].get<unsigned>());
    }
}
const int last=int(mesh.points.size())-1;
u.vertex=std::clamp(u.vertex,0,last);
while (!mesh.live(u.vertex)) u.vertex=(u.vertex+1)%(last+1);
for (auto& i:u.points) if (!mesh.live(i)) i=-1;
auto send=[&](P3 q) {
    if (q==WalkSculpt::delta(moves,u.vertex)) return;
    edit=Json{{"id",s.selection},{"sculpt",Json::array({{{"vertex",u.vertex},{"delta",WalkSculpt::triple(q)}}})}};
    wall_edit=true;
};
begin("##sculpt-canvas",14,w);
ImGui::PushFont(cyui::boldFont(),22); ImGui::TextUnformatted(checking?"Contrôle de la coque":graph?"Topologie":"Sculpture"); ImGui::PopFont();
ImGui::SameLine();
ImGui::TextColored(bright,"   %s    /    %s",s.selection.c_str(),v.at("name").get_ref<const std::string&>().c_str());
ImGui::TextColored(dim,graph?"Clic   Sélection     Clic droit   Orbite     Milieu   Panoramique     Molette   Zoom":
    "Glisser un sommet     Clic droit   Orbite     Milieu   Panoramique     Molette   Zoom");
auto paint=ImGui::GetWindowDrawList();
auto corner=ImGui::GetCursorScreenPos();
auto size=ImGui::GetContentRegionAvail();
size.y=std::max(150.f,size.y);
ImVec2 end(corner.x+size.x,corner.y+size.y);
ImGui::InvisibleButton("##sculpt-view",size,ImGuiButtonFlags_MouseButtonLeft|
                      ImGuiButtonFlags_MouseButtonRight|ImGuiButtonFlags_MouseButtonMiddle);
bool hover=ImGui::IsItemHovered();
XY middle(corner.x+size.x*.5,corner.y+size.y*.5),cursor(io.MousePos.x,io.MousePos.y);
if (!u.drag) {
    if (ImGui::IsItemActive() && ImGui::IsMouseDragging(1)) {
        u.azimuth-=io.MouseDelta.x*.009;
        u.elevation=std::clamp(u.elevation+io.MouseDelta.y*.009,-1.570796327,1.570796327);
    }
    if (ImGui::IsItemActive() && ImGui::IsMouseDragging(2)) u.pan+=XY(io.MouseDelta.x,io.MouseDelta.y);
    if (hover && io.MouseWheel) {
        double old=u.zoom;
        u.zoom=std::clamp(old*std::pow(1.22,io.MouseWheel),.1,500.);
        u.pan=cursor-middle-(cursor-middle-u.pan)*(u.zoom/old);
    }
}
P3 east(std::cos(u.azimuth),std::sin(u.azimuth),0.);
P3 up(-east.y*std::sin(u.elevation),east.x*std::sin(u.elevation),std::cos(u.elevation));
P3 eye=glm::cross(east,up);
auto plane=[&](P3 d){return XY(glm::dot(d,east),-glm::dot(d,up));};
XY lo(1.e20),hi(-1.e20);
for (auto q:b.envelope->models->get(v).points) {lo=glm::min(lo,plane(q));hi=glm::max(hi,plane(q));}
auto fitScale=[&](XY span){return .84*std::min(size.x/std::max(.01,span.x),size.y/std::max(.01,span.y));};
if (checking && u.frameIssue && issue) {
    P3 minP(1.e20),maxP(-1.e20);
    for (auto& n:issue->at("points")) {
        auto p=mesh.at(moves,n.get<unsigned>());
        minP=glm::min(minP,p);maxP=glm::max(maxP,p);
    }
    u.focus=(minP+maxP)*.5;u.pan=XY(0.);
    u.zoom=std::clamp(.65*std::min(size.x,size.y)/(fitScale(hi-lo)*std::max(.03,glm::length(maxP-minP))),.1,500.);
    u.frameIssue=false;
}
const double unit=u.zoom*fitScale(hi-lo);
auto project=[&](P3 p){return middle+u.pan+plane(p-u.focus)*unit;};
std::vector<XY> screen;
std::vector<double> depth;
screen.reserve(mesh.points.size());depth.reserve(mesh.points.size());
for (unsigned k=0;k<mesh.points.size();++k) {
    auto p=mesh.at(moves,k);
    screen.push_back(project(p));
    depth.push_back(glm::dot(p,eye));
}
const auto& indices=mesh.corners;
auto cross2=[](XY a,XY c){return a.x*c.y-a.y*c.x;};
// Resolve occlusion at the candidate itself, including non-adjacent panels.
auto visible=[&](int k) {
    if (u.through) return true;
    for (size_t t=0;t<indices.size();t+=3) {
        auto i=indices[t],j=indices[t+1],l=indices[t+2];
        if (depth[k]>=std::max({depth[i],depth[j],depth[l]})-1.e-6) continue;
        XY a=screen[j]-screen[i],c=screen[l]-screen[i],d=screen[k]-screen[i];
        double den=cross2(a,c);
        if (std::abs(den)<1.e-8) continue;
        double f=cross2(d,c)/den,g=cross2(a,d)/den;
        if (f>=0 && g>=0 && f+g<=1 && depth[i]*(1-f-g)+depth[j]*f+depth[l]*g>depth[k]+1.e-6)
            return false;
    }
    return true;
};
int hot=-1;
if (hover && !u.drag && u.mode<=1) {
    double best=11;
    for (int k=0;k<=last;++k) {
        if (!mesh.live(k)) continue;
        double dist=glm::distance(cursor,screen[k]);
        if (dist>best+.01 || (hot>=0 && dist>=best-.01 && depth[k]<=depth[hot])) continue;
        if (visible(k)) {hot=k;best=dist;}
    }
    // The highlighted handle can be intentionally selected by number even
    // when it is hidden behind another material.
    if (glm::distance(cursor,screen[u.vertex])<=5.) hot=u.vertex;
    if (hot>=0 && ImGui::IsMouseClicked(0)) {
        u.vertex=hot; u.mouse=cursor; u.drag=!graph; edit_error.clear();
        if (graph) {u.points[u.slot]=hot;u.slot=(u.slot+1)%3;u.face=-1;}
        u.origin=u.trial=WalkSculpt::delta(moves,hot);
    }
}
#include "walk_topology_pick.inl"
const unsigned selected=unsigned(u.vertex);
bool valid=true;
if (u.drag) {
    XY motion=cursor-u.mouse;
    if (glm::length(motion)<2.) motion=XY(0.);
    P3 amount=east*motion.x-up*motion.y;
    if (u.axis) {
        P3 basis(0.);basis[u.axis-1]=1.;
        XY dir=plane(basis);
        amount=basis*(glm::dot(dir,dir)<.01?-motion.y:glm::dot(motion,dir)/glm::dot(dir,dir));
    }
    u.trial=u.origin+amount/unit;
    auto preview=moves;
    preview[selected]=u.trial;
    for (auto t:mesh.incident[selected]) {
        auto n=mesh.normal({},t);
        if (glm::dot(n,n)>1.e-20 && glm::dot(n,mesh.normal(preview,t))<=1.e-5*glm::dot(n,n)) valid=false;
    }
    if (glm::any(glm::greaterThan(glm::abs(u.trial),P3(60.)))) valid=false;
    if (!ImGui::IsMouseDown(0)) {
        if (valid) send(u.trial);
        else edit_error="Déplacement refusé. Vérifier les faces et la limite de 60 m par axe.";
        u.drag=false;
    } else {
        moves.swap(preview);
        auto p=mesh.at(moves,selected);
        screen[selected]=project(p);depth[selected]=glm::dot(p,eye);
    }
}
auto px=[](XY p){return ImVec2(float(p.x),float(p.y));};
paint->AddRectFilled(corner,end,IM_COL32(10,25,34,255),8);
paint->PushClipRect(corner,end,true);
double grid=std::pow(10.,std::floor(std::log10(220./unit)));
for (int i=0;i<2;++i) {
    XY a(corner.x,corner.y),d(end.x,end.y);
    double origin=project(P3(0))[i],gap=grid*unit;
    for (double t=origin+std::ceil((a[i]-origin)/gap)*gap;t<d[i];t+=gap) {
        XY from=a,to=d;from[i]=to[i]=t;
        paint->AddLine(px(from),px(to),IM_COL32(97,153,171,24));
    }
}
std::vector<std::pair<double,unsigned>> order;
for (unsigned t=0;t<indices.size();t+=3)
    order.emplace_back(depth[indices[t]]+depth[indices[t+1]]+depth[indices[t+2]],t);
std::sort(order.begin(),order.end());
auto flags=paint->Flags;
paint->Flags&=~(ImDrawListFlags_AntiAliasedFill|ImDrawListFlags_AntiAliasedLines);
auto active=valid?amber:IM_COL32(255,87,68,255);
for (auto [_,t]:order) {
    auto i=indices[t],j=indices[t+1],l=indices[t+2];
    auto a=px(screen[i]),c=px(screen[j]),d=px(screen[l]);
    if (std::max({a.x,c.x,d.x})<corner.x || std::min({a.x,c.x,d.x})>end.x ||
        std::max({a.y,c.y,d.y})<corner.y || std::min({a.y,c.y,d.y})>end.y) continue;
    auto n=mesh.normal(moves,t/3);
    int light=int(77*std::min(1.,std::abs(glm::dot(n,eye*.78+up*.48-east*.35))/std::max(1.e-10,glm::length(n))));
    bool touched=u.mode==3?int(graph->faceIds[t/3])==u.face:
        u.mode<=1 && (i==selected || j==selected || l==selected);
    auto tint=IM_COL32(25+light,57+light,72+light,u.through?58:255);
    paint->AddTriangleFilled(a,c,d,touched?(active&0x80ffffff):tint);
    if (u.wire || touched) paint->AddTriangle(a,c,d,touched?active:IM_COL32(162,211,219,94));
    if (u.wire) for (auto pt:{a,c,d}) paint->AddRectFilled({pt.x-1,pt.y-1},{pt.x+1,pt.y+1},white);
}
paint->Flags=flags;
auto neighbors=mesh.adjacent(selected);
if (!graph || u.mode==1) for (auto k:neighbors) {
    auto pt=px(screen[k]);
    paint->AddLine(px(screen[selected]),pt,active,1.5f);
    paint->AddCircleFilled(pt,3,teal);
}
for (auto& [k,_]:moves) paint->AddCircleFilled(px(screen[k]),3,amber);
for (auto [a,c]:mesh.wires) paint->AddLine(px(screen[a]),px(screen[c]),teal,2);
for (unsigned k=0;k<screen.size();++k) if (mesh.live(k) && mesh.incident[k].empty())
    paint->AddCircleFilled(px(screen[k]),4,teal);
if (checking) {
#include "walk_integrity_overlay.inl"
} else if (graph) {
    if (hotFace>=0) {
        auto [a,c,d]=graph->faces[hotFace].vertices;
        paint->AddTriangle(px(screen[a]),px(screen[c]),px(screen[d]),teal,2);
    }
    if (hotEdge) paint->AddLine(px(screen[hotEdge->first]),px(screen[hotEdge->second]),white,3);
    if (u.points[0]>=0 && u.points[1]>=0) {
        auto a=px(screen[u.points[0]]),c=px(screen[u.points[1]]);
        if (u.mode!=2 && u.points[2]>=0) {
            auto d=px(screen[u.points[2]]);
            paint->AddTriangleFilled(a,c,d,IM_COL32(255,176,57,65));
            paint->AddTriangle(a,c,d,amber,2);
        } else paint->AddLine(a,c,amber,3);
    }
    for (int j=0;j<(u.mode==2?2:3);++j) if (u.points[j]>=0) {
        auto pt=px(screen[u.points[j]]);
        paint->AddCircleFilled(pt,5,amber);
        label(paint,pt.x+8,pt.y+6,std::string(1,"ABC"[j])+" "+std::to_string(u.points[j]),amber,16,true);
    }
}
auto marker=px(screen[selected]);
if (!checking) {
    paint->AddCircleFilled(marker,5,active);
    paint->AddCircle(marker,9,active,24,2);
}
if (hot>=0) paint->AddCircle(px(screen[hot]),7,white,24,2);
auto tag=hot>=0?hot:u.vertex;
auto tip=px(screen[tag]);
if (!graph || hot>=0) label(paint,tip.x+10,tip.y-25,"#"+std::to_string(tag),white,16,true);
if (hotFace>=0) label(paint,io.MousePos.x+14,io.MousePos.y-25,"Face "+std::to_string(hotFace),white,16,true);
XY compass(corner.x+58,end.y-56);
for (int i=0;i<3;++i) {
    P3 axis(0.); axis[i]=1;
    auto pt=px(compass+plane(axis)*31.);
    ImU32 tone=i==0?IM_COL32(255,130,112,255):i==1?teal:IM_COL32(122,184,255,255);
    paint->AddLine(px(compass),pt,tone,2);
    label(paint,pt.x,pt.y-9,std::string(1,"XYZ"[i]),tone,16,true);
}
label(paint,corner.x+14,corner.y+10,"Maillage local avant profils et découpes",muted);
char scaleText[64];
std::snprintf(scaleText,sizeof(scaleText),"Grille   %.4g m",grid);
label(paint,end.x-145,end.y-32,scaleText,muted);
paint->PopClipRect();
ImGui::End();
begin("##sculpt-tools",width-right-14,right);
ImGui::PushStyleVar(ImGuiStyleVar_FramePadding,{8,5});
const float full=ImGui::GetContentRegionAvail().x,half=(full-8)*.5f,fourth=(full-24)/4;
ImGui::PushFont(cyui::boldFont(),22); ImGui::TextUnformatted(checking?"Étanchéité":graph?"Topologie":"Sommets"); ImGui::PopFont();
ImGui::SameLine(right-162);
if (button("Retour au plan",135,false,30)) u.show=u.drag=false;
if (graph) ImGui::TextColored(bright,"%zu sommets   %zu arêtes   %zu faces",mesh.points.size()-mesh.removed.size(),graph->edges.size(),graph->faceIds.size());
else ImGui::TextColored(bright,"%zu sommets    /    %zu modifié%s",mesh.points.size()-mesh.removed.size(),moves.size(),moves.size()>1?"s":"");
if (button("3D",fourth,false,28)) {
    u.azimuth=(v.at("frame").at("axis")==1?glm::radians(90.):0.)-.38; u.elevation=.32;
}
ImGui::SameLine(); if (button("XY",fourth,false,28)) {u.azimuth=0;u.elevation=glm::radians(90.);}
ImGui::SameLine(); if (button("XZ",fourth,false,28)) {u.azimuth=0;u.elevation=0;}
ImGui::SameLine(); if (button("YZ",fourth,false,28)) {u.azimuth=glm::radians(90.);u.elevation=0;}
if (button("Vue entière",half,false,28)) {
    P3 a(1.e20),c(-1.e20);
    for (unsigned k=0;k<mesh.points.size();++k) {
        if (!mesh.live(k)) continue;
        auto p=mesh.at(moves,k);
        a=glm::min(a,p);c=glm::max(c,p);
    }
    u.focus=(a+c)*.5;u.pan=XY(0);
    XY extent(0.);
    for (unsigned k=0;k<mesh.points.size();++k)
        if (mesh.live(k)) extent=glm::max(extent,glm::abs(plane(mesh.at(moves,k)-u.focus)));
    u.zoom=fitScale(2.*extent)/fitScale(hi-lo);
}
ImGui::SameLine();
if (checking) {
    if (button("Cadrer le défaut",half,false,28)) u.frameIssue=true;
} else if (button("Cadrer le point",half,false,28)) {u.zoom=std::max(4.,u.zoom);u.focus=mesh.at(moves,selected);u.pan=XY(0);}
ImGui::Checkbox("Maillage",&u.wire);
ImGui::SameLine(half+ImGui::GetStyle().WindowPadding.x+8);ImGui::Checkbox("Rayons X",&u.through);
ImGui::Separator();
if (checking) {
#include "walk_integrity_ui.inl"
} else if (graph) {
#include "walk_topology_ui.inl"
} else {
ImGui::AlignTextToFramePadding();ImGui::TextUnformatted("Sommet");
ImGui::SameLine();ImGui::SetNextItemWidth(96);
int number=u.vertex;
if (ImGui::InputInt("##vertex",&number,0,0,ImGuiInputTextFlags_EnterReturnsTrue)) {
    if (mesh.live(number)) {u.vertex=number;edit_error.clear();}
    else edit_error="Ce sommet est absent ou supprimé.";
}
ImGui::SameLine();if (button("<",40,false,28)) do {u.vertex=(u.vertex+last)%(last+1);} while (!mesh.live(u.vertex));
ImGui::SameLine();if (button(">",40,false,28)) u.vertex=(u.vertex+1)%(last+1);
ImGui::SameLine(); ImGui::TextColored(dim,"/ %d",last);
auto src=mesh.points[selected];
ImGui::TextColored(dim,"Origine    %.3f    %.3f    %.3f m",src.x,src.y,src.z);
ImGui::TextColored(bright,"Déplacement local en mètres");
const char* modes[]={"Libre","X","Y","Z"};
for (int i=0;i<4;++i) {
    if (i) ImGui::SameLine();
    if (button(modes[i],fourth,u.axis==i,28)) u.axis=i;
}
auto q=WalkSculpt::delta(moves,selected);
for (int i=0;i<3;++i) {
    ImGui::PushID(i);
    ImGui::AlignTextToFramePadding();ImGui::Text("%s",modes[i+1]);
    ImGui::SameLine(42);
    ImGui::SetNextItemWidth(full-162);
    if (ImGui::InputDouble("##offset",&q[i],0,0,"%.4f",ImGuiInputTextFlags_EnterReturnsTrue|ImGuiInputTextFlags_AutoSelectAll)) send(q);
    ImGui::SameLine(); if (button("-",48,false,28)) {q[i]-=u.step;send(q);}
    ImGui::SameLine(); if (button("+",48,false,28)) {q[i]+=u.step;send(q);}
    ImGui::PopID();
}
ImGui::AlignTextToFramePadding();ImGui::TextUnformatted("Pas");
ImGui::SameLine(54);ImGui::SetNextItemWidth(96);
double increment=u.step;
if (ImGui::InputDouble("##increment",&increment,0,0,"%.4f",ImGuiInputTextFlags_EnterReturnsTrue))
    u.step=std::clamp(increment,.0001,60.);
ImGui::SameLine(); ImGui::TextColored(dim,"m      %zu faces liées",mesh.incident[selected].size());
ImGui::TextColored(dim,"Sommets voisins");
int col=0;
for (auto k:neighbors) {
    if (col%4) ImGui::SameLine();
    if (button(std::to_string(k).c_str(),fourth,false,25)) {u.vertex=int(k);edit_error.clear();}
    ++col;
}
ImGui::Separator();
if (button("Annuler",half,false,28)) history=-1;
ImGui::SameLine(); if (button("Rétablir",half,false,28)) history=1;
if (button("Origine du point",half,false,28)) send(P3(0));
ImGui::SameLine();if (button("Origine des points",half,false,28) && !moves.empty()) {
    edit=Json{{"id",s.selection},{"sculpt",Json::array()}}; wall_edit=true;
}
}
if (button("Aperçu et profils",full,true,30)) {
    u.show=u.drag=false;s.shaping=true;s.curve=0;s.knot=1;edit_error.clear();
}
if (b.envelope->integrity && graph && !checking && button("Étanchéité et intersections",full,false,30)) {
    u.mode=4;u.issue=u.filter=0;edit_error.clear();
}
if (b.envelope->topology && !graph && button("Modifier la topologie",full,false,30)) {
    u.mode=1;u.points[0]=u.vertex;u.points[1]=u.points[2]=-1;u.slot=1;u.face=-1;
    u.position=mesh.at(moves,selected);edit_error.clear();
}
if (!valid) ImGui::TextColored(gold,"Déplacement hors limites ou face retournée");
else if (!edit_error.empty()) {ImGui::PushStyleColor(ImGuiCol_Text,gold);ImGui::TextWrapped("%s",edit_error.c_str());ImGui::PopStyleColor();}
else ImGui::TextColored(dim,"Entrée   Valider     Ctrl+S   Enregistrer     F8   Visite");
if (target>=0) {
    ImGui::TextColored(gold,"%s    /    %.2f m",places[target].name.c_str(),meters);
    if (blocked) ImGui::TextColored(gold,"Trajet interrompu");
}
ImGui::PopStyleVar();ImGui::End();
