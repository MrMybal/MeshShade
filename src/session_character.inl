// SPDX-License-Identifier: GPL-3.0-or-later

void Session::register_character() {
    const auto add = [&](const char* name, const char* description, Json fields, std::vector<std::string> required,
                         bool read_only, auto handler) {
        fields["id"] = id_schema;
        required.push_back("id");
        tools_.add({name, description, arguments(std::move(fields), std::move(required)), {{"type","object"}},
                    read_only, std::move(handler), {}});
    };
    // Fit outside the document lock. Publish geometry and binding together or neither.
    const auto edit = [&](const char* name, const char* description, Json fields, std::vector<std::string> required,
                          auto handler) {
        add(name, description, std::move(fields), std::move(required), false,
            [this, handler](const Json& p, const cymcp::CallContext& context) {
                auto next = snapshot();
                auto& obj = find_object(next, p);
                if (obj.design || obj.instance_of || obj.decal || obj.lod_of)
                    throw Error("CharacterMesh", "Use an independent, baked mesh");
                Json result;
                try { result = handler(obj, std::as_const(next), p); }
                catch (const std::invalid_argument& e) { throw Error("CharacterMesh", e.what()); }
                result["id"] = obj.id;
                context.cancellation.check();
                std::lock_guard lock(mutex_);
                if (scene_.revision != next.revision) throw Error("SceneChanged", "Repeat the edit on the current scene");
                commit(std::move(next));
                return result;
            });
    };
    const auto other = [](const Scene& scene, const Json& p, const char* key) -> const Object& {
        return find_object(scene, Json{{"id", p.at(key)}});
    };
    const auto rbf = [](const Json& p) {
        return RbfOptions{p.value("controls", 96u), p.value("radius", 0.), p.value("regularization", 1e-7),
                          p.value("push_outside_margin", 0.f)};
    };
    const auto bind = [](Object& obj, const Object& source, const Json& p) {
        if (!source.rig || !source.rig->skin) throw Error("RigUnbound", "Bind the source body first");
        auto rig = std::make_shared<Rig>(*source.rig);
        rig->max_influences = p.value("max_influences", rig->max_influences);
        const SkinTransferOptions options{rig->max_influences, p.value("smoothing_iterations", 0u),
            p.value("smoothing_strength", .5f), p.value("min_normal_dot", -1.f),
            p.value("max_distance", std::numeric_limits<float>::infinity())};
        auto weights = transfer_skin(*morphed_mesh(source), *obj.mesh, *rig->skin, options);
        if (std::ranges::any_of(weights, [](const auto& row) { return !row.front().bone; }))
            throw Error("RigUnbound", "Projection reached an unweighted source region");
        rig->skin = std::make_shared<std::vector<SkinWeights>>(std::move(weights));
        obj.rig = std::move(rig);
    };
    const Json flag{{"type","boolean"}};
    const Json skin_fields{{"max_influences", {{"enum", {4,8}}}}, {"max_distance", numeric(0,100000)},
        {"min_normal_dot", numeric(-1,1)}, {"smoothing_strength", numeric(0,1)},
        {"smoothing_iterations", {{"type","integer"},{"minimum",0},{"maximum",100}}}};
    Json fields = skin_fields;
    fields["source"] = id_schema;
    edit("rig.transfer_skin", "Copy source rig and barycentrically project its weights onto id. Local metres, optional normal and distance filters.",
        fields, {"source"}, [other, bind](Object& obj, const Scene& scene, const Json& p) {
            bind(obj, other(scene,p,"source"), p);
            return Json{{"vertices",obj.mesh->vertices.size()}, {"bound",true}, {"max_influences",obj.rig->max_influences}};
        });
    fields = {{"base_body",id_schema}, {"controls",{{"type","integer"},{"minimum",1},{"maximum",512}}},
              {"radius",numeric(0,100000)}, {"regularization",numeric(0,1)}};
    edit("rig.refit_armature", "Regress the rest joints of base_body onto the corresponding target body id. Copy weights and animation.",
        fields, {"base_body"}, [other, rbf](Object& obj, const Scene& scene, const Json& p) {
            const auto& base = other(scene,p,"base_body");
            if (!base.rig) throw Error("RigMissing", "Base body needs an armature");
            auto rig = std::make_shared<Rig>(refit_armature(*base.mesh, *morphed_mesh(obj), *base.rig, rbf(p)));
            validate_bones(*rig);
            obj.rig = std::move(rig);
            return Json{{"bones",obj.rig->bones.size()}, {"bound",bool(obj.rig->skin)}};
        });
    fields.update(skin_fields);
    fields["target_body"] = id_schema;
    fields["transfer_skin"] = flag;
    fields["push_outside_margin"] = numeric(0,1000);
    edit("mesh.rbf_fit_asset", "Warp asset id in place from base_body to target_body with regularized Wendland C2. Optional vertex clearance and target binding.",
        fields, {"base_body","target_body"}, [other, rbf, bind](Object& obj, const Scene& scene, const Json& p) {
            const auto& base = other(scene,p,"base_body");
            const auto& target = other(scene,p,"target_body");
            if (obj.id == base.id || obj.id == target.id || !obj.morphs.empty() || !obj.sculpt_levels.empty() || obj.modifiers)
                throw Error("CharacterMesh", "Fit a separate asset with baked geometry");
            const auto options = rbf(p);
            obj.mesh = std::make_shared<Mesh>(rbf_transfer_mesh(*base.mesh, *morphed_mesh(target), *obj.mesh, options));
            obj.source = "mesh";
            if (p.value("transfer_skin",false)) bind(obj, target, p);
            return Json{{"vertices",obj.mesh->vertices.size()}, {"bound",bool(obj.rig && obj.rig->skin)}};
        });

    const Json named{{"name",morph_name_schema}};
    fields = named;
    fields["category"] = morph_category_schema;
    fields["target"] = id_schema;
    fields["weight"] = numeric(-100,100);
    edit("mesh.morph.extract_delta", "Store target minus neutral id as a named sparse position and normal morph.",
        fields, {"name","target"}, [other](Object& obj, const Scene& scene, const Json& p) {
            const auto name = p.at("name").get<std::string>();
            const auto& target = other(scene,p,"target");
            auto it = std::ranges::find(obj.morphs, name, &MorphTarget::name);
            const auto weight = p.value("weight", it == obj.morphs.end() ? 0.f : it->weight);
            auto morph = extract_delta(*obj.mesh, *morphed_mesh(target), name, weight);
            morph.category = p.value("category", it == obj.morphs.end() ? morph.category : it->category);
            const auto count = morph.deltas->size();
            if (it == obj.morphs.end()) obj.morphs.push_back(std::move(morph));
            else *it = std::move(morph);
            return Json{{"name",name},{"count",count},{"weight",weight}};
        });
    fields["zone"] = morph_name_schema;
    fields["head"] = morph_name_schema;
    fields["split"] = {{"type","array"},{"minItems",1},{"maxItems",3},{"items",{{"enum",{"shape","size","position"}}}}};
    fields["ring"] = {{"type","array"},{"minItems",2},{"maxItems",2},{"items",numeric(0,1)}};
    fields["mirror"] = flag;
    fields["mirror_axis"] = {{"enum",{"X","Y"}}};
    fields["plane"] = numeric(-100000,100000);
    fields["rigid_parts"] = flag;
    edit("mesh.morph.extract_zone", "Take one named zone of target as a morph of id, for example the nose of another face. The skin around the zone seats the donor. "
        "Split keeps its shape, size and position on separate weights. Closed parts such as eyeballs move whole.",
        fields, {"name","target","zone"}, [other](Object& obj, const Scene& scene, const Json& p) {
            const auto& target = other(scene,p,"target");
            const auto split = p.value("split", std::vector<std::string>{"shape"});
            const auto wants = [&](const char* word) { return std::ranges::find(split, word) != split.end(); };
            const auto ring = p.value("ring", std::vector<float>{.02f, .4f});
            ZoneMorphOptions options{wants("shape"), wants("size"), wants("position"), ring[0], ring[1],
                p.value("rigid_parts",true), p.value("mirror",false), p.value("mirror_axis","X") == "Y" ? 1u : 0u, p.value("plane",0.f),
                p.contains("head") ? &find_zone(obj, p.at("head")) : nullptr};
            ZoneMorphReport report;
            const auto name = p.at("name").get<std::string>();
            auto targets = extract_zone(*obj.mesh, *morphed_mesh(target), find_zone(obj, p.at("zone")), name, options, report);
            auto written = Json::array();
            for (auto& morph : targets) {
                const auto it = std::ranges::find(obj.morphs, morph.name, &MorphTarget::name);
                morph.weight = p.value("weight", it == obj.morphs.end() ? 0.f : it->weight);
                morph.category = p.value("category", it == obj.morphs.end() ? morph.category : it->category);
                written.push_back({{"name",morph.name},{"count",morph.deltas->size()},{"weight",morph.weight}});
                store_morph(obj, std::move(morph));
            }
            double size = 0, seam = 0;
            std::size_t points = 0;
            auto sides = Json::array();
            for (const auto& side : report.sides) {
                sides.push_back({{"size",side.size},{"seam_gap_mm",side.seam*1000},{"ring_points",side.ring}});
                size += side.size * double(side.ring);
                seam += side.seam * double(side.ring);
                points += side.ring;
            }
            return Json{{"targets",std::move(written)},{"size",size/double(points)},{"seam_gap_mm",seam/double(points)*1000},{"sides",std::move(sides)},
                {"max_move_mm",report.max_move*1000},{"points",report.points},{"faces",report.faces},{"flipped_faces",report.flipped_faces},
                {"rigid_parts",report.rigid_parts}};
        });
    fields = named;
    fields["weight"] = numeric(-100,100);
    edit("mesh.morph.apply", "Set an absolute blend weight and leave solo editing. Read the result with mesh.read evaluated=true.",
        fields, {"name"}, [](Object& obj, const Scene&, const Json& p) {
            const auto name = p.at("name").get<std::string>();
            const auto it = std::ranges::find(obj.morphs, name, &MorphTarget::name);
            if (it == obj.morphs.end()) throw Error("Morph", "Unknown target");
            obj.morph_edit.clear();
            it->weight = p.value("weight",1.f);
            return Json{{"name",name},{"weight",it->weight},{"count",it->deltas->size()}};
        });
    fields = named;
    fields["category"] = morph_category_schema;
    edit("mesh.morph.edit", "Solo or create a morph for direct Sculpt and Organic strokes. Omit name to resume blending.",
        fields, {}, [](Object& obj, const Scene&, const Json& p) {
            obj.morph_edit = p.value("name","");
            if (!obj.morph_edit.empty() && std::ranges::find(obj.morphs, obj.morph_edit, &MorphTarget::name) == obj.morphs.end())
                obj.morphs.push_back({obj.morph_edit, 1.f, std::make_shared<std::vector<MorphDelta>>()});
            if (!obj.morph_edit.empty() && p.contains("category"))
                std::ranges::find(obj.morphs, obj.morph_edit, &MorphTarget::name)->category = p.at("category").get<std::string>();
            return Json{{"editing",obj.morph_edit}};
        });
    edit("mesh.morph.remove", "Delete a named morph without modifying the neutral mesh.",
        named, {"name"}, [](Object& obj, const Scene&, const Json& p) {
            const auto name = p.at("name").get<std::string>();
            if (!std::erase_if(obj.morphs, [&](const auto& m) { return m.name == name; })) throw Error("Morph", "Unknown target");
            if (obj.morph_edit == name) obj.morph_edit.clear();
            return Json{{"removed",name}};
        });
    const Json name_list{{"type","array"},{"minItems",1},{"maxItems",4096},{"items",morph_name_schema}};
    edit("mesh.morph.freeze", "Bake morphs into the neutral mesh at their present weights and delete them. Without names, every FaceIdentity target.",
        {{"names",name_list}}, {}, [](Object& obj, const Scene&, const Json& p) {
            const auto names = p.value("names", std::vector<std::string>{});
            const auto chosen = [&](const MorphTarget& m) {
                return names.empty() ? m.category == "FaceIdentity" : std::ranges::find(names, m.name) != names.end();
            };
            auto frozen = Json::array();
            std::vector<MorphTarget> baked;
            for (const auto& morph : obj.morphs) if (chosen(morph)) {
                frozen.push_back(morph.name);
                baked.push_back(morph);
            }
            if (baked.empty() || (!names.empty() && baked.size() != std::set(names.begin(), names.end()).size()))
                throw Error("Morph", "Unknown target");
            apply_sculpt_edit(obj, std::make_shared<Mesh>(apply_morphs(*obj.mesh, baked)));
            keep_edited_mesh(obj);
            std::erase_if(obj.morphs, chosen);
            if (std::ranges::find(obj.morphs, obj.morph_edit, &MorphTarget::name) == obj.morphs.end()) obj.morph_edit.clear();
            return Json{{"frozen",std::move(frozen)},{"remaining",obj.morphs.size()}};
        });
    add("mesh.morph.save", "Write morphs of id to one binary MSMORPH1 file, all of them or the listed names. Positions are exact. "
        "Normals are packed to 4 bytes, exact, or left out and computed again on load.",
        {{"path",path_schema},{"names",name_list},{"normals",{{"enum",{"packed","exact","none"}}}},{"replace",flag}}, {"path"}, false,
        [this](const Json& p, const cymcp::CallContext& c) {
            const auto scene = snapshot();
            const auto& obj = find_object(scene,p);
            std::vector<MorphTarget> morphs;
            if (!p.contains("names")) morphs = obj.morphs;
            else for (const auto& name : p.at("names")) {
                const auto it = std::ranges::find(obj.morphs, name.get_ref<const std::string&>(), &MorphTarget::name);
                if (it == obj.morphs.end()) throw Error("Morph", "Unknown target");
                morphs.push_back(*it);
            }
            if (morphs.empty()) throw Error("Morph", "This object has no morph");
            const auto path = std::filesystem::absolute(path_of(p.at("path")));
            if (!p.value("replace",false) && std::filesystem::exists(path)) throw Error("Morph", "Choose a new file, or pass replace=true");
            const auto normals = p.value("normals","packed");
            save_morphs(path, *obj.mesh, morphs, normals == "exact" ? MorphNormals::exact : normals == "none" ? MorphNormals::none :
                        MorphNormals::packed, c.cancellation);
            return Json{{"path",cymcp::path_utf8(path)},{"targets",morphs.size()},{"bytes",std::filesystem::file_size(path)}};
        });
    // Reading a large file outside the lock keeps the editor responsive.
    add("mesh.morph.load", "Read morphs onto id. The file must come from the same triangles. Format ue27 reads one raw .morph file "
        "(int32 vertex, three float32 in cm) or a folder of them. Targets of the same name are replaced.",
        {{"path",path_schema},{"format",{{"enum",{"msmorph","ue27"}}}},{"names",name_list},{"weight",numeric(-100,100)},
         {"category",morph_category_schema}}, {"path"}, false,
        [this](const Json& p, const cymcp::CallContext& c) {
            auto next = snapshot();
            auto& obj = find_object(next,p);
            if (obj.design || obj.instance_of || obj.decal || obj.lod_of) throw Error("CharacterMesh", "Use an independent, baked mesh");
            const auto path = path_of(p.at("path"));
            auto morphs = p.value("format","msmorph") == "ue27" ? load_ue27_morphs(path, *obj.mesh, c.cancellation)
                                                                : load_morphs(path, *obj.mesh, c.cancellation);
            const auto names = p.value("names", std::vector<std::string>{});
            auto loaded = Json::array();
            for (auto& morph : morphs) {
                if (!names.empty() && std::ranges::find(names, morph.name) == names.end()) continue;
                morph.weight = p.value("weight", morph.weight);
                morph.category = p.value("category", morph.category);
                loaded.push_back({{"name",morph.name},{"category",morph.category},{"weight",morph.weight},{"count",morph.deltas->size()}});
                store_morph(obj, std::move(morph));
            }
            if (loaded.empty()) throw Error("Morph", "No matching target in this file");
            const auto id = obj.id;
            c.cancellation.check();
            std::lock_guard lock(mutex_);
            if (scene_.revision != next.revision) throw Error("SceneChanged", "Repeat the edit on the current scene");
            commit(std::move(next));
            return Json{{"id",id},{"targets",std::move(loaded)}};
        });
    edit("mesh.zone.store", "Keep the painted sculpt mask of id as a named zone, replacing a zone of the same name. Split corners get one value.",
        named, {"name"}, [](Object& obj, const Scene&, const Json& p) {
            auto zone = extract_zone_mask(*obj.mesh, p.at("name").get<std::string>());
            if (zone.values->empty()) throw Error("Zone", "Paint a sculpt mask first");
            store_zone(obj, std::move(zone));
            return describe_zone(*obj.mesh, find_zone(obj, p.at("name")));
        });
    fields = named;
    fields["combine"] = {{"enum",{"replace","add","subtract","intersect"}}};
    edit("mesh.zone.load", "Put a zone back into the sculpt mask, alone or combined with the painted one. Add keeps the larger value, intersect the smaller.",
        fields, {"name"}, [](Object& obj, const Scene&, const Json& p) {
            const auto weights = zone_weights(find_zone(obj, p.at("name")), obj.mesh->vertices.size());
            const auto combine = p.value("combine", "replace");
            auto mesh = std::make_shared<Mesh>(*obj.mesh);
            std::size_t masked = 0;
            for (std::size_t i = 0; i < weights.size(); ++i) {
                auto& mask = mesh->vertices[i].mask;
                if (combine == "add") mask = std::max(mask, weights[i]);
                else if (combine == "subtract") mask = std::min(mask, 1 - weights[i]);
                else if (combine == "intersect") mask = std::min(mask, weights[i]);
                else mask = weights[i];
                masked += mask > 0;
            }
            apply_sculpt_edit(obj, std::move(mesh), false);
            keep_edited_mesh(obj);
            return Json{{"name",p.at("name")},{"combine",combine},{"masked",masked}};
        });
    add("mesh.zone.list", "Named zones of id: point count, local bounds and whether the edge is soft.",
        {}, {}, true, [this](const Json& p, const cymcp::CallContext&) {
            const auto scene = snapshot();
            const auto& obj = find_object(scene,p);
            auto zones = Json::array();
            for (const auto& zone : obj.zones) zones.push_back(describe_zone(*obj.mesh, zone));
            return Json{{"id",obj.id},{"zones",std::move(zones)}};
        });
    edit("mesh.zone.remove", "Delete a named zone. The sculpt mask stays.",
        named, {"name"}, [](Object& obj, const Scene&, const Json& p) {
            const auto name = find_zone(obj, p.at("name")).name;
            std::erase_if(obj.zones, [&](const auto& zone) { return zone.name == name; });
            return Json{{"removed",name}};
        });
    edit("mesh.zone.copy", "Copy every zone of source onto id. Both need the same vertex and polygon order. Zones of the same name are replaced.",
        {{"source",id_schema}}, {"source"}, [other](Object& obj, const Scene& scene, const Json& p) {
            const auto& source = other(scene,p,"source");
            if (!same_topology(*source.mesh, *obj.mesh)) throw Error("Zone", "Zones need the same vertex and polygon order");
            if (source.zones.empty()) throw Error("Zone", "The source has no zone");
            auto names = Json::array();
            for (const auto& zone : source.zones) {
                store_zone(obj, zone);
                names.push_back(zone.name);
            }
            return Json{{"copied",std::move(names)}};
        });
    fields = named;
    fields["path"] = path_schema;
    const Json parts = {"Head","Body","EyeLeft","EyeRight","Mouth","Eyelashes","Eyebrows"};
    fields["part"] = {{"enum",parts}};
    fields["forward"] = {{"enum",{"+X","+Y"}}};
    add("mesh.morph.export_cydna", "Write a CyDNA v1 .cydnapack (neutral and sparse morphs in cm) or .json in local metres.",
        fields, {"path"}, false, [this, parts](const Json& p, const cymcp::CallContext& c) {
            const auto scene = snapshot();
            auto obj = find_object(scene,p);
            if (p.contains("name")) std::erase_if(obj.morphs, [&](const auto& m) { return m.name != p.at("name").get_ref<const std::string&>(); });
            if (obj.morphs.empty()) throw Error("Morph", "No matching targets");
            const auto path = path_of(p.at("path"));
            if (path.extension() == ".cydnapack") {
                const auto part = p.value("part","Body");
                const auto index = std::find(parts.begin(), parts.end(), Json(part)) - parts.begin();
                const auto data = encode_cydna_morphs(*obj.mesh, obj.morphs, obj.name,
                    static_cast<unsigned>(index), p.value("forward","+X") == "+Y");
                c.cancellation.check();
                write_bytes(path, data, max_scene_bytes);
                return Json{{"path",p.at("path")},{"targets",obj.morphs.size()},{"schema","CYDNAPCK.v1"},{"part",part}};
            }
            if (path.extension() != ".json") throw Error("Morph", "Choose a .cydnapack or .json file");
            Json data{{"schema","meshshade.cydna.morphs.v1"},{"units","metre"},{"up","Z"},
                      {"vertex_count",obj.mesh->vertices.size()},{"targets",describe_morphs(obj,true)}};
            c.cancellation.check();
            write_json(path, data, max_scene_bytes);
            return Json{{"path",p.at("path")},{"targets",obj.morphs.size()},{"schema",data["schema"]}};
        });
    add("mesh.verify_canonical", "Compare id to reference polygon order, UV0/1, split seams, normals and mirrored connectivity about local X or Y. Defects the reference already has are listed apart and only refuse a strict check.",
        {{"reference",id_schema},{"plane",numeric(-100000,100000)},{"mirror_axis",{{"enum",{"X","Y"}}}},{"tolerance",numeric(1e-9f,1)},{"symmetry",flag},{"strict",flag}},
        {"reference"}, true, [this, other](const Json& p, const cymcp::CallContext&) {
            const auto scene = snapshot();
            const auto& obj = find_object(scene,p);
            const auto r = verify_canonical(*other(scene,p,"reference").mesh, *morphed_mesh(obj),
                p.value("tolerance",1e-5f), p.value("plane",0.f), p.value("symmetry",true), p.value("mirror_axis","X") == "Y" ? 1u : 0u);
            return Json{{"id",obj.id},{"valid",r.valid(p.value("strict",false))},{"vertex_count",r.vertex_count},{"vertex_order",r.vertex_order},
                {"uv_count",r.uv_count},{"uv_mismatches",r.uv_mismatches},{"broken_seams",r.broken_seams},
                {"asymmetric_vertices",r.asymmetric_vertices},{"asymmetric_faces",r.asymmetric_faces},
                {"inverted_faces",r.inverted_faces},{"inverted_normals",r.inverted_normals},{"degenerate_faces",r.degenerate_faces},
                {"original",{{"asymmetric_vertices",r.original.asymmetric_vertices},{"asymmetric_faces",r.original.asymmetric_faces},
                             {"degenerate_faces",r.original.degenerate_faces}}},
                {"new",{{"asymmetric_vertices",r.asymmetric_vertices-r.original.asymmetric_vertices},
                        {"asymmetric_faces",r.asymmetric_faces-r.original.asymmetric_faces},
                        {"degenerate_faces",r.degenerate_faces-r.original.degenerate_faces}}}};
        });
}
