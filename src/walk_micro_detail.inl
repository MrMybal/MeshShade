// SPDX-License-Identifier: GPL-3.0-or-later
// Inside the F8 plan. Draw measured edges in their own plane with equal
// scales. Clip long slits to a close view of the transverse clearance.
if (s.hull && env.micrometres() && area.x>=442 && area.y>=310) {
    auto measurements=structure_report().at("seal").at("fine_gaps");
    if (!measurements.empty()) {
        auto slot=std::clamp(s.fineIndex,0,int(measurements.size())-1);
        const auto& gap=measurements[slot];
        if (gap.contains("outline_um") && gap.at("width_um")>0.) {
            const float x=corner.x+16,y=corner.y+18;
            const auto ink=IM_COL32(13,32,41,252),border=IM_COL32(65,102,113,235);
            const auto guide=IM_COL32(124,155,167,235),lineColor=IM_COL32(253,153,98,255);
            paint->AddRectFilled({x,y},{x+334,y+225},ink,10);
            paint->AddRect({x,y},{x+334,y+225},border,10);
            label(paint,x+16,y+11,"Détail du contour",white,18,true);
            label(paint,x+231,y+14,gap.at("module").get<std::string>(),teal,14,true);
            const ImVec2 nearCorner{x+14,y+43},farCorner{x+320,y+173},mid{x+167,y+108};
            paint->AddRectFilled(nearCorner,farCorner,IM_COL32(5,19,26,255),4);
            const double clear=gap.at("width_um").get<double>(),scaleUm=64./clear;
            // Clip the longitudinal span in double precision before converting
            // to pixels. A metre-long edge at this scale spans billions of pixels.
            auto drawEdge=[&](const Json& segmentXY) {
                double x0=segmentXY[0].get<double>()*scaleUm,y0=segmentXY[1].get<double>()*scaleUm;
                double x1=segmentXY[2].get<double>()*scaleUm,y1=segmentXY[3].get<double>()*scaleUm;
                if (x1<x0) {std::swap(x0,x1);std::swap(y0,y1);}
                if (x1< -156. || x0>156.) return;
                const double slope=x0==x1?0.:(y1-y0)/(x1-x0);
                if (x0< -156.) {y0+=(-156.-x0)*slope;x0=-156.;}
                if (x1>156.) {y1+=(156.-x1)*slope;x1=156.;}
                paint->AddLine({mid.x+float(x0),mid.y-float(y0)},{mid.x+float(x1),mid.y-float(y1)},lineColor,2.4f);
            };
            paint->PushClipRect(nearCorner,farCorner,true);
            for (float dx=-144;dx<150;dx+=16) paint->AddLine({mid.x+dx,nearCorner.y},{mid.x+dx,farCorner.y},IM_COL32(46,81,94,105));
            for (float dy=-64;dy<65;dy+=16) paint->AddLine({nearCorner.x,mid.y+dy},{farCorner.x,mid.y+dy},IM_COL32(46,81,94,105));
            for (auto& segmentXY:gap.at("outline_um")) drawEdge(segmentXY);
            paint->PopClipRect();
            const auto tick=mid.x+102;
            for (float sy:{-1.f,1.f}) {
                float yy=mid.y+sy*32;
                paint->AddLine({tick-12,yy},{tick+12,yy},teal,1.8f);
                paint->AddTriangleFilled({tick,yy},{tick-4,yy-8*sy},{tick+4,yy-8*sy},teal);
            }
            paint->AddLine({tick,mid.y-32},{tick,mid.y+32},teal,1.6f);
            char sizeText[84];
            const auto across=liningDimension(clear*.001);
            const auto along=liningDimension(gap.at("length_mm").get<double>());
            // Twelve decimal places in qm would overlap the other dimension.
            if (across.decimals(2)>9) std::snprintf(sizeText,sizeof(sizeText),"%.3e m",clear*1.e-6);
            else std::snprintf(sizeText,sizeof(sizeText),"%.*f %s",across.decimals(2),across.value,across.unit);
            label(paint,x+16,y+183,sizeText,lineColor,21,true);
            if (along.decimals()>9) std::snprintf(sizeText,sizeof(sizeText),"Longueur   %.3e m",gap.at("length_mm").get<double>()*.001);
            else std::snprintf(sizeText,sizeof(sizeText),"Longueur   %.*f %s",along.decimals(),along.value,along.unit);
            label(paint,x+155,y+189,sizeText,guide,14);
        }
    }
}
