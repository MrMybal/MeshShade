// SPDX-License-Identifier: GPL-3.0-or-later
// Included in Session::register_tools().
{
    const Json id{{"type","string"},{"minLength",1},{"maxLength",80}};
    const Json flag{{"type","boolean"}};
    const Json stops{{"type","array"},{"items",id},{"maxItems",64}};
    const Json point{{"type","array"},{"minItems",2},{"maxItems",2},{"items",numeric(-10000,10000)}};
    const Json ring{{"type","array"},{"minItems",3},{"maxItems",512},{"items",point}};
    const Json stations{{"type","array"},{"minItems",3},{"maxItems",3},{"items",numeric(-60,60)}};
    const Json moved_vertex=arguments({{"vertex",{{"type","integer"},{"minimum",0},{"maximum",65534}}},
        {"delta",stations}},{"vertex","delta"});
    const Json aperture=arguments({{"at",numeric(0,1)},{"width",numeric(0,60)},{"height",numeric(0,32)},
        {"sill",numeric(0,32)},{"open",flag}},{"at","width","height","sill","open"});
    const Json indexId{{"type","integer"},{"minimum",0},{"maximum",1999999}};
    const Json cutDimension{{"type","number"},{"minimum",WalkEnvelope::latest_scale().offset.minimum},{"maximum",4}};
    const auto liningCut=arguments({{"face",indexId},{"u",numeric(0,1)},{"v",numeric(0,1)},
        {"offset_steps",{{"anyOf",{Json{{"type","integer"}},Json{{"type","string"},{"minLength",1},{"maxLength",WalkEnvelope::latest_scale().offset.powerPerMicron+2}}}},
            {"description","Signed displacement on the rotated width axis in project steps, up to +/- 1 micrometre. Use the project's minimum_cut_m from walk.seal. Format 37 uses 1e-36 m. Each later lining format divides the step by 1000. Use decimal strings for large integers. Omit other offsets."}}},
        {"offset_subqm",{{"anyOf",{Json{{"type","integer"}},Json{{"type","string"},{"minLength",1},{"maxLength",29}}}},
            {"description","Format 36. Steps of 0.001 qm (1e-33 m) on the rotated width axis, up to +/- 10^27. Use signed decimal strings for large integers. Omit other offsets."}}},
        {"offset_qm",{{"anyOf",{Json{{"type","integer"}},Json{{"type","string"},{"minLength",1},{"maxLength",26}}}},
            {"description","Format 35. Quectometres on the rotated width axis, up to +/- 10^24. Use signed decimal strings for large integers. Omit other offsets."}}},
        {"offset_rm",{{"anyOf",{Json{{"type","integer"}},Json{{"type","string"},{"minLength",1},{"maxLength",23}}}},
            {"description","Format 34. Rontometres on the rotated width axis, up to +/- 10^21. Use signed decimal strings for large integers, e.g. -999999999999999999999. Omit other offsets."}}},
        {"offset_ym",{{"type","integer"},{"minimum",-1000000000000000000LL},{"maximum",1000000000000000000LL},
            {"description","Format 33. Signed integer offset on the rotated width axis in yoctometres. Omit other offsets. Preserve integer precision."}}},
        {"offset_zm",{{"type","integer"},{"minimum",-1000000000000000LL},{"maximum",1000000000000000LL},
            {"description","Format 32. Signed offset along the rotated width axis in zeptometres. Omit other offsets."}}},
        {"offset_am",{{"type","integer"},{"minimum",-1000000000000LL},{"maximum",1000000000000LL},
            {"description","Format 31. Signed offset along the width axis in attometres. Omit offset_fm."}}},
        {"offset_fm",{{"type","integer"},{"minimum",-1000000000},{"maximum",1000000000},
            {"description","Format 30. Offset from the barycentric anchor along the rotated width axis in femtometres."}}},
        {"width",cutDimension},{"height",cutDimension},{"angle",numeric(-360,360)},{"protected",flag}},
        {"face","u","v","width","height","angle","protected"});
    const auto repair=arguments({{"issue",indexId},{"face",indexId},
        {"action",{{"enum",{"seal","protect","release","relax","reverse","discard"}}}}},{"issue","action"});
    const auto topologyOp=arguments({
        {"op",{{"enum",{"add_vertex","delete_vertex","add_edge","delete_edge","add_face","delete_face","split_face","split_edge"}}}},
        {"position",{{"type","array"},{"items",numeric(-10000,10000)},{"minItems",3},{"maxItems",3}}},
        {"vertices",{{"type","array"},{"items",indexId},{"minItems",2},{"maxItems",3}}},
        {"vertex",indexId},{"face",indexId},{"part",indexId}},{"op"});
    const Json panels{{"type","array"},{"minItems",1},{"maxItems",128},
        {"description","Atomic edits in metres. Spine [fraction,bottom,top], profile [height fraction,offset]. Opening at along length. Sculpt updates vertex IDs with absolute local XYZ deltas. Zero restores a vertex, an empty sculpt array clears the module."},
        {"items",arguments({{"id",id},{"kind",{{"enum",{"wall","facade","hull"}}}},{"name",id},{"level",id},
            {"a",point},{"b",point},{"height",numeric(0,32)},{"thickness",numeric(0,5)},
            {"x",numeric(-10000,10000)},{"y",numeric(-10000,10000)},{"z",numeric(-10000,10000)},
            {"yaw",numeric(-10000,10000)},{"sx",numeric(0,6)},{"sy",numeric(0,6)},{"sz",numeric(0,6)},
            {"openings",{{"type","array"},{"items",aperture},{"maxItems",24}}},
            {"spine",{{"type","array"},{"items",stations},{"maxItems",24}}},
            {"profile",{{"type","array"},{"items",point},{"maxItems",24}}},
            {"sculpt",{{"type","array"},{"items",moved_vertex},{"maxItems",65535}}},
            {"repair",repair},
            {"lining",{{"enum",{"sealed","missing","open"}},{"description","Joint panel. Sealed restores it, missing simulates damage, open explicitly reserves a passage."}}},
            {"lining_cuts",{{"type","array"},{"items",liningCut},{"maxItems",16},
                {"description","Replace local through-cuts. Face ID and minimum_cut_m from walk.seal. Anchor A+u(B-A)+v(C-A), metres and degrees. Preserve protected cuts when repairing."}}},
            {"topology",{{"type","array"},{"items",topologyOp},{"maxItems",4096},
                {"description","Ordered topology operations before sculpt. Empty resets topology. Edges use two vertex IDs. Faces use three and a part ID."}}},
            {"visible",flag},{"follow",flag},{"reset",flag},{"remove",flag}},{"id"})}};
    add("walk.envelope","Inspect original hull modules, editable wall segments and their openings. Coordinates in metres.",
        true,{{"id",id},{"level",{{"type","string"},{"maxLength",80},{"description","Deck identifier for wall segments."}}},
            {"kind",{{"enum",{"hull","wall","facade"}},{"description","Select hull modules, partitions or facades."}}}},{},
        [this](const Json& params,const auto&) {
            const auto doc=snapshot();
            Json out{{"revision",doc.revision},{"items",Json::object()}};
            if (doc.layout && doc.layout->building && doc.layout->building->envelope) {
                auto& e=*doc.layout->building->envelope;
                e.each([&](const std::string& k,const Json& v) {
                    if (params.contains("id") && params.at("id")!=k) return;
                    if (params.contains("kind") && params.at("kind")!=v.at("kind")) return;
                    if (params.contains("level") && (!v.contains("level") || params.at("level")!=v.at("level"))) return;
                    out["items"][k]=v;
                });
            }
            return out;
        });
    add("walk.vertices","Inspect shared hull vertices in local metres before profiles, openings and deck adaptation.",
        true,{{"id",id},{"start",{{"type","integer"},{"minimum",0},{"maximum",65534},{"description","First zero-based vertex ID."}}},
            {"limit",{{"type","integer"},{"minimum",1},{"maximum",65535},{"description","Maximum vertices returned. Default 256."}}}},{"id"},
        [this](const Json& params,const auto&) {
            const auto doc=snapshot();
            if (!doc.layout || !doc.layout->building || !doc.layout->building->envelope || !doc.layout->building->envelope->models)
                throw Error("MissingLayout","Ce projet ne contient pas de sommets de coque éditables.");
            const auto& env=*doc.layout->building->envelope;
            auto key=params.at("id").get<std::string>();
            WalkSculpt::need(env.source->contains(key),"Module absent.");
            const auto& item=env.get(key);
            auto result=env.mesh(key,item).inspect(item,params.value("start",0u),params.value("limit",256u));
            result["revision"]=doc.revision;result["id"]=key;
            return result;
        });
    add("walk.topology","Read hull counts, triangle IDs and edge incidence. Start is the first face ID and the offset into ordered edges.",
        true,{{"id",id},{"start",{{"type","integer"},{"minimum",0},{"maximum",1999999},
                {"description","First stable triangle ID and zero-based offset into the sorted edge list."}}},
            {"limit",{{"type","integer"},{"minimum",1},{"maximum",65535},{"description","Maximum entries per list, default 256."}}}},{"id"},
        [this](const Json& params,const auto&) {
            auto doc=snapshot();
            if (!doc.layout || !doc.layout->building || !doc.layout->building->envelope)
                throw Error("MissingLayout","Ce projet ne contient aucune coque éditable.");
            const auto& env=*doc.layout->building->envelope;
            auto key=params.at("id").get<std::string>();
            auto graph=env.graph(key);
            auto result=graph->inspect(env.get(key),params.value("start",0u),params.value("limit",256u));
            result["revision"]=doc.revision;result["id"]=key;
            return result;
        });
    add("walk.seal","List joint panels and editable cuts. With id, include reference faces in metres. Use --check-seal for measured gaps and local air paths.",true,{{"id",id}},{},
        [this](const Json& params,const auto&) {
            auto doc=snapshot();
            if (!doc.layout || !doc.layout->building || !doc.layout->building->envelope ||
                !doc.layout->building->envelope->seal) throw Error("MissingLayout","Ce projet ne contient pas de joints de coque.");
            const auto& env=*doc.layout->building->envelope;
            auto result=env.skin_status();
            if (env.fine()) {
                result["minimum_cut_m"]=env.minimum_cut();
                result["cuts"]=Json::object();
                env.each([&](const std::string& key,const Json& v) {
                    if (v.contains("lining_cuts") && !v.at("lining_cuts").empty()) result["cuts"][key]=v.at("lining_cuts");
                });
            }
            if (params.contains("id")) {
                auto& pts=env.seal->at("points");
                auto& faces=env.seal->at("faces");
                result["faces"]=Json::array();
                for (std::size_t k=0;k<faces.size();++k) if (faces[k][0]==params.at("id")) {
                    Json tri=Json::array();
                    for (int j=1;j<=3;++j) tri.push_back(pts.at(faces[k][j].get<unsigned>()));
                    result["faces"].push_back({{"face",k},{"points",tri}});
                }
            }
            result["revision"]=doc.revision;
            return result;
        });
    add("walk.integrity","Check hull boundaries, orientation and triangle intersections before parametric cutouts. Omit id for the full module inventory.",
        true,{{"id",id},{"start",{{"type","integer"},{"minimum",0},{"maximum",2000000},{"description","Zero-based first issue to return."}}},
            {"limit",{{"type","integer"},{"minimum",1},{"maximum",50000},{"description","Maximum issues to return, default 256."}}}},{},
        [this](const Json& params,const auto&) {
            auto doc=snapshot();
            if (!doc.layout || !doc.layout->building || !doc.layout->building->envelope ||
                !doc.layout->building->envelope->integrity)
                throw Error("MissingLayout","Ce projet ne contient pas de contrôle d’étanchéité.");
            const auto& env=*doc.layout->building->envelope;
            Json out={{"revision",doc.revision}};
            if (params.contains("id")) {
                auto key=params.at("id").get<std::string>();
                auto graph=env.graph(key);
                auto scan=WalkIntegrity::inspect(*graph,env.get(key));
                out["summary"]=scan.at("summary");out["id"]=key;
                auto& rows=scan.at("issues");
                auto begin=std::min<std::size_t>(rows.size(),params.value("start",0u));
                auto end=std::min<std::size_t>(rows.size(),begin+params.value("limit",256u));
                out["issues"]=Json(rows.begin()+begin,rows.begin()+end);
            } else {
                std::map<std::string,Json> cache;
                env.each([&](const std::string& k,const Json& v){
                    if (v.at("kind")!="hull") return;
                    auto model=v.at("model").get<std::string>();
                    if (env.edits.contains(k)) out["modules"][k]=WalkIntegrity::inspect(*env.graph(k),v).at("summary");
                    else {
                        if (!cache.contains(model)) cache[model]=WalkIntegrity::inspect(*env.graph(k),v).at("summary");
                        out["modules"][k]=cache.at(model);
                    }
                });
            }
            return out;
        });
    change("walk.wall","Edit or repair hull topology, vertices, partitions and facades. Opening at is a fraction of segment length.",
        {{"expected_revision",{{"type","integer"},{"minimum",0},{"description","Revision from walk.envelope."}}},{"changes",panels}},{"expected_revision","changes"},
        [](Scene& doc,const Json& params) {
            if (!doc.layout || !doc.layout->building || !doc.layout->building->envelope)
                throw Error("MissingLayout","Ce projet ne contient aucune paroi éditable.");
            if (doc.revision!=params.at("expected_revision")) throw Error("SceneChanged","Actualiser le projet.");
            auto layout=std::make_shared<WalkLayout>(*doc.layout);
            auto b=std::make_shared<WalkBuilding>(*layout->building);
            auto envelope=std::make_shared<WalkEnvelope>(*b->envelope);
            envelope->apply(params.at("changes"),b->items,b->bounds);
            b->envelope=envelope; layout->building=b; doc.layout=std::move(layout);
            return Json{{"revision",doc.revision+1},{"edits",envelope->edits}};
        });
    const Json edits{{"type","array"},{"minItems",1},{"maxItems",128},
        {"description","Atomic deck and shaft edits. Positions and dimensions in metres, yaw in degrees. Use stable deck IDs for levels and closed stops."},
        {"items",arguments({{"id",id},{"type",{{"enum",{"level","shaft"}}}},{"name",id},
            {"x",numeric(-10000,10000)},{"y",numeric(-10000,10000)},{"z",numeric(-500,500)},
            {"yaw",numeric(-10000,10000)},{"width",numeric(2.6f,300)},{"depth",numeric(2.6f,300)},
            {"thickness",{{"type","number"},{"minimum",.1},{"maximum",1}}},{"speed",numeric(.25f,4)},{"enabled",flag},{"levels",stops},
            {"contours",{{"type","array"},{"minItems",1},{"maxItems",192},{"items",ring}}},
            {"closed",stops},{"remove",flag},{"reset",flag}},{"id"})}};
    add("walk.structure","Inspect walk decks and shafts, source datums, bounds and service schedule.",
        true,Json::object(),{},[this](const Json&,const auto&) {
            const auto doc=snapshot();
            Json out{{"revision",doc.revision},{"items",Json::object()}};
            if (doc.layout && doc.layout->building) {
                auto& b=*doc.layout->building;
                out["items"]=b.items; out["source"]=b.source; out["bounds"]=b.bounds;
            }
            return out;
        });
    change("walk.build","Create or edit walk decks and vertical shafts. Resolve slab penetrations and landings on synchronization.",
        {{"expected_revision",{{"type","integer"},{"minimum",0},{"description","Revision from walk.structure."}}},{"changes",edits}},
        {"expected_revision","changes"},[](Scene& doc,const Json& params) {
            if (!doc.layout || !doc.layout->building) throw Error("MissingLayout","Ce projet ne contient pas de niveaux éditables.");
            if (doc.revision!=params.at("expected_revision")) throw Error("SceneChanged","Actualiser le projet.");
            auto layout=std::make_shared<WalkLayout>(*doc.layout);
            auto b=std::make_shared<WalkBuilding>(*layout->building);
            b->apply(params.at("changes"));
            layout->building=b;
            doc.layout=std::move(layout);
            return Json{{"revision",doc.revision+1},{"edits",b->edits()}};
        });
}
