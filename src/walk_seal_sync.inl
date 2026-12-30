// SPDX-License-Identifier: GPL-3.0-or-later
// Inside VerticalFrame. One vertex per joint, shared across every incident
// module. The removable inner barrier is separate from the architectural solids.
#include "walk_seal_fine.inl"
struct Skin {
    using Tri=WalkIntegrity::Triangle;
    std::vector<Point> nodes;
    std::vector<Tri> reference,physical,portCovers;
    std::vector<std::string> owners;
    std::vector<FineBoundary::Gap> cracks;
    std::vector<LiningSurface::Patch> probePatches;
    std::set<double> decks;
} barrier;

void line_hull(Walk& w,const WalkBuilding& b,const Json& edits) {
    auto& env=*b.envelope;
    auto& def=*env.seal;
    barrier={};
    auto info=env.skin_status();
    info["fine_gaps"]=Json::array();
    const bool precise=env.micrometres();
    const bool nano=env.nanometres();
    const bool pico=env.picometres();
    const bool femto=env.femtometres();
    const bool atto=env.attometres();
    const bool zepto=env.zeptometres();
    const bool yocto=env.yoctometres();
    const bool ronto=env.rontometres();
    const bool subquecto=env.subquectometres();
    const bool quecto=env.quectometres();
    const double tolerance=FineBoundary::toleranceFor(env);
    const bool stepped=env.explicit_step();
    if (stepped) {
        info["cut_step_m"]=env.minimum_cut();
        info["weld_steps"]=tolerance/env.minimum_cut();
    }
    if (subquecto) {
        info["subqm_m"]=1.e-33;
        info["weld_subqm"]=tolerance*1.e33;
    }
    if (quecto) info["weld_qm"]=tolerance*1.e30;
    if (ronto) info["weld_rm"]=tolerance*1.e27;
    if (yocto) info["weld_ym"]=tolerance*1.e24;
    if (zepto) info["weld_zm"]=tolerance*1.e21;
    if (atto) info["weld_am"]=tolerance*1.e18;
    if (femto) info["weld_fm"]=tolerance*1.e15;
    if (pico) info["weld_pm"]=tolerance*1.e12;
    if (nano) info["weld_nm"]=tolerance*1.e9;
    info["weld_mm"]=tolerance*1000.;
    if (precise) {
        info["weld_um"]=tolerance*1.e6;
        info["minimum_cut_m"]=env.minimum_cut();
    }
    info["protected_cuts"]=0;
    std::map<double,BorderShift> shifts;
    for (auto& [id,v]:edits.items()) if (v.contains("contours")) {
        BorderShift edge(b.source.at(id).at("contours"),v.at("contours"));
        if (!edge.spans.empty()) shifts.emplace(b.z(id),std::move(edge));
    }
    std::map<std::string,std::vector<std::array<unsigned,3>>> panels;
    for (auto& f:def.at("faces"))
        panels[f[0].get<std::string>()].push_back({f[1].get<unsigned>(),f[2].get<unsigned>(),f[3].get<unsigned>()});
    auto& nodes=barrier.nodes;
    for (auto& p:def.at("points"))
        nodes.emplace_back(p[0].get<double>(),p[1].get<double>(),warp(p[2].get<double>()));
    std::vector<Point> sum(nodes.size(),Point(0));
    std::vector<unsigned> count(nodes.size());
    std::vector<Point> first(nodes.size(),Point(0));
    std::vector<double> span(nodes.size());
    std::map<std::string,std::vector<Opening>> holes;
    unsigned adjusted=0;
    for (auto& [id,faces]:panels) {
        const auto& src=env.source->at(id);
        const auto& item=env.get(id);
        std::set<unsigned> used;
        for (auto& f:faces) used.insert(f.begin(),f.end());
        auto rot=glm::angleAxis(glm::radians(value(src,"yaw")),Point(0,0,1));
        auto turn=glm::angleAxis(glm::radians(value(item,"yaw")),Point(0,0,1));
        Point scale(value(item,"sx"),value(item,"sy"),value(item,"sz"));
        Point pivot(value(src,"x"),value(src,"y"),warp(value(src,"z")));
        Point pos(value(item,"x"),value(item,"y"),warp(value(item,"z")));
        auto datumId=src.at("frame").at("deck").get<std::string>();
        if (item.value("follow",true) && b.items.contains(datumId) && shifts.contains(b.z(datumId)))
            pos+=Point(shifts.at(b.z(datumId)).offset(XY(pivot),5.),0);
        auto space=hull_space(item,src);
        for (auto k:used) {
            auto q=glm::conjugate(rot)*(nodes[k]-pivot);
            Point target=pos+turn*(scale*space.deform(q));
            if (!count[k]) first[k]=target;
            else span[k]=std::max(span[k],glm::distance(target,first[k]));
            sum[k]+=target;
            ++count[k];
        }
        // Cut the backing at the same jambs as the outer barrier. Depth extends
        // through the mounting frame only, never through an opposite module.
        for (auto& h:item.at("openings")) if (h.at("open").get<bool>()) {
            auto f=space.base;
            double low=space.bottom+value(h,"sill")/scale.z;
            Point center=pos+turn*(scale*space.deform(Point(f.world((value(h,"at")*2-1)*f.half.x,0),low)));
            double depth=f.half.y*space.depthScale+2.;
            holes[id].push_back({Footprint(XY(center),{value(h,"width")*.5,depth},XY(turn*Point(f.axis,0))),
                                 center.z-.0001,center.z+value(h,"height")+.0001});
        }
        // Keep voluntarily protected edge loops separate even when a panel
        // has several. Transfer their local clearance boxes to the backing.
        if (auto hit=env.modifiedMeshes.find(id);hit!=env.modifiedMeshes.end() && !hit->second->protectedEdges.empty()) {
            auto& g=*hit->second;
            auto moves=g.mesh.read(item);
            std::map<unsigned,std::set<unsigned>> linked;
            for (auto [a,c]:g.protectedEdges) {linked[a].insert(c);linked[c].insert(a);}
            while (!linked.empty()) {
                std::vector<unsigned> pending{linked.begin()->first};
                Point lo(1.e20),hi(-1.e20);
                unsigned vertices=0;
                while (!pending.empty()) {
                    auto k=pending.back();pending.pop_back();
                    if (!linked.contains(k)) continue;
                    auto p=g.mesh.points.at(k);
                    if (moves.contains(k)) p+=moves.at(k);
                    p.z=warp(p.z+value(src,"z"))-value(src,"z");
                    p=scale*space.deform(p);
                    lo=glm::min(lo,p);hi=glm::max(hi,p);++vertices;
                    for (auto n:linked.at(k)) pending.push_back(n);
                    linked.erase(k);
                }
                if (vertices<3) continue;
                auto half=(hi-lo)*.5+Point(.0001);
                int depth=half.x<half.y?0:1;
                if (half.z<half[depth]) depth=2;
                half[depth]+=1.;
                auto mid=pos+turn*((hi+lo)*.5);
                holes[id].push_back({Footprint(XY(mid),XY(half),XY(turn*Point(1,0,0))),mid.z-half.z,mid.z+half.z});
            }
        }
    }
    info["bridged_nodes"]=std::ranges::count_if(span,[](double d){return d>.0001;});
    info["max_joint_m"]=*std::ranges::max_element(span);
    for (std::size_t k=0;k<nodes.size();++k) if (count[k]) {
        auto mean=sum[k]/double(count[k]);
        if (glm::distance(mean,nodes[k])>1.e-6) ++adjusted;
        nodes[k]=precise?mean:Point(glm::vec3(mean));
    }
    Layer layer;layer.count=1;
    unsigned cuts=0;
    for (auto& [id,faces]:panels) {
        const auto& item=env.get(id);
        LiningSurface surface;
        // Anchor before computing the barycentric cut centre. Two points
        // a picometre apart can round to one world position in a large scene.
        Point anchor(0);
        bool local=pico && !item.at("lining_cuts").empty();
        if (local) {
            const auto& spec=item.at("lining_cuts").front();
            const auto& f=def.at("faces").at(spec.at("face").get<unsigned>());
            auto a=nodes[f[1].get<unsigned>()];
            anchor=a+(nodes[f[2].get<unsigned>()]-a)*value(spec,"u")
                    +(nodes[f[3].get<unsigned>()]-a)*value(spec,"v");
        }
        using Vertex=FineBoundary::Vertex;
        for (auto f:faces) {
            Skin::Tri tri{nodes[f[0]],nodes[f[1]],nodes[f[2]]};
            barrier.reference.push_back(tri);barrier.owners.push_back(id);
            if (item.at("lining")=="open") {
                barrier.portCovers.push_back(tri);
                if (pico) barrier.probePatches.push_back({Point(0),{{tri[0],tri[1],tri[2]}}});
                continue;
            }
            if (item.at("lining")!="sealed" || !item.at("visible").get<bool>()) continue;

            surface.physical.push_back({Vertex(tri[0])-anchor,Vertex(tri[1])-anchor,Vertex(tri[2])-anchor});
        }
        if (item.at("lining")!="sealed" || !item.at("visible").get<bool>()) continue;
        const auto reference=surface.physical;
        for (auto& hole:holes[id]) {
            auto& f=hole.frame;
            auto basis=glm::transpose(glm::dmat3(Point(f.axis,0),Point(f.other(),0),Point(0,0,1)));
            Point p(f.center,(hole.bottom+hole.top)*.5);
            if (surface.trim(Vertex(p)-anchor,basis,Point(f.half,(hole.top-hole.bottom)*.5),true)) ++cuts;
        }
        Point origin(0);
        // Intentional voids take precedence, even where an unprotected cut
        // touches the jamb. Keep only the material actually removed as a cap.
        struct Tool {unsigned index;Vertex center;lining::Frame basis;Point half;};
        std::vector<Tool> tools;
        if (env.fine()) {
            auto& actions=item.at("lining_cuts");
            for (bool protect:{true,false}) for (unsigned j=0;j<actions.size();++j) {
                auto& spec=actions[j];
                if (spec.at("protected").get<bool>()!=protect) continue;
                auto& f=def.at("faces").at(spec.at("face").get<unsigned>());
                Point a=nodes[f[1].get<unsigned>()],u=nodes[f[2].get<unsigned>()]-a,v=nodes[f[3].get<unsigned>()]-a;
                auto n=glm::cross(u,v);
                if (glm::length(n)<1.e-8) continue;
                n=glm::normalize(n);
                auto x=glm::cross(Point(0,0,1),n);
                if (glm::length(x)<1.e-6) x=u;
                x=glm::angleAxis(glm::radians(value(spec,"angle")),n)*glm::normalize(x);
                const auto edgeU=Vertex(nodes[f[2].get<unsigned>()])-Vertex(a);
                const auto edgeV=Vertex(nodes[f[3].get<unsigned>()])-Vertex(a);
                auto p=(Vertex(a)-anchor)+edgeU*value(spec,"u")+edgeV*value(spec,"v");
                lining::Frame basis(edgeU,edgeV,Vertex(x));
                if (auto* offset=env.offset_unit(spec)) {
                    const auto& raw=spec.at(offset->key);
                    const auto shift=offset->perMicron?
                        lining::metres(lining::Real::integer(raw.get<long long>()),offset->perMicron):
                        lining::decimalOffset(offset->digits(raw),offset->powerPerMicron);
                    p=p+basis.x*shift;
                }
                Point half(value(spec,"width")*.5,value(spec,"height")*.5,.1);
                if (!surface.trim(p,basis,half,protect)) continue;
                if (precise && origin==Point(0)) origin=Point(glm::vec3((p+anchor).rounded()));
                if (protect) info["protected_cuts"]=info["protected_cuts"].get<int>()+1;
                else tools.push_back({j,p,basis,half});
            }
        }
        if (!tools.empty() || !surface.caps.empty()) {
            FineBoundary weld(tolerance);
            surface.weld(weld,0,reference);
        }
        auto& emitted=surface.physical;
        auto& caps=surface.caps;
        // Unchanged triangles cancel identically. Compare all other perimeters
        // including unregistered discrepancies, without classifying by size.
        if (!caps.empty() || emitted!=reference) {
            FineBoundary audit(tolerance);
            for (auto& t:reference) audit.add(t,1);
            for (auto& t:emitted) audit.add(t,-1);
            for (auto& t:caps) audit.add(t,-1);
            for (auto& gap:audit.measure()) {
                gap.origin=anchor;
                auto at=(gap.center+anchor).rounded();
                Json indices=Json::array();
                for (auto& tool:tools) {
                    if (std::ranges::any_of(gap.rim,[&](Vertex p) {
                        auto q=tool.basis.project(p-tool.center);
                        for (int k=0;k<3;++k) {
                            auto dist=q[k]<0?-q[k]:q[k];
                            if (dist-tool.half[k]>tolerance*2.) return false;
                        }
                        return true;
                    })) indices.push_back(tool.index);
                }
                info["fine_gaps"].push_back({{"module",id},{"point",{at.x,at.y,at.z}},
                    {"width_mm",gap.width*1000.},{"length_mm",gap.length*1000.},{"area_m2",gap.area},
                    {"perimeter_m",gap.perimeter},{"closed_loop",gap.closed},{"cuts",indices}});
                if (precise) {
                    auto& row=info["fine_gaps"].back();
                    if (stepped) {
                        const auto& scale=env.step_scale();
                        row["width_steps"]=gap.width*scale.perMetre;
                        row["length_steps"]=gap.length*scale.perMetre;
                        row["area_steps2"]=gap.area*scale.areaScale;
                        row["local_guard_m"]={gap.center.x.guard,gap.center.y.guard,gap.center.z.guard};
                        if (scale.format>=43)
                            row["local_extra_m"]={gap.center.x.extra,gap.center.y.extra,gap.center.z.extra};
                        if (scale.format>=48)
                            row["local_remainder_m"]={gap.center.x.remainder,gap.center.y.remainder,gap.center.z.remainder};
                    }
                    if (subquecto) {
                        row["width_subqm"]=gap.width*1.e33;
                        row["length_subqm"]=gap.length*1.e33;
                        row["area_subqm2"]=gap.area*1.e66;
                    }
                    if (quecto) {
                        row["width_qm"]=gap.width*1.e30;
                        row["length_qm"]=gap.length*1.e30;
                        row["area_qm2"]=gap.area*1.e60;
                    }
                    if (ronto) {
                        row["width_rm"]=gap.width*1.e27;
                        row["length_rm"]=gap.length*1.e27;
                        row["area_rm2"]=gap.area*1.e54;
                        row["local_tail_m"]={gap.center.x.tail,gap.center.y.tail,gap.center.z.tail};
                    }
                    if (yocto) {
                        row["width_ym"]=gap.width*1.e24;
                        row["length_ym"]=gap.length*1.e24;
                        row["area_ym2"]=gap.area*1.e48;
                    }
                    if (zepto) {
                        row["width_zm"]=gap.width*1.e21;
                        row["length_zm"]=gap.length*1.e21;
                        row["area_zm2"]=gap.area*1.e42;
                    }
                    if (atto) {
                        row["width_am"]=gap.width*1.e18;
                        row["length_am"]=gap.length*1.e18;
                        row["area_am2"]=gap.area*1.e36;
                    }
                    if (femto) {
                        row["width_fm"]=gap.width*1.e15;
                        row["length_fm"]=gap.length*1.e15;
                        row["area_fm2"]=gap.area*1.e30;
                        row["local_residual_m"]={gap.center.x.lo,gap.center.y.lo,gap.center.z.lo};
                    }
                    if (pico) {
                        row["width_pm"]=gap.width*1.e12;
                        row["length_pm"]=gap.length*1.e12;
                        row["area_pm2"]=gap.area*1.e24;
                        row["origin_m"]={anchor.x,anchor.y,anchor.z};
                        row["local_m"]={gap.center.x.hi,gap.center.y.hi,gap.center.z.hi};
                    }
                    if (nano) {
                        row["width_nm"]=gap.width*1.e9;
                        row["length_nm"]=gap.length*1.e9;
                        row["area_nm2"]=gap.area*1.e18;
                    }
                    row["width_um"]=gap.width*1.e6;
                    row["length_um"]=gap.length*1.e6;
                    row["area_mm2"]=gap.area*1.e6;
                    for (auto& edge:gap.projection)
                        row["outline_um"].push_back({edge[0].x*1.e6,edge[0].y*1.e6,edge[1].x*1.e6,edge[1].y*1.e6});
                }
                barrier.cracks.push_back(std::move(gap));
            }
        }
        if (pico) {
            // Trace through the original, unrounded faces, including only
            // the virtual plugs made from declared openings.
            auto& patch=barrier.probePatches.emplace_back();
            patch.origin=anchor;
            patch.triangles=emitted;
            patch.triangles.insert(patch.triangles.end(),caps.begin(),caps.end());
        }
        // Only the final render mesh, pedestrian raster and coarse flood
        // need rounded world coordinates. Keep the unrounded probes above.
        auto world=[&](const LiningSurface::Tri& t) {
            return Skin::Tri{(t[0]+anchor).rounded(),(t[1]+anchor).rounded(),(t[2]+anchor).rounded()};
        };
        for (auto& t:caps) barrier.portCovers.push_back(world(t));
        if (emitted.empty()) continue;
        LiningSurface::Display display;
        display.reserve(emitted.size());
        for (auto& t:emitted) display.push_back(world(t));
        barrier.physical.insert(barrier.physical.end(),display.begin(),display.end());
        append_lining(w,layer,display,origin);
    }
    // Only subtract occupied cells. The source mask, including all other
    // obstacles, is restored by detach before the next projection.
    unsigned cells=0;
    for (auto& [tile,stamp]:layer.tiles) {
        auto& m=w.map.levels.at(tile.z);
        for (int row=0;row<side;++row) {
            auto bits=stamp.obstacle[row];
            while (bits) {
                int k=(tile.y*side+row)*w.map.w+tile.x*side+std::countr_zero(bits);
                bits&=bits-1;
                if (!(m.at(k/8)&(1u<<(k&7)))) continue;
                if (barrier.decks.insert(tile.z).second) {
                    saved.try_emplace(tile.z,m);w.map.invalidate(tile.z);
                }
                set(m,k,false);++cells;
            }
        }
    }
    info["adjusted_nodes"]=adjusted;
    info["triangles"]=barrier.physical.size();
    info["cutouts"]=cuts;
    info["blocked_cells"]=cells;
    report["seal"]=std::move(info);
}
