// SPDX-License-Identifier: GPL-3.0-or-later
// Inside contour_panel. Abscissae are stored as fractions, displacements in
// metres. Each drag commits just one transaction on release.
const auto& v=b.envelope->get(s.selection);
const bool module=v.at("kind")=="hull";
const double span=module?WalkProfile::extent(v,v.at("frame").at("axis").get<int>()):
    glm::distance(WalkEnvelope::point(v,"a"),WalkEnvelope::point(v,"b"));
const double rise=module?WalkProfile::extent(v,2):v.at("height").get<double>();
const bool section=s.curve==2;
const char* prop=section?"profile":"spine";
const int coord=s.curve==1?2:1;
const double len=section?rise:span;
Json line=v.at(prop);
if (line.empty()) line=section?Json{{0.,0.},{.5,0.},{1.,0.}}:Json{{0.,0.,0.},{.5,0.,0.},{1.,0.,0.}};
auto send=[&](Json points){
    edit=Json{{"id",s.selection},{prop,std::move(points)}};
    wall_edit=true;
};
auto get=[&](int i){return XY(line[i][0].get<double>(),line[i][coord].get<double>());};
const int last=int(line.size())-1;
s.knot=std::clamp(s.knot,0,last);
begin("##profile-graph",14,w);
auto* storage=ImGui::GetStateStorage();
auto joinId=ImGui::GetID("##joined");
bool coupled=storage->GetBool(joinId,true);
auto set=[&](int i,XY q) {
    line[i][0]=q.x;line[i][coord]=q.y;
    if (coupled && !section) line[i][3-coord]=q.y;
};

ImGui::PushFont(cyui::boldFont(),22); ImGui::TextUnformatted("Forme libre"); ImGui::PopFont();
ImGui::SameLine();
ImGui::TextColored(bright,"   %s    /    %s",s.selection.c_str(),v.at("name").get_ref<const std::string&>().c_str());
ImGui::TextColored(dim,"Glisser un point pour le déplacer      Double clic pour insérer      Entrée pour valider une cote");
auto paint=ImGui::GetWindowDrawList();
auto corner=ImGui::GetCursorScreenPos();
auto avail=ImGui::GetContentRegionAvail();
ImVec2 size{avail.x,std::max(150.f,avail.y*.47f)};
auto end=ImVec2(corner.x+size.x,corner.y+size.y);
paint->AddRectFilled(corner,end,IM_COL32(10,25,34,255),8);
const double step=[&]{
    double r=2;
    for (auto& k:line) for (int j=1;j<int(k.size());++j) r=std::max(r,std::abs(k[j].get<double>())*1.1);
    return std::ceil(r*.5);
}();
const auto left=corner.x+66,wide=size.x-105,midY=corner.y+size.y*.5f;
const auto units=(size.y*.5f-36)/(2*step);
auto pos=[&](XY q){return ImVec2(left+float(q.x*wide),midY-float(q.y*units));};
auto fromMouse=[&]{
    return XY(std::clamp(std::round(1000.*(io.MousePos.x-left)/wide)/1000.,0.,1.),
              std::clamp(std::round(20.*(midY-io.MousePos.y)/units)/20.,-60.,60.));
};
label(paint,corner.x+12,corner.y+7,section?"Profil vertical    /    Déport selon la hauteur":
    s.curve==0?"Tracé du bas    /    Déport selon la longueur":"Tracé du haut    /    Déport selon la longueur",teal,15,true);
for (int i=-2;i<=2;++i) {
    auto p=pos({0,i*step});
    paint->AddLine(p,pos({1,i*step}),i==0?IM_COL32(125,162,171,180):edge,i==0?1.5f:1.f);
    label(paint,corner.x+12,p.y-8,std::to_string(int(i*step))+" m",muted,14);
}
for (int i=0;i<=10;++i) {
    auto p=pos({i*.1,-2*step});
    paint->AddLine(p,pos({i*.1,2*step}),edge);
    if (i%2==0) label(paint,p.x-12,p.y+9,std::to_string(i*10)+" %",muted,14);
}
for (auto& aperture:v.at("openings")) {
    double a=section?aperture.at("sill").get<double>()/len:aperture.at("at").get<double>()-.5*aperture.at("width").get<double>()/len;
    double c=a+aperture.at(section?"height":"width").get<double>()/len;
    paint->AddRectFilled(pos({a,2*step}),pos({c,-2*step}),aperture.value("open",true)?IM_COL32(89,209,187,45):IM_COL32(235,126,69,55));
}
auto insert=[&](XY q) {
    int i=1;
    while (i<last && get(i).x<q.x) ++i;
    if (line.size()>=24 || q.x-get(i-1).x<.005 || get(i).x-q.x<.005) {
        edit_error="Laisser au moins 0,5 % entre les points. Maximum de 24 points.";return;
    }
    const auto point=WalkProfile::sample(WalkProfile::curve(line,section),q.x);
    line.insert(line.begin()+i,section?Json{q.x,q.y}:Json{q.x,point.y,point.z});
    s.knot=i;set(i,q);send(line);
};
ImGui::InvisibleButton("##edit-profile",size);
std::optional<XY> insertAt;
if (ImGui::IsItemHovered() && ImGui::IsMouseClicked(0)) {
    double best=13.;
    for (int i=0;i<=last;++i) {
        auto q=pos(get(i));
        double gap=std::hypot(q.x-io.MousePos.x,q.y-io.MousePos.y);
        if (gap<best) {s.knot=i;s.sculptPoint=get(i);s.sculptDrag=true;best=gap;}
    }
    if (!s.sculptDrag && ImGui::IsMouseDoubleClicked(0)) insertAt=fromMouse();
}
if (s.sculptDrag) {
    if (ImGui::IsMouseDragging(0,2)) {
        auto q=fromMouse();
        q.x=s.knot==0?0.:s.knot==last?1.:std::clamp(q.x,get(s.knot-1).x+.005,get(s.knot+1).x-.005);
        s.sculptPoint=q;
    }
    if (s.sculptPoint!=get(s.knot)) {
        set(s.knot,s.sculptPoint);
        if (!ImGui::IsMouseDown(0)) send(line);
    }
    if (!ImGui::IsMouseDown(0)) s.sculptDrag=false;
}
paint->PushClipRect(corner,end,true);
for (int i=1;i<=last;++i) {
    if (!section) {
        auto other=[&](int j){return pos({get(j).x,line[j][3-coord].get<double>()});};
        paint->AddLine(other(i-1),other(i),muted,1.5f);
    }
    paint->AddLine(pos(get(i-1)),pos(get(i)),teal,3.f);
}
for (int i=0;i<=last;++i) {
    auto p=pos(get(i));
    paint->AddCircleFilled(p,i==s.knot?8.f:6.f,i==s.knot?amber:teal);
    paint->AddCircleFilled(p,3.f,card);
}
paint->PopClipRect();
ImGui::TextColored(dim,"Maillage de la visite     /     Glisser pour tourner la vue");
auto pc=ImGui::GetCursorScreenPos();
auto panelSize=ImGui::GetContentRegionAvail();
panelSize.y=std::max(panelSize.y,125.f);
ImGui::InvisibleButton("##orbit",panelSize);
auto idOrbit=ImGui::GetID("##bearing");
float angle=storage->GetFloat(idOrbit,-.35f);
if (ImGui::IsItemActive()) {angle+=io.MouseDelta.x*.009f;storage->SetFloat(idOrbit,angle);}
ImVec2 farCorner{pc.x+panelSize.x,pc.y+panelSize.y};
paint->AddRectFilled(pc,farCorner,IM_COL32(12,28,37,255),8);
paint->PushClipRect(pc,farCorner,true);
std::vector<std::size_t> indices;
auto stats=structure_report();
bool importedPanel=false;
if (module) for (auto& i:v.at("parts")) indices.push_back(i.get<std::size_t>());
else if (stats.at("walls").contains(s.selection)) {
    auto& desc=stats.at("walls").at(s.selection);
    if (desc.contains("part")) indices.push_back(desc.at("part").get<std::size_t>());
} else if (v.contains("part")) {
    importedPanel=true;
    indices.push_back(v.at("part").get<std::size_t>());
}
using D3=glm::dvec3;
struct Face { D3 p[3]; double depth; ImU32 color; };
std::vector<Face> faces;
XY along=module?(v.at("frame").at("axis")==0?XY(1,0):XY(0,1)):
    glm::normalize(layout->panelPoint(v,WalkEnvelope::point(v,"b"))-layout->panelPoint(v,WalkEnvelope::point(v,"a")));
double yawView=std::atan2(along.y,along.x)+angle;
D3 u(std::cos(yawView),std::sin(yawView),0),side(-u.y,u.x,0);
const D3 up=side*.37+D3(0,0,.929),eye=glm::cross(u,up);
XY mn(1.e20),mx(-1.e20);
for (auto i:indices) if (i<parts.size() && !parts[i].hidden && scene.objects[i].mesh) {
    auto& obj=scene.objects[i];auto& mesh=*obj.mesh;
    auto triangle=[&](std::size_t j) {
        Face f{};
        if (j+2>=mesh.indices.size()) return;
        for (int k=0;k<3;++k) {
            D3 q=mesh.vertices[mesh.indices[j+k]].position;
            if (importedPanel) q=D3(object_orientation(obj.rotation)*(obj.scale*glm::vec3(q)));
            f.p[k]={glm::dot(u,q),glm::dot(up,q),glm::dot(eye,q)};
            f.depth+=f.p[k].z;
            mn=glm::min(mn,XY(f.p[k]));mx=glm::max(mx,XY(f.p[k]));
        }
        auto n=glm::cross(f.p[1]-f.p[0],f.p[2]-f.p[0]);
        if (std::abs(n.z)<1.e-9) return;
        auto& sample=mesh.vertices[mesh.indices[j]];
        double light=.55+.65*std::abs(glm::dot(glm::normalize(n),D3(-.25,.62,.74)));
        auto tint=[&](double x){return int(std::clamp(x*light*240+15,0.,255.));};
        f.color=IM_COL32(tint(sample.uv.x),tint(sample.uv.y),tint(sample.mask),sample.wear==1.f?145:255);
        faces.push_back(f);
    };
    if (importedPanel) {
        for (auto& startFace:v.at("faces")) for (int j=0;j<12;++j) triangle((startFace.get<std::size_t>()+j)*3);
    } else for (std::size_t j=0;j+2<mesh.indices.size();j+=3) triangle(j);
}
std::ranges::sort(faces,[](auto& a,auto& c){return a.depth<c.depth;});
const double unit=.88*std::min(panelSize.x/std::max(.01,mx.x-mn.x),panelSize.y/std::max(.01,mx.y-mn.y));
auto project=[&](D3 q){
    XY p=(XY(q)-(mn+mx)*.5)*unit;
    return ImVec2(pc.x+panelSize.x*.5f+float(p.x),pc.y+panelSize.y*.5f-float(p.y));
};
auto flags=paint->Flags;paint->Flags&=~ImDrawListFlags_AntiAliasedFill;
for (auto& tri:faces) paint->AddTriangleFilled(project(tri.p[0]),project(tri.p[1]),project(tri.p[2]),tri.color);
paint->Flags=flags;
if (faces.empty()) label(paint,pc.x+20,pc.y+22,"Élément masqué ou hors du plancher",muted);
paint->PopClipRect();
ImGui::End();
begin("##profile-tools",width-right-14,right);
ImGui::PushStyleVar(ImGuiStyleVar_FramePadding,{8,5});
const float full=ImGui::GetContentRegionAvail().x,half=(full-8)*.5f,third=(full-16)/3;
ImGui::PushFont(cyui::boldFont(),22); ImGui::TextUnformatted("Profils"); ImGui::PopFont();
ImGui::SameLine(right-162);
if (button("Retour au plan",135,false,30)) s.shaping=s.sculptDrag=false;
ImGui::TextColored(bright,"Portée   %.2f m     /     Hauteur   %.2f m",span,rise);
int next=s.curve;
if (button("Bas",third,s.curve==0,30)) next=0;
ImGui::SameLine(); if (button("Haut",third,s.curve==1,30)) next=1;
ImGui::SameLine(); if (button("Vertical",third,section,30)) next=2;
if (!section) {
    if (ImGui::Checkbox("Déplacer le bas et le haut ensemble",&coupled)) storage->SetBool(joinId,coupled);
} else ImGui::TextColored(dim,"Hauteur mesurée depuis la base");
ImGui::Separator();
if (button("<",44,false,28)) s.knot=(s.knot+last)%(last+1);
ImGui::SameLine(); if (button(">",44,false,28)) s.knot=(s.knot+1)%(last+1);
ImGui::SameLine(); ImGui::Text("Point %d sur %d    /    %.2f m",s.knot+1,last+1,get(s.knot).x*len);
auto q=get(s.knot);
double percent=q.x*100,offset=q.y;
auto number=[&](const char* title,double& n){
    ImGui::AlignTextToFramePadding();ImGui::TextUnformatted(title);ImGui::SameLine(0,6);
    ImGui::SetNextItemWidth(half-ImGui::CalcTextSize(title).x-6);
    return ImGui::InputDouble((std::string("##")+title).c_str(),&n,0,0,"%.3f",ImGuiInputTextFlags_EnterReturnsTrue);
};
ImGui::BeginDisabled(s.knot==0 || s.knot==last);
if (number("Pos. %",percent)) {line[s.knot][0]=percent/100;send(line);}
ImGui::EndDisabled();
ImGui::SameLine();
if (number("Déport",offset)) {set(s.knot,{q.x,offset});send(line);}
if (button("+ Point",half,false,30)) {
    int i=std::min(s.knot,last-1);
    insertAt=(get(i)+get(i+1))*.5;
}
ImGui::SameLine();ImGui::BeginDisabled(s.knot==0 || s.knot==last);
if (button("Retirer",half,false,30)) {line.erase(s.knot);--s.knot;send(line);}
ImGui::EndDisabled();
ImGui::Separator();
if (button("Cintrer",third,true,30)) {
    // Sample a quadratic arch even on a previously straight, two-point line.
    // Interpolate the opposite edge without changing it if it is unlocked.
    auto old=WalkProfile::curve(line,section);
    auto selected=get(s.knot).x;
    for (int j=1;j<8 && line.size()<24;++j) {
        double at=j/8.;
        auto it=std::find_if(line.begin(),line.end(),[&](const Json& k){return k.at(0).get<double>()>=at;});
        if (it->at(0).get<double>()-at<.005 || at-std::prev(it)->at(0).get<double>()<.005) continue;
        auto p=WalkProfile::sample(old,at);
        line.insert(it,section?Json{at,p.y}:Json{at,p.y,p.z});
    }
    for (int i=0;i<int(line.size());++i) {
        auto p=get(i);
        if (p.x==selected) s.knot=i;
        set(i,{p.x,p.y+4*p.x*(1.-p.x)*std::min(1.5,len/8.)});
    }
    send(line);
}
ImGui::SameLine();
if (button("Inverser",third,false,30)) {
    for (int i=0;i<=last;++i) {auto p=get(i);set(i,{p.x,-p.y});}send(line);
}
ImGui::SameLine();
if (button("Aligner",third,false,30)) {
    for (int i=0;i<=last;++i) set(i,{get(i).x,0.});
    send(line);
}
if (insertAt) insert(*insertAt);
if (next!=s.curve) {s.curve=next;s.knot=1;s.sculptDrag=false;}
if (button("Annuler",half,false,30)) history=-1;
ImGui::SameLine();if (button("Rétablir",half,false,30)) history=1;
if (button("Rétablir les courbes d’origine",full,false,30)) {
    edit=Json{{"id",s.selection},{"profile",Json::array()},{"spine",Json::array()}};
    wall_edit=true;
}
if (module && b.envelope->models && button("Sculpter les sommets",full,false,30)) {
    s.shaping=false;
    if (s.sculpture.vertex==0 && s.sculpture.zoom==1.)
        s.sculpture.azimuth=v.at("frame").at("axis")==1?glm::radians(90.)-.38:-.38;
    s.sculpture.mode=0;s.sculpture.show=true;s.sculpture.drag=false;edit_error.clear();
}
if (!edit_error.empty()) {ImGui::PushStyleColor(ImGuiCol_Text,gold);ImGui::TextWrapped("%s",edit_error.c_str());ImGui::PopStyleColor();}
else ImGui::TextColored(dim,"Ctrl+S   Enregistrer      F8   Visite");
ImGui::Separator();
ImGui::TextColored(bright,"Ouvertures    /    %zu",v.at("openings").size());
for (auto& door:v.at("openings"))
    ImGui::Text("%s     %.1f %%     %.2f × %.2f m",door.value("open",true)?"Ouverte":"Fermée",
        100*door.at("at").get<double>(),door.at("width").get<double>(),door.at("height").get<double>());
if (target>=0) {
    ImGui::Separator();
    ImGui::TextColored(gold,"%s    /    %.2f m",places[target].name.c_str(),meters);
    if (blocked) ImGui::TextColored(gold,"Trajet interrompu");
}
ImGui::PopStyleVar();ImGui::End();
