// SPDX-License-Identifier: GPL-3.0-or-later
// Inside the native hull editor. Use the same revision-checked transaction
// and undo history as vertex and face edits.
auto& stats=u.audit.at("summary");
auto count=[&](const char* keyName){return stats.at(keyName).get<int>();};
const bool certified=stats.contains("assembly_pairs");
const bool sound=certified?(stats.at("assembly_closed").get<bool>() && count("visible_review")==0):
                           (stats.at("watertight").get<bool>() && count("visible_pairs")==0);
ImGui::TextColored(sound?bright:gold,"%s",
    sound?(certified?"Corps fermés, raccords identifiés":"Module fermé, sans intersection"):
    stats.at("closed_oriented").get<bool>()?"Surface fermée avant les découpes":"Continuité à vérifier");
ImGui::Text("Bords libres %d    /    Boucles %d    /    Branches %d",
    count("boundary_edges"),count("loops"),count("branches"));
ImGui::Text("Auto-intersections %d    /    Entre éléments %d",count("self_intersections"),count("between_components"));
if (certified) ImGui::TextColored(dim,"Raccords %d    /    À vérifier %d    /    En visite %d",
    count("assembly_pairs"),count("unclassified_pairs"),count("visible_review"));
else ImGui::TextColored(dim,"Paires en conflit après profils et baies   %d",count("visible_pairs"));
ImGui::TextColored(bright,"Baies ouvertes %d    /    Arêtes protégées %d",count("apertures"),count("protected_edges"));
const char* labels[]={"Tous les contrôles","Bords et faces manquantes","Auto-intersections","Entre éléments à vérifier","Orientation et raccords","Ouvertures protégées","Assemblages de référence"};
auto setName=[&](int i){return std::string(labels[i])+"   ("+std::to_string(u.audit.at("sets")[i].size())+")";};
ImGui::SetNextItemWidth(-1);
if (ImGui::BeginCombo("##filtre",setName(u.filter).c_str())) {
    for (int j=0;j<(certified?7:6);++j) if (ImGui::Selectable(setName(j).c_str(),u.filter==j)) {
        u.filter=j;u.issue=0;edit_error.clear();
    }
    ImGui::EndCombo();
}
if (issue) {
    auto& row=*issue;
    int total=int(u.audit.at("sets")[u.filter].size());
    if (total>0) {
        if (button("<",40,false,28)) {u.issue=(u.issue+total-1)%total;edit_error.clear();}
        ImGui::SameLine();int page=u.issue+1;
        ImGui::SetNextItemWidth(86);
        if (ImGui::InputInt("##cas",&page,0,0,ImGuiInputTextFlags_EnterReturnsTrue|ImGuiInputTextFlags_AutoSelectAll))
            u.issue=std::clamp(page-1,0,total-1);
        ImGui::SameLine();if (button(">",40,false,28)) {u.issue=(u.issue+1)%total;edit_error.clear();}
        ImGui::SameLine();ImGui::Text("/ %d     %s",total,row.at("edited").get<bool>()?"Édité":"Source");
    }
    const auto issueKind=row.at("kind").get<std::string>();
    const bool keep=row.value("protected",false);
    auto& ids=row.at("faces");
    static const std::map<std::string,const char*> headings={
        {"missing","Face retirée"},{"loop","Contour ouvert"},{"branch","Bord ramifié"},
        {"winding","Orientation incohérente"},{"pinch","Sommet pincé"},{"degenerate","Face dégénérée"},
        {"crossing","Traversée de triangles"},{"overlap","Recouvrement coplanaire"},{"non_manifold","Arête à plus de deux faces"}};
    const bool joint=row.value("assembly",false);
    ImGui::TextColored(keep || joint?bright:gold,"%s%s",joint?"Assemblage de référence":headings.at(issueKind),keep?"    /    Protégé":"");
    if (issueKind=="loop" || issueKind=="branch")
        ImGui::Text("%zu sommets    /    %.3f m",row.at("points").size(),row.at("length").get<double>());
    else if (ids.size()==1) ImGui::Text("Face %u",ids[0].get<unsigned>());
    else ImGui::Text("Faces %u et %u%s",ids[0].get<unsigned>(),ids[1].get<unsigned>(),ids.size()>2?" …":"");
    auto repair=[&](const char* op,int f=-1) {
        Json action={{"issue",row.at("issue")},{"action",op}};
        if (f>=0) action["face"]=f;
        edit=Json{{"id",s.selection},{"repair",std::move(action)}};
        wall_edit=true;edit_error.clear();
    };
    if (joint) {
        ImGui::Text("Corps %u et %u",row.at("bodies")[0].get<unsigned>(),row.at("bodies")[1].get<unsigned>());
        ImGui::TextColored(dim,"Raccord conservé. Modification dans Topologie.");
    } else if (issueKind=="missing" || issueKind=="loop") {
        ImGui::BeginDisabled(keep);
        if (button(issueKind=="missing"?"Restaurer la face":"Fermer la boucle",half,true,30)) repair("seal");
        ImGui::EndDisabled();ImGui::SameLine();
        if (button(keep?"Libérer le bord":"Garder ouvert",half,false,30)) repair(keep?"release":"protect");
        ImGui::TextColored(dim,"Les baies déclarées conservent leurs cotes.");
    } else if (issueKind=="branch" || issueKind=="pinch") {
        ImGui::TextWrapped("Raccord ambigu. Vérifier les faces voisines dans le panneau Topologie.");
    } else {
        const bool flip=issueKind=="winding";
        if (issueKind=="crossing" || issueKind=="overlap")
            if (button("Atténuer la sculpture locale",full,true,28)) repair("relax");
        for (int j=0;j<std::min(2,int(ids.size()));++j) {
            if (j) ImGui::SameLine();
            int number=ids[j].get<int>();
            if (button(((flip?"Inverser ":"Retirer ")+std::to_string(number)).c_str(),half,false,28))
                repair(flip?"reverse":"discard",number);
        }
        if (!flip) ImGui::TextColored(dim,"Retirer une face peut ouvrir un bord.");
    }
} else ImGui::TextColored(dim,"Aucun défaut dans cette catégorie.");
ImGui::Separator();
if (button("Annuler",half,false,28)) history=-1;
ImGui::SameLine();if (button("Rétablir",half,false,28)) history=1;
if (button("Voir dans Topologie",full,false,28)) {
    u.mode=3;u.face=-1;
    if (issue) {
        for (auto& f:issue->at("faces")) if (graph->faces.at(f.get<unsigned>()).active) {selectFace(f.get<int>());break;}
        if (u.face<0 && issue->at("points").size()>=3) {
            for (int k=0;k<3;++k) u.points[k]=issue->at("points")[k].get<int>();
            u.vertex=u.points[0];
        }
    }
}
