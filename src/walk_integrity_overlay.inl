// SPDX-License-Identifier: GPL-3.0-or-later
auto segment=[&](unsigned a,unsigned b0,ImU32 tone,float lineWidth) {
    paint->AddLine(px(screen[a]),px(screen[b0]),tone,lineWidth);
};
for (auto [i,j]:graph->protectedEdges) segment(i,j,teal,3);
if (issue) {
    auto& issueKind=issue->at("kind");
    bool rim=issueKind=="loop" || issueKind=="branch" || issueKind=="missing";
    const auto problem=IM_COL32(255,106,82,255);
    auto tone=issue->value("protected",false)?teal:
        issue->value("assembly",false)?IM_COL32(97,192,255,255):problem;
    auto& ids=issue->at("points");
    if (rim) {
        for (auto& n:ids) {
            unsigned k=n.get<unsigned>();
            paint->AddCircleFilled(px(screen[k]),4,tone);
            if (issueKind=="branch") for (auto other:mesh.adjacent(k))
                if (graph->edges.at(WalkTopology::edge(k,other)).size()==1) segment(k,other,tone,3);
        }
        if (issueKind!="branch") for (size_t j=0;j<ids.size();++j)
            segment(ids[j].get<unsigned>(),ids[(j+1)%ids.size()].get<unsigned>(),tone,3);
    } else {
        for (auto& n:issue->at("faces")) {
            auto [i,j,k]=graph->faces[n.get<unsigned>()].vertices;
            auto p=px(screen[i]),q=px(screen[j]),r=px(screen[k]);
            paint->AddTriangleFilled(p,q,r,(tone&0xffffff)|0x62000000);
            paint->AddTriangle(p,q,r,tone,2.5f);
            label(paint,(p.x+q.x+r.x)/3,(p.y+q.y+r.y)/3,"#"+n.dump(),white,16,true);
            tone=issue->value("assembly",false)?teal:amber;
        }
    }
}
if (hotFace>=0) {
    auto [i,j,k]=graph->faces[hotFace].vertices;
    paint->AddTriangle(px(screen[i]),px(screen[j]),px(screen[k]),white,1.5f);
}
label(paint,corner.x+14,corner.y+34,issue && issue->value("assembly",false)?
      "Bleu et turquoise   Corps assemblés":"Rouge et or   Sélection      Turquoise   Ouverture protégée",muted);
