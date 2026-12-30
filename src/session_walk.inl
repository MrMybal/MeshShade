// SPDX-License-Identifier: GPL-3.0-or-later
// Included in Session::register_tools().
{
    const Json id{{"type","string"},{"minLength",1},{"maxLength",128},{"description","Stable walk placement ID."}};
    const Json flag{{"type","boolean"}};
    const Json changes{{"type","array"},{"minItems",1},{"maxItems",128},
        {"description","Atomic placement changes, each identified by its catalogue ID. Reset restores the authored state first."},
        {"items",arguments({{"id",id},{"x",numeric(-10000,10000)},{"y",numeric(-10000,10000)},
            {"z",numeric(-10000,10000)},{"yaw",numeric(-10000,10000)},
            {"sx",numeric(.25f,4)},{"sy",numeric(.25f,4)},{"sz",numeric(.25f,4)},
            {"visible",flag},{"enabled",flag},{"speed",numeric(.25f,4)},{"reset",flag},
            {"closed",{{"type","array"},{"maxItems",128},{"items",numeric(-10000,10000)}}}},{"id"})}};
    add("walk.inspect","Read editable walk components, placement in metres, rotation in degrees and lift stops.",
        true,{{"id",id},{"kind",{{"enum",{"furniture","interior","lift","sign"}},{"description","Restrict the listing to one placement category."}}},
              {"offset",{{"type","integer"},{"minimum",0},{"maximum",32768},{"description","Number of matches to skip, up to 100 items per page."}}}}, {},
        [this](const Json& params,const auto&) {
            const auto doc=snapshot();
            Json out{{"revision",doc.revision},{"items",Json::array()}};
            int count=0;
            if (auto& layout=doc.layout) {
                if (params.contains("id")) {
                    out["items"].push_back(layout->view(params.at("id")));
                    ++count;
                }
                else for (auto& [key,item]:layout->catalogue->items()) {
                    if (params.contains("kind") && item.at("kind")!=params.at("kind")) continue;
                    if (count++>=params.value("offset",0) && out["items"].size()<100)
                        out["items"].push_back(layout->view(key));
                }
            }
            out["total"]=count;
            return out;
        });
    change("walk.apply","Edit placements in metres, yaw, local scale or visibility. Lifts accept XY scale 0.65 to 1.25, enabled, speed factor and closed stop heights. One undo step.",
        {{"expected_revision",{{"type","integer"},{"minimum",0},{"description","Document revision returned by walk.inspect."}}},{"changes",changes}}, {"expected_revision","changes"},
        [](Scene& doc,const Json& params) {
            if (!doc.layout) throw Error("MissingLayout","Ce projet ne contient aucun aménagement lié.");
            if (doc.revision!=params.at("expected_revision")) throw Error("SceneChanged","Actualiser le projet.");
            auto layout=std::make_shared<WalkLayout>(*doc.layout);
            Json updated=Json::array();
            for (const auto& delta:params.at("changes")) {
                auto key=delta.at("id").get<std::string>();
                layout->edit(key,delta);
                updated.push_back(layout->view(key));
            }
            doc.layout=std::move(layout);
            return Json{{"revision",doc.revision+1},{"items",updated}};
        });
}
