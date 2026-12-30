// SPDX-License-Identifier: GPL-3.0-or-later
// Pick the closest surface at the mouse in the same projection as the canvas.
int hotFace=-1;
std::optional<WalkTopology::Edge> hotEdge;
auto selectFace=[&](int id) {
    if (id<0 || id>=int(graph->faces.size()) || !graph->faces[id].active) {
        edit_error="Face absente ou supprimée.";return;
    }
    const auto& f=graph->faces[id];
    u.face=id;u.part=int(f.slot);u.slot=0;
    for (int j=0;j<3;++j) u.points[j]=int(f.vertices[j]);
    u.vertex=u.points[0];edit_error.clear();
};
if (hover && graph && u.mode>=2) {
    double front=-1.e20;
    for (unsigned t=0;t<indices.size();t+=3) {
        auto i=indices[t],j=indices[t+1],l=indices[t+2];
        XY a=screen[j]-screen[i],c=screen[l]-screen[i],d=cursor-screen[i];
        double den=cross2(a,c);
        if (std::abs(den)<1.e-8) continue;
        double f=cross2(d,c)/den,g=cross2(a,d)/den;
        if (f<0 || g<0 || f+g>1.) continue;
        double dist=depth[i]*(1-f-g)+depth[j]*f+depth[l]*g;
        if (dist>front) {front=dist;hotFace=int(graph->faceIds[t/3]);}
    }
    if (u.mode==2) {
        hotFace=-1;
        double nearest=10.,bestDepth=-1.e20;
        for (auto& [link,_]:graph->edges) {
            auto [i,j]=link;
            XY d=screen[j]-screen[i];
            double t=std::clamp(glm::dot(cursor-screen[i],d)/std::max(1.e-10,glm::dot(d,d)),0.,1.);
            double dist=glm::distance(cursor,screen[i]+d*t);
            double layer=std::lerp(depth[i],depth[j],t);
            if (!u.through && layer<front-.04-2*dist/unit) continue;
            if (dist<nearest-.01 || (dist<=nearest+.01 && layer>bestDepth)) {
                hotEdge=link;nearest=dist;bestDepth=layer;
            }
        }
        if (hotEdge && ImGui::IsMouseClicked(0)) {
            u.vertex=u.points[0]=int(hotEdge->first);u.points[1]=int(hotEdge->second);
            u.points[2]=-1;u.slot=2;u.face=-1;edit_error.clear();
        }
    } else if (hotFace>=0 && ImGui::IsMouseClicked(0)) {
        if (!checking) selectFace(hotFace);
        else {
            auto& group=u.audit.at("sets")[u.filter];
            for (int k=1;k<=int(group.size());++k) {
                int i=(u.issue+k)%int(group.size());
                const auto& row=u.audit.at("issues").at(group[i].get<unsigned>());
                auto& ids=row.at("faces");
                if (std::find(ids.begin(),ids.end(),hotFace)!=ids.end()) {
                    u.issue=i;issue=&row;edit_error.clear();break;
                }
            }
        }
    }
}
