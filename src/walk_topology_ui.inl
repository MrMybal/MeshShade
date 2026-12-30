// SPDX-License-Identifier: GPL-3.0-or-later
// Inside the sculpture panel. Numeric selection and mouse picks share the
// same stable IDs. Commands are committed by the normal scene transaction.
const float third=(full-16)/3;
const int inputFlags=ImGuiInputTextFlags_EnterReturnsTrue|ImGuiInputTextFlags_AutoSelectAll;
auto submit=[&](Json action,bool insert=false) {
    Json commands=Json::array();
    if (!action.is_null()) commands.push_back(action);
    try {
        WalkTopology preview=*graph;
        auto future=moves;
        if (!commands.empty()) preview.apply(commands,v.at("parts"),&future);
        edit=Json{{"id",s.selection},{"topology",commands}};wall_edit=true;
        if (insert) {
            u.vertex=int(mesh.points.size());u.points[u.slot]=u.vertex;
            u.slot=(u.slot+1)%3;u.face=-1;u.mode=1;
        }
        if (!commands.empty() && action.at("op")=="add_face") {
            u.face=int(graph->faces.size());u.mode=3;
        }
        if (commands.empty()) {u.face=-1;u.slot=0;u.vertex=0;for (auto& i:u.points) i=-1;}
        edit_error.clear();
    } catch (const cymcp::Error& e) {edit_error=e.what();}
};
if (button("Sommets",third,u.mode==1,28)) u.mode=1;
ImGui::SameLine();if (button("Arêtes",third,u.mode==2,28)) u.mode=2;
ImGui::SameLine();if (button("Faces",third,u.mode==3,28)) u.mode=3;
ImGui::TextColored(dim,"%s",u.mode==1?"Cliquer sur les sommets dans l’ordre A, B, C.":
    u.mode==2?"Cliquer sur une arête ou saisir A et B.":"Cliquer sur un triangle ou saisir son numéro.");
for (int j=0;j<3;++j) {
    if (j) ImGui::SameLine();
    ImGui::PushID(j);
    const char* names[]={"A","B","C"};
    if (button(names[j],30,u.mode==1 && u.slot==j,28)) {
        u.slot=j;u.mode=1;
        if (u.points[j]>=0) u.vertex=u.points[j];
    }
    ImGui::SameLine(0,4);ImGui::SetNextItemWidth(third-34);
    int id=u.points[j];
    if (ImGui::InputInt("##point",&id,0,0,inputFlags)) {
        if (mesh.live(id)) {
            u.vertex=u.points[j]=id;u.slot=(j+1)%3;u.face=-1;edit_error.clear();
        } else edit_error="Sommet absent ou supprimé.";
    }
    ImGui::PopID();
}
auto [a,c,d]=u.points;
const bool hasEdge=a>=0 && c>=0 && graph->edges.contains(WalkTopology::edge(a,c));
bool hasFace=u.face>=0 && u.face<int(graph->faces.size()) && graph->faces[u.face].active;
ImGui::AlignTextToFramePadding();ImGui::TextUnformatted("Face");
ImGui::SameLine();ImGui::SetNextItemWidth(90);
int faceId=u.face;
if (ImGui::InputInt("##face",&faceId,0,0,inputFlags)) {selectFace(faceId);u.mode=3;}
ImGui::SameLine();
ImGui::SetNextItemWidth(-1);
auto partName=[&](int n){return "Pièce "+std::to_string(v.at("parts")[n].get<unsigned>());};
if (ImGui::BeginCombo("##material",partName(u.part).c_str())) {
    for (int j=0;j<int(v.at("parts").size());++j)
        if (ImGui::Selectable(partName(j).c_str(),u.part==j)) u.part=j;
    ImGui::EndCombo();
}
ImGui::Separator();
if (u.mode==1) {
    ImGui::TextColored(bright,"Nouveau sommet     /     X, Y, Z locaux en m");
    for (int j=0;j<3;++j) {
        ImGui::PushID(j);
        if (j) ImGui::SameLine();
        ImGui::SetNextItemWidth(third);
        ImGui::InputDouble("##local",&u.position[j],0,0,"%.4f",ImGuiInputTextFlags_AutoSelectAll);
        ImGui::PopID();
    }
    if (button("Copier le point",half,false,28)) u.position=mesh.at(moves,selected);
    ImGui::SameLine(); if (button("Ajouter le sommet",half,true,28))
        submit({{"op","add_vertex"},{"position",WalkSculpt::triple(u.position)}},true);
    ImGui::TextColored(dim,"Sommet %u    /    %zu faces liées",selected,mesh.incident[selected].size());
    if (button("Supprimer le sommet et ses faces",full,false,28))
        submit({{"op","delete_vertex"},{"vertex",selected}});
} else if (u.mode==2) {
    ImGui::TextColored(bright,"Arête AB    /    %zu arêtes libres",mesh.wires.size());
    if (hasEdge) ImGui::TextColored(dim,"%zu faces liées à AB",graph->edges.at(WalkTopology::edge(a,c)).size());
    else ImGui::TextColored(dim,"Une arête libre ne bloque pas la marche.");
    ImGui::BeginDisabled(a<0 || c<0 || a==c || hasEdge);
    if (button("Ajouter l’arête AB",full,true,28)) submit({{"op","add_edge"},{"vertices",{a,c}}});
    ImGui::EndDisabled();
    ImGui::BeginDisabled(!hasEdge);
    if (button("Couper au milieu",half,true,28)) submit({{"op","split_edge"},{"vertices",{a,c}}},true);
    ImGui::SameLine();if (button("Supprimer AB",half,false,28)) submit({{"op","delete_edge"},{"vertices",{a,c}}});
    ImGui::EndDisabled();
    ImGui::TextColored(dim,"Supprimer AB retire aussi ses faces.");
} else {
    ImGui::TextColored(bright,"%s",hasFace?"Triangle sélectionné":"Définir un triangle avec A, B et C");
    if (button("Inverser B et C",half,false,28)) {std::swap(u.points[1],u.points[2]);u.face=-1;}
    ImGui::SameLine();ImGui::BeginDisabled(a<0 || c<0 || d<0 || a==c || c==d || a==d || hasFace);
    if (button("Ajouter la face",half,true,28))
        submit({{"op","add_face"},{"vertices",{a,c,d}},{"part",v.at("parts")[u.part]}});
    ImGui::EndDisabled();
    ImGui::BeginDisabled(!hasFace);
    if (button("Diviser en trois",half,true,28)) submit({{"op","split_face"},{"face",u.face}},true);
    ImGui::SameLine();if (button("Supprimer la face",half,false,28)) submit({{"op","delete_face"},{"face",u.face}});
    ImGui::EndDisabled();
    ImGui::TextColored(dim,"Les arêtes du contour sont conservées.");
}
ImGui::Separator();
if (button("Annuler",half,false,28)) history=-1;
ImGui::SameLine();if (button("Rétablir",half,false,28)) history=1;
if (button(("Sculpter le point "+std::to_string(selected)).c_str(),half,true,28)) {u.mode=0;edit_error.clear();}
ImGui::SameLine();
ImGui::BeginDisabled(!v.contains("topology"));
if (button("Topologie initiale",half,false,28)) submit(nullptr);
ImGui::EndDisabled();
