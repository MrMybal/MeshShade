// SPDX-License-Identifier: GPL-3.0-or-later
// Included in Session::register_tools(). A plan is edited as part of the same
// document as its BIM solid. Scene revisions increase even across undo/redo.
{
    const Json revision{{"type", "integer"}, {"minimum", 0}, {"description", "Scene revision returned by plan.inspect."}};
    const Json key{{"type", "string"}, {"minLength", 1}, {"maxLength", 128},
                   {"description", "Stable string ID of a plan element."}};
    const Json fields{{"id", key}, {"width", numeric(.001f, 10000)}, {"center_from_start", numeric(0, 10000)},
                      {"reset",key},
                      {"sill", numeric(0, 10000)}, {"height", numeric(.001f, 10000)},
                      {"open", {{"type","boolean"}}}, {"enabled", {{"type","boolean"}}},
                      {"x", numeric(-10000,10000)}, {"y", numeric(-10000,10000)}, {"z", numeric(-10000,10000)}, {"offset", numeric(-10,10)},
                      {"extension",numeric(0,20)}, {"trim_x",numeric(0,20)}, {"trim_y",numeric(0,20)},
                      {"thickness",numeric(.02f,10)}, {"elevation",numeric(-10000,10000)}, {"seconds",numeric(.1f,10000)},
                      {"headroom",numeric(.5f,10)}, {"clear_above",numeric(0,10000)},
                      {"bounds",{{"type","array"},{"minItems",4},{"maxItems",4},{"items",numeric(-10000,10000)}}},
                      {"outline",{{"type","array"},{"minItems",3},{"maxItems",256},{"items",{{"type","array"}}}}},
                      {"steps",{{"type","integer"},{"minimum",2},{"maximum",128}}}};
    const Json edits{{"type", "array"}, {"minItems", 1}, {"maxItems", 32},
                     {"items", arguments(fields, {"id"})}, {"description", "Changes by stable construction, opening or link ID."}};
    add("plan.inspect", "Read the freight crossing, its binding and the current revision, optionally by element ID.",
        true, {{"id", key}}, {}, [this](const Json& params, const auto&) {
            const auto scene = snapshot();
            Json result{{"revision", scene.revision}, {"plan", nullptr}};
            if (scene.plan) {
                const auto& p = *scene.plan;
                if (p.facility) {
                    result["plan"] = p.definition;
                    result["bindings"] = p.facility->ids;
                    result["cuts"] = p.facility->cuts;
                    if (p.facility->station) result["arms"]=p.facility->station->arms;
                    if (params.contains("id")) {
                        const auto id=params.at("id").get<std::string>();
                        const auto search=[&](const Json& def,const std::string& key) {
                            for (const auto& items:def) if (items.is_array())
                                for (const auto& item:items) if (item.is_object() && item.value("id","")==key)
                                    result["element"]=item;
                        };
                        search(p.definition,id);
                        if (p.facility->station) {
                            const auto& model=p.definition.at("template");
                            if (id=="core") result["element"]=p.definition.at("core");
                            else if (id.find('.')==std::string::npos) search(model,id);
                            else for (const auto& arm:p.definition.at("arms")) {
                                const auto prefix=arm.at("id").get<std::string>()+".";
                                if (!id.starts_with(prefix)) continue;
                                const auto key=id.substr(prefix.size());
                                search(model,key);
                                if (result.contains("element")) {
                                    result["prototype"]=result["element"];
                                    result["overrides"]=arm.at("overrides").value(key,Json::object());
                                    result["element"].update(result["overrides"]);
                                    result["element"]["id"]=id;
                                    result["element"]["frame"]=arm.at("id");
                                }
                            }
                            for (const auto& flight:p.facility->station->flights) if (id==flight.id)
                                result["element"]={{"id",id},{"entry_deg",flight.entry},{"exit_deg",flight.exit}};
                        }
                        if (!result.contains("element") && p.facility->ids.contains(id))
                            result["element"]=describe(*std::ranges::find(scene.objects,p.facility->ids.at(id),&Object::id));
                        if (!result.contains("element") && !p.facility->ids.contains(id))
                            throw Error("PlanId","Unknown plan component");
                    }
                    return result;
                }
                if (params.contains("id")) {
                    const auto id = params.at("id").get<std::string>();
                    if (id != p.frame && id != p.level && id != p.wall && id != p.opening && id != p.route && id != p.load)
                        throw Error("PlanId", "No such plan element");
                }
                result["plan"] = p.definition;
                result["passage"] = p.report(scene.revision);
            }
            return result;
        });
    add("plan.sample", "Read a walking, freight or flight pose in world coordinates without changing the document.",
        true, {{"route",key},{"progress",numeric(0,1)}}, {"route","progress"}, [this](const Json& params,const auto&) {
            return sample_delivery(snapshot(),params.at("route"),params.at("progress").get<double>());
        });
    add("plan.sweep_box", "Sweep a world-axis box against scene triangles, including hidden and imported parts. "
        "Start and end are centres in metres. Size is full XYZ. Ignore only the moving object itself.",
        true, {{"start",vec_schema()},{"end",vec_schema()},{"size",vec_schema(.00001f,10000.f)},
               {"ignore",id_schema}}, {"start","end","size"}, [this](const Json& params,const auto&) {
            return sweep_box(snapshot(),vector(params.at("start")),vector(params.at("end")),
                             vector(params.at("size"),.00001f,10000.f),params.value("ignore",std::uint64_t{}));
        });
    add("plan.section", "Intersect actual mesh triangles with a world plane in metres, including hidden structures.",
        true, {{"axis",{{"enum",{"x","y","z"}}}},{"coordinate",numeric(-100000,100000)},{"component",key}},
        {"axis","coordinate"}, [this](const Json& params,const auto&) {
            return section_segments(snapshot(),params.at("axis").get<std::string>()[0]-'x',
                                    params.at("coordinate").get<double>(),params.value("component",""));
        });
    const Json metrics{{"type","boolean"},{"description","Report the recalculated paths and changed collision shapes of a facility."}};
    const Json full{{"type","boolean"},{"description","Run every requested check from fresh geometry without reading or updating the cache."}};
    add("plan.validate", "Check stairs, pedestrian clearances, floor continuity and freight routes, or the single v1 passage.",
        true, {{"route",key},{"full",full},{"metrics",metrics}}, {}, [this](const Json& params, const auto&) {
            const auto scene = snapshot();
            if (!scene.plan) return Json{{"state", "not_run"}, {"revision", scene.revision}};
            if (scene.plan->facility) return check_deliveries(scene,params.value("route",""),
                params.value("full",false)?ValidationMode::full:ValidationMode::normal,params.value("metrics",false));
            return scene.plan->report(scene.revision);
        });
    add("plan.preview", "Evaluate pending opening changes on a private copy. Discard older request IDs in the client.",
        true, {{"expected_revision", revision}, {"changes", edits},{"metrics",metrics},{"full",full},
               {"request_id", {{"type", "integer"}, {"minimum", 0}, {"description", "Preview sequence number returned unchanged."}}}},
        {"expected_revision", "changes"}, [this](const Json& params, const auto&) {
            const auto base = snapshot();
            auto next = base;
            if (next.revision != params.at("expected_revision")) throw Error("SceneChanged", "Refresh the freight plan");
            edit_plan(next, params.at("changes"));
            auto result = next.plan->facility ? check_deliveries(next,{},
                params.value("full",false)?ValidationMode::full:ValidationMode::preview,params.value("metrics",false))
                : next.plan->report(next.revision);
            result["preview"] = true;
            if (next.plan->facility) {
                auto& pieces=result["changed_geometry"]=Json::array();
                for (std::size_t i=0;i<next.objects.size();++i) {
                    const auto& a=base.objects.at(i);
                    const auto& b=next.objects[i];
                    if (a.mesh!=b.mesh || a.position!=b.position || a.design!=b.design || a.sockets!=b.sockets)
                        pieces.push_back(describe(b,true));
                }
            } else result["wall_geometry"] = describe(*std::ranges::find(next.objects,next.plan->object,&Object::id),true);
            if (params.contains("request_id")) result["request_id"] = params.at("request_id");
            result["stale"] = this->revision() != next.revision;
            return result;
        });
    add("plan.apply", "Build a v1 crossing, v2 facility or v3 station. Edit a template or qualified occurrence in one undo step.",
        false, {{"expected_revision", revision}, {"plan", {{"type", "object"},
            {"description", "meshshade.plan with metre coordinates, Z up. Version 2 includes rooms, decks, reservations and freight links."}}},
            {"changes", edits},{"metrics",metrics}}, {"expected_revision"}, [this](const Json& params, const auto&) {
            if (params.contains("plan") == params.contains("changes"))
                throw Error("InvalidPlan", "Supply either a new plan or opening changes");
            const auto base = snapshot();
            if (base.revision != params.at("expected_revision")) throw Error("SceneChanged", "Refresh the freight plan");
            auto next = base;
            if (params.contains("plan")) {
                if (next.objects.size() >= max_objects) throw Error("SceneLimit", "Object limit reached");
                if (next.plan) throw Error("PlanExists","Create a new document for a new plan");
                if (params.at("plan").value("version",0)>=2) construct_facility(next,params.at("plan"),&next_id_);
                else create_plan(next, params.at("plan"), next_id_++);
            } else {
                edit_plan(next, params.at("changes"));
            }
            prepare(base,next);
            next.revision=base.revision+1;
            auto result=next.plan->facility ? check_deliveries(next,{},ValidationMode::normal,params.value("metrics",false))
                                           : next.plan->report(next.revision);
            std::lock_guard lock(mutex_);
            if (scene_.revision != base.revision) throw Error("SceneChanged","Refresh the freight plan");
            finish(std::move(next));
            return result;
        });
}
