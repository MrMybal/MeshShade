// SPDX-License-Identifier: GPL-3.0-or-later
// Inside the F8 hull tools. Report measured contours, not requested sizes.
ImGui::SameLine();
const auto scan=structure_report().at("seal");
const auto& fine=scan.at("fine_gaps");
auto caption="Fentes    /    "+std::to_string(fine.size());
if (button(caption.c_str(),half,!fine.empty(),30)) ImGui::OpenPopup("Fentes fines");
ImGui::SetNextWindowPos({width-right-24,112},ImGuiCond_Appearing);
ImGui::SetNextWindowSize({right,std::min(height-144,506.f)});
if (ImGui::BeginPopup("Fentes fines")) {
    const auto span=ImGui::GetContentRegionAvail().x,partWidth=(span-8)*.5f;
    ImGui::PushFont(cyui::boldFont(),22);ImGui::TextUnformatted("Fentes du doublage");ImGui::PopFont();
    const bool precise=env.micrometres();
    const bool nano=env.nanometres();
    const bool pico=env.picometres();
    const bool femto=env.femtometres();
    const bool atto=env.attometres();
    const bool zepto=env.zeptometres();
    const bool yocto=env.yoctometres();
    const bool ronto=env.rontometres();
    const bool quecto=env.quectometres();
    const bool subquecto=env.subquectometres();
    const bool stepped=env.explicit_step();
    const unsigned power=stepped?env.step_scale().offset.powerPerMicron:27u;
    const bool finer=power>=33;
    const auto toleranceUnit=quecto?"qm":ronto?"rm":yocto?"ym":zepto?"zm":
        atto?"am":femto?"fm":pico?"pm":nano?"nm":precise?"µm":"mm";
    if (power>=39)
        ImGui::TextColored(dim,"Tolérance   %.3g m    /    %d découpe(s) protégée(s)",
                           env.step_scale().tolerance,scan.at("protected_cuts").get<int>());
    else ImGui::TextColored(dim,"Tolérance   %.*f %s    /    %d découpe(s) protégée(s)",subquecto?int(power)-22:2,
                       subquecto?scan.at("weld_qm").get<double>():scan.at("weld_mm").get<double>()*.001/env.minimum_cut(),toleranceUnit,
                       scan.at("protected_cuts").get<int>());
    ImGui::Separator();
    if (fine.empty()) ImGui::TextColored(bright,"Aucun bord résiduel sur les panneaux en place");
    else {
        s.fineIndex=std::clamp(s.fineIndex,0,int(fine.size())-1);
        auto& defect=fine[s.fineIndex];
        auto owner=defect.at("module").get<std::string>();
        auto& coord=defect.at("point");
        glm::dvec3 point(coord[0].get<double>(),coord[1].get<double>(),coord[2].get<double>());
        ImGui::TextColored(gold,power>=36?"%d/%d  %s":"%d / %d    %s",s.fineIndex+1,int(fine.size()),owner.c_str());
        // Different slits may have identical rounded XYZ positions. Identify
        // the editable cut and its exact signed offset before a user repairs it.
        if (femto && defect.at("cuts").size()==1) {
            unsigned index=defect.at("cuts")[0].get<unsigned>();
            const auto& spec=env.get(owner).at("lining_cuts").at(index);
            if (auto* offset=env.offset_unit(spec)) {
                ImGui::SameLine();
                auto text=offset->digits(spec.at(offset->key));
                // Place the decimal point in the exact digits. At 1 µm a
                // double value in qm would discard the entire fraction.
                if (offset->powerPerMicron>24) {
                    const auto fractionalDigits=offset->powerPerMicron-24;
                    const auto first=text.front()=='-'?1u:0u;
                    if (text.size()<=first+fractionalDigits) text.insert(first,first+fractionalDigits+1-text.size(),'0');
                    text.insert(text.size()-fractionalDigits,1,'.');
                }
                if (power>=39) {
                    const float size=power>=51?12.f:power>=45?13.f:14.f;
                    ImGui::PushFont(cyui::uiFont(),text.size()>67?9.f:text.size()>57?10.f:text.size()>53?11.f:size);
                }
                ImGui::TextColored(bright,finer?"#%u  %s%s %s":subquecto?"Déc. %u  %s%s %s":"   Découpe %u    %s%s %s",index+1,
                    text.front()=='-'?"":"+",text.c_str(),offset->symbol);
                if (power>=39) ImGui::PopFont();
                if (power>=39 && text.size()>53 && ImGui::IsItemHovered()) {
                    ImGui::BeginTooltip();
                    ImGui::PushFont(cyui::uiFont(),16.f);
                    ImGui::Text("Découpe %u    /    Décalage exact",index+1);
                    ImGui::Text("%s%s %s",text.front()=='-'?"":"+",text.c_str(),offset->symbol);
                    ImGui::PopFont();
                    ImGui::EndTooltip();
                }
            }
        }
        const auto across=liningDimension(defect.at("width_mm").get<double>());
        const auto along=liningDimension(defect.at("length_mm").get<double>());
        if (power>=39)
            ImGui::Text("Largeur   %.8g m    /    Longueur   %.8g m",
                        defect.at("width_mm").get<double>()*.001,defect.at("length_mm").get<double>()*.001);
        else ImGui::Text("Largeur   %.*f %s    /    Longueur   %.*f %s",
                    across.decimals(),across.value,across.unit,along.decimals(),along.value,along.unit);
        int digits=pico?12:nano?9:precise?6:3;
        ImGui::Text("X %.*f  Y %.*f  Z %.*f m",digits,point.x,digits,point.y,digits,point.z);
        auto locate=[&]() {select(owner);s.center=XY(point);s.scale=area.x/16.;};
        if (button("Localiser",partWidth,false,29)) {locate();ImGui::CloseCurrentPopup();}
        ImGui::SameLine();if (button("Suivante",partWidth,false,29)) s.fineIndex=(s.fineIndex+1)%int(fine.size());
        if (!defect.at("cuts").empty()) {
            auto apply=[&](bool protect) {
                locate();
                auto list=env.get(owner).at("lining_cuts");
                for (auto k=defect.at("cuts").rbegin();k!=defect.at("cuts").rend();++k) {
                    auto idx=k->get<unsigned>();
                    if (protect) list[idx]["protected"]=true;
                    else list.erase(idx);
                }
                change({{"lining_cuts",list}});ImGui::CloseCurrentPopup();
            };
            if (button("Colmater",partWidth,true,30)) apply(false);
            ImGui::SameLine(); if (button("Protéger",partWidth,false,30)) apply(true);
        } else ImGui::TextWrapped("Écart sans découpe associée. Vérifier la déformation du module.");
    }
    ImGui::Separator();
    ImGui::TextColored(bright,"Panneau sélectionné    /    %s",s.selection.c_str());
    auto& selectedPanel=env.get(s.selection);
    if (selectedPanel.contains("lining_cuts") && selectedPanel.at("lining")=="sealed" && selectedPanel.at("visible").get<bool>()) {
        auto list=selectedPanel.at("lining_cuts");
        auto count=std::ranges::count_if(list,[](const Json& cut){return cut.at("protected").get<bool>();});
        if (count) {
            if (button("Gérer les passages réservés",span,false,27)) ImGui::OpenPopup("Passages fins");
            if (ImGui::BeginPopup("Passages fins")) {
                for (unsigned j=0;j<list.size();++j) if (list[j].at("protected").get<bool>()) {
                    ImGui::PushID(int(j));
                    const auto amount=liningDimension(list[j].at("width").get<double>()*1000.);
                    if (amount.decimals()>18)
                        ImGui::Text("Face %d     %.8g m",list[j].at("face").get<int>(),list[j].at("width").get<double>());
                    else ImGui::Text("Face %d     %.*f %s",list[j].at("face").get<int>(),amount.decimals(),amount.value,amount.unit);
                    ImGui::SameLine();
                    if (button("Libérer",100,false,26)) {
                        list[j]["protected"]=false;change({{"lining_cuts",list}});ImGui::CloseCurrentPopup();
                    }
                    ImGui::PopID();
                }
                ImGui::EndPopup();
            }
        }
        ImGui::TextColored(dim,"Essai sur la face offrant le plus de place");
        double widthM,lengthM;
        const auto scale=lining::stepsPerQm(power);
        const auto stepQm=(lining::Real(1.)/scale).hi;
        if (subquecto && s.qmPower!=power) {
            s.qmPower=power;
            s.subWidthQm=(lining::Real(100.)/scale).hi;
            s.subLengthQm=1.2e29;
        }
        const auto inputQm=[power,scale,stepQm](const char* label,double& qm,double upper,double fast) {
            // Avoid displaying one step as 9.999999999999999e-22 qm.
            // For short step counts 15 digits still distinguish adjacent inputs.
            const char* format=power>=45 && qm*scale.hi<1.e14?"%.15g":"%.16g";
            ImGui::InputDouble(label,&qm,stepQm,fast,format);
            qm=std::clamp(qm,stepQm,upper);
            return lining::inputMetres(qm,scale,power);
        };
        ImGui::SetNextItemWidth(span*.6f);
        if (subquecto) {
            widthM=inputQm("Largeur (qm)",s.subWidthQm,
                           std::nextafter(1.e30,0.),(lining::Real(100.)/scale).hi);
        } else if (pico) {
            auto& cutWidth=quecto?s.widthQm:ronto?s.widthRm:yocto?s.widthYm:
                zepto?s.widthZm:atto?s.widthAm:femto?s.widthFm:s.widthPm;
            const double unit=quecto?1.e30:ronto?1.e27:yocto?1.e24:zepto?1.e21:atto?1.e18:femto?1.e15:1.e12;
            const auto widthLabel=std::string("Largeur (")+toleranceUnit+")";
            ImGui::InputDouble(widthLabel.c_str(),&cutWidth,1,100,ronto?"%.16g":"%.0f");
            cutWidth=std::clamp(std::round(cutWidth),1.,atto?std::nextafter(unit,0.):unit-1.);
            widthM=ronto?lining::decimalMetres(cutWidth,quecto?24:21).hi:
                yocto?lining::metres(cutWidth,1000000000000000000LL).hi:cutWidth/unit;
        } else {
            auto& cutWidth=nano?s.widthNm:precise?s.widthUm:s.fineWidth;
            const int unit=nano?1000000000:precise?1000000:1000;
            ImGui::InputInt(nano?"Largeur (nm)":precise?"Largeur (µm)":"Largeur (mm)",&cutWidth,1,10);
            cutWidth=std::clamp(cutWidth,1,unit-1);
            widthM=double(cutWidth)/unit;
        }
        ImGui::SetNextItemWidth(span*(yocto?.67f:.6f));
        if (subquecto) {
            lengthM=inputQm("Longueur (qm)",s.subLengthQm,
                            4.e30,(lining::Real(1000.)/scale).hi);
        } else if (nano) {
            auto& cutLength=quecto?s.lengthRm:ronto?s.lengthYm:yocto?s.lengthZm:zepto?s.lengthAm:
                atto?s.lengthFm:femto?s.lengthPm:pico?s.lengthNm:s.lengthMicrons;
            const double unit=quecto?1.e27:ronto?1.e24:yocto?1.e21:zepto?1.e18:atto?1.e15:femto?1.e12:pico?1.e9:1.e6;
            const auto lengthUnit=quecto?"rm":ronto?"ym":yocto?"zm":zepto?"am":atto?"fm":femto?"pm":pico?"nm":"µm";
            const auto lengthLabel=std::string("Longueur (")+lengthUnit+")";
            ImGui::InputDouble(lengthLabel.c_str(),&cutLength,1,1000,ronto?"%.15g":"%.3f");
            cutLength=std::clamp(cutLength,.001,4.*unit);
            const double ticks=std::round(cutLength*1000.);
            lengthM=ronto?lining::decimalMetres(ticks,quecto?24:21).hi:
                yocto?lining::metres(ticks,1000000000000000000LL).hi:ticks/(unit*1000.);
        } else {
            auto& cutLength=precise?s.lengthUm:s.fineLength;
            const int unit=precise?1000000:1000;
            ImGui::InputInt(precise?"Longueur (µm)":"Longueur (mm)",&cutLength,precise?1000:10,precise?10000:100);
            cutLength=std::clamp(cutLength,1,4*unit);
            lengthM=double(cutLength)/unit;
        }
        if (list.size()<16 && button("Découper une fente d’essai",span,false,30)) {
            double best=0;
            unsigned face=0;
            double u=0,vv=0;
            auto& nodes=seal_nodes();
            auto& faces=env.seal->at("faces");
            for (unsigned k=0;k<faces.size();++k) if (faces[k][0]==s.selection) {
                auto p=nodes[faces[k][1].get<unsigned>()],q=nodes[faces[k][2].get<unsigned>()],r=nodes[faces[k][3].get<unsigned>()];
                auto a=glm::distance(q,r),bLen=glm::distance(p,r),c=glm::distance(p,q);
                double perimeter=a+bLen+c;
                if (perimeter<.001) continue;
                auto radius=glm::length(glm::cross(q-p,r-p))/perimeter;
                if (radius>best) {best=radius;face=k;u=bLen/perimeter;vv=c/perimeter;}
            }
            if (best>.001) {
                list.push_back({{"face",face},{"u",u},{"v",vv},{"width",widthM},
                                {"height",lengthM},{"angle",0.},{"protected",false}});
                change({{"lining_cuts",list}}); ImGui::CloseCurrentPopup();
            }
        }
        if (count < int(list.size()) && button("Colmater ce panneau",span,false,28)) {
            Json keep=Json::array();
            for (auto& cut:list) if (cut.at("protected").get<bool>()) keep.push_back(cut);
            change({{"lining_cuts",keep}}); ImGui::CloseCurrentPopup();
        }
    } else ImGui::TextWrapped("Sélectionner un module avec un panneau en place.");
    if (button("Fermer",span,false,27)) ImGui::CloseCurrentPopup();
    ImGui::EndPopup();
}
