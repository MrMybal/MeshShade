// SPDX-License-Identifier: GPL-3.0-or-later
#include "meshshade/session.hpp"
#include "organic.hpp"
#include <map>
#include <set>
#include <functional>
#include <algorithm>

namespace meshshade {
using cymcp::Json;
using cymcp::Error;
namespace {
// Links are values, never executable expressions. Only scalar outputs can be routed.
void links(Json& value,const std::function<Json(const std::string&,const std::string&)>& resolve) {
    if (value.is_array() || value.is_object()) {
        for (auto& item:value) links(item,resolve);
    } else if (value.is_string()) {
        const auto text=value.get<std::string>();
        if (!text.starts_with("$node/")) return;
        const auto split=text.find('/',6);
        if (split==std::string::npos || split==6) throw Error("Workflow","Expected $node/key/field");
        value=resolve(text.substr(6,split-6),text.substr(split));
    }
}
}

Json production_graph(const std::filesystem::path& resources,const Json& p,const cymcp::CallContext& c) {
    const auto& nodes=p.at("graph").at("nodes");
    std::map<std::string,std::set<std::string>> pending;
    std::map<std::string,const Json*> byKey;
    for (const auto& node:nodes) {
        const auto key=node.at("key").get<std::string>();
        if (key.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-")!=std::string::npos ||
            !byKey.emplace(key,&node).second) throw Error("Workflow","Invalid or duplicate node key: "+key);
        auto& dependencies=pending[key];
        if (node.contains("after")) for (auto& ref:node["after"]) dependencies.insert(ref.get<std::string>());
        auto arguments=node.at("args");
        links(arguments,[&](const std::string& ref,const std::string&){dependencies.insert(ref);return Json(nullptr);});
    }
    for (const auto& [key,refs]:pending) for (const auto& ref:refs)
        if (!byKey.contains(ref)) throw Error("Workflow","Missing upstream node "+ref+" for "+key);
    std::vector<std::string> order;
    while (!pending.empty()) {
        auto ready=std::find_if(pending.begin(),pending.end(),[](auto& item){return item.second.empty();});
        if (ready==pending.end()) throw Error("Workflow","Dependency cycle. No stage started.");
        order.push_back(ready->first);
        pending.erase(ready);
        for (auto& [_,refs]:pending) refs.erase(order.back());
    }
    Json state{{"order",order},{"complete",false},{"ok",true},{"results",Json::object()},{"reused",0}};
    if (p.value("plan_only",false)) return state;
    const auto root=std::filesystem::absolute(path_of(p.at("workspace")));
    const auto run=root/("run-"+cymcp::random_token(16));
    std::filesystem::create_directories(run);
    const auto report=run/"progress.json";
    write_json(run/"graph.json",p.at("graph"),max_scene_bytes);
    state["report"]=cymcp::path_utf8(report);
    state["graph"]=cymcp::path_utf8(run/"graph.json");
    // Replay document edits in a fresh session. File workers verify their own cache
    // receipts, inputs and outputs. A stale report cannot inject scene IDs or paths.
    Session isolated(resources);
    const auto& api=isolated.tools();
    const auto checkpoint=[&]{write_json(report,state,max_scene_bytes);};
    for (const auto& key:order) {
        c.cancellation.check();
        const auto& node=*byKey.at(key);
        const auto op=node.at("op").get<std::string>();
        state["active"]=key;
        checkpoint();
        try {
            auto args=node.at("args");
            links(args,[&](const std::string& ref,const std::string& pointer){
                const auto& v=state.at("results").at(ref).at(Json::json_pointer(pointer));
                if (!v.is_primitive() || v.is_null()) throw Error("Workflow","Expected a scalar output from "+ref+pointer);
                return v;
            });
            const auto schema=api.describe(op).at("inputSchema").at("properties");
            if (schema.contains("workspace") && !args.contains("workspace")) args["workspace"]=cymcp::path_utf8(root);
            if (schema.contains("schedule") && p.contains("schedule") && !args.contains("schedule") && !args.value("remote",false))
                args["schedule"]=p.at("schedule");
            if (op=="mesh.surface.save" && !args.contains("path")) args["path"]=cymcp::path_utf8(run/(key+".msf"));
            if (op=="material.bake_high_to_low" && !args.contains("directory")) args["directory"]=cymcp::path_utf8(run/key);
            auto result=api.invoke(op,args,c);
            const bool valid=result.value("valid",true) && result.value("surface_clear",true) &&
                !result.value("stale",false) && !(args.value("attach",false) && !result.value("attached",false));
            if (result.value("reused",false)) state["reused"]=state["reused"].get<int>()+1;
            if (result.contains("output")) state["output"]=result["output"];
            state["results"][key]=std::move(result);
            if (!valid) {state["ok"]=false;state["blocked"]=key;break;}
        } catch (const std::exception& e) {
            state["ok"]=false;
            state["blocked"]=key;
            state["reason"]=to_utf8(e.what());
            checkpoint();
            c.cancellation.check();
            break;
        }
    }
    state.erase("active");
    state["complete"]=state["ok"];
    if (state["ok"]==true && !isolated.snapshot().objects.empty()) {
        const auto document=cymcp::path_utf8(run/"result.meshshade");
        try {
            api.invoke("scene.save",{{"path",document},{"bundle_textures",true}},c);
            state["document"]=document;
        } catch (const std::exception& e) {
            state["ok"]=state["complete"]=false;
            state["blocked"]="save_document";
            state["reason"]=to_utf8(e.what());
            checkpoint();
            c.cancellation.check();
        }
    }
    if (!state.at("ok").get<bool>()) state.erase("output");
    checkpoint();
    return state;
}
}
