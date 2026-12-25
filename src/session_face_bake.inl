// SPDX-License-Identifier: GPL-3.0-or-later
// Fixes a face composed from several donors: a new rest, and expressions that follow the parts of each donor.

namespace {
// One zone of the face with the donor that its targets come from.
struct FacePart {
    const Zone* zone{};
    const Object* donor{};
    std::string morph;
    std::array<float, 3> weights{}; // Shape, size, position.
    ZoneMorphOptions options;
};

constexpr std::array<const char*, 3> part_suffixes{"", "_size", "_position"};

// The targets of the part, as mesh.morph.extract_zone names them.
bool read_part(const Object& object, FacePart& part) {
    bool found = false;
    for (std::size_t i = 0; i < part_suffixes.size(); ++i) {
        const auto it = std::ranges::find(object.morphs, part.morph + part_suffixes[i], &MorphTarget::name);
        if (it == object.morphs.end()) continue;
        part.weights[i] = it->weight;
        found = true;
    }
    return found;
}

std::vector<FacePart> face_parts(const Scene& scene, const Object& object, const Json& p) {
    std::vector<FacePart> parts;
    const auto head = std::ranges::find_if(object.zones, [](const Zone& zone) { return zone.name == "head" || zone.name == "tete"; });
    const auto add = [&](FacePart part) {
        if (!part.options.head && head != object.zones.end()) part.options.head = &*head;
        if (!same_topology(*object.mesh, *part.donor->mesh)) throw Error("FaceBake", "The donor needs the same vertex and polygon order: " + part.donor->name);
        parts.push_back(std::move(part));
    };
    if (p.contains("parts")) {
        for (const auto& row : p.at("parts")) {
            FacePart part;
            part.zone = &find_zone(object, row.at("zone"));
            part.donor = &find_object(scene, Json{{"id",row.at("donor")}});
            part.morph = row.value("name", part.zone->name + "_" + part.donor->name);
            if (row.contains("ring")) part.options.ring_low = row["ring"][0].get<float>(), part.options.ring_high = row["ring"][1].get<float>();
            if (row.contains("head")) part.options.head = &find_zone(object, row.at("head"));
            part.options.rigid_parts = row.value("rigid_parts", true);
            if (!read_part(object, part)) throw Error("FaceBake", "No target named " + part.morph + ". Extract the zone first with mesh.morph.extract_zone");
            add(std::move(part));
        }
        return parts;
    }
    for (const auto& zone : object.zones) for (const auto& donor : scene.objects) {
        if (donor.id == object.id || donor.instance_of) continue;
        FacePart part{&zone, &donor, zone.name + "_" + donor.name, {}, {}};
        if (!read_part(object, part)) continue;
        if (std::ranges::any_of(parts, [&](const auto& other) { return other.morph == part.morph; }))
            throw Error("FaceBake", "Two donors are named " + donor.name + ". Give parts");
        add(std::move(part));
    }
    return parts;
}

// Brings the lips back where the blend made them cross more than the faces it comes from.
std::vector<vec3> seat_lips(FaceShape& shape, std::span<const float> zone, std::span<const FacePoses> sources, double limit, Json& report,
                            const cymcp::Cancellation& cancellation) {
    const Face face(shape.rest, {{}, zone, {}}, cancellation);
    const Face::Seating seating(shape.rest, face, zone, cancellation);
    auto rest = positions_of(shape.rest);
    const auto row = [](const Face::Lips& s) { return Json{{"opening_mm",s.opening},{"crossing_mm",s.crossing}}; };
    const auto before = face.lips(rest, cancellation);
    const auto moves = seating.lips(rest, limit);
    const double most = add_moves(rest, moves);
    for (std::size_t i = 0; i < rest.size(); ++i) shape.rest.vertices[i].position = rest[i];
    report["rest"] = {{"max_move_mm",most},{"before",row(before)},{"after",row(face.lips(rest, cancellation))}};
    std::vector<Json> rows(shape.expressions.size());
    parallel_jobs(rows.size(), [&](std::size_t index) {
        auto& expression = shape.expressions[index];
        cancellation.check();
        if (std::ranges::none_of(expression.rows, [&](const auto& d) { return zone[d.vertex] > 0 && glm::length(d.position) > 1e-5f; })) return;
        auto own = shape.moves_of(expression);
        const auto pose = pose_of(rest, own, 1);
        const double crossing = face.lips(pose, cancellation).crossing;
        if (crossing <= limit) return;
        // Rolled or pressed lips cross on purpose.
        double allowed = limit;
        for (const auto& source : sources) {
            const auto it = std::ranges::find(source.expressions, expression.name, &MorphTarget::name);
            if (it != source.expressions.end()) allowed = std::max(allowed, face.lips(source.at(**it), cancellation).crossing);
        }
        if (crossing <= allowed + .1) return;
        const double move = add_moves(own, seating.lips(pose, allowed, false));
        rows[index] = {{"name",expression.name},{"max_move_mm",move},{"allowed_mm",allowed},{"before_mm",crossing},
            {"after_mm",face.lips(pose_of(rest, own, 1), cancellation).crossing}};
        FaceShape::store(expression, own);
    });
    std::erase_if(rows, [](const Json& row) { return row.is_null(); });
    report["expressions"] = std::move(rows);
    return moves;
}
} // namespace

void Session::register_face_bake() {
    const Json flag{{"type","boolean"}}, zone_name{{"type","string"},{"minLength",1},{"maxLength",128}};
    const Json part{{"type","object"},{"required",{"zone","donor"}},{"additionalProperties",false},{"properties",{
        {"zone",zone_name},{"donor",id_schema},
        {"name",{{"type","string"},{"minLength",1},{"maxLength",128},{"description","Name given to mesh.morph.extract_zone. Default zone_donor."}}},
        {"ring",{{"type","array"},{"minItems",2},{"maxItems",2},{"items",numeric(0,1)}}},{"head",zone_name},{"rigid_parts",flag}}}};
    tools_.add({"mesh.face.bake", "Fix a face composed by zones as a new rest with new expressions. Each zone takes the expressions of its donor, turned, scaled and weighted "
        "like its shape. Then the eyelids and the lips are seated again and the result is checked. Preview by default. apply=true writes it, in place or as a new object with name.",
        arguments({{"id",id_schema},
            {"parts",{{"type","array"},{"minItems",1},{"maxItems",max_zones},{"items",part},{"description","Default every target named zone_donor, with the zones of id and the objects of the scene."}}},
            {"lids",{{"type","string"},{"minLength",1},{"maxLength",128},{"description","Zone of the eyelids around both eyes. Default paupieres."}}},
            {"lips",{{"type","string"},{"minLength",1},{"maxLength",128},{"description","Zone of the lips. Default bouche."}}},
            {"eyes",{{"type","integer"},{"minimum",0},{"description","Material slot of the eyeballs. Default the separate round parts behind the lids."}}},
            {"seat",{{"type","boolean"},{"description","Seat the lids and the lips after the blend. Default true."}}},
            {"check",{{"type","boolean"},{"description","Run mesh.face.check on the result, against the face and its donors. Default true."}}},
            {"lip_crossing_mm",numeric(0,20)},
            {"name",{{"type","string"},{"minLength",1},{"maxLength",128},{"description","Write a new object and keep this one."}}},
            {"apply",flag},{"expected_document_stamp",{{"type","integer"},{"minimum",1}}}}, {"id"}),
        {{"type","object"}}, false, [this](const Json& p, const cymcp::CallContext& context) {
            const auto scene = snapshot();
            if (scene.document_stamp != p.value("expected_document_stamp", scene.document_stamp)) throw Error("SceneChanged", "Repeat the preview");
            auto next = scene;
            const Object& source = find_object(scene, p);
            Object& edited = editable_face(next, p);
            auto made = edited;
            const auto& cancellation = context.cancellation;
            const auto parts = face_parts(scene, source, p);
            const auto identity = [](const MorphTarget& morph) { return morph.category == "FaceIdentity"; };
            Json result{{"id",source.id},{"document_stamp",scene.document_stamp},{"applied",false}};

            // The rest as the sliders show it.
            std::vector<MorphTarget> frozen;
            auto names = Json::array(), alone = Json::array();
            for (const auto& morph : source.morphs) if (identity(morph)) {
                frozen.push_back(morph);
                names.push_back(morph.name);
                const auto of_part = [&](const FacePart& part) {
                    return std::ranges::any_of(part_suffixes, [&](const char* suffix) { return morph.name == part.morph + suffix; });
                };
                if (morph.weight != 0 && std::ranges::none_of(parts, of_part)) alone.push_back(morph.name);
            }
            if (frozen.empty()) throw Error("FaceBake", "This face has no FaceIdentity target to fix");
            result["frozen"] = std::move(names);
            // Their shape stays, and the expressions there are those of the face.
            if (!alone.empty()) result["without_donor"] = std::move(alone);
            made.mesh = std::make_shared<Mesh>(apply_morphs(*source.mesh, frozen));
            std::erase_if(made.morphs, identity);

            std::vector<const MorphTarget*> expressions;
            for (const auto& morph : source.morphs) if (morph.category == "FacsExpression" || morph.category == "FacsCorrective") expressions.push_back(&morph);
            std::vector<std::shared_ptr<const Mesh>> shapes;
            std::vector<ZoneBlend> blends;
            for (const auto& own : parts) {
                shapes.push_back(morphed_mesh(*own.donor));
                blends.push_back({shapes.back().get(), own.donor->morphs, own.zone, own.options, own.weights[0], own.weights[1], own.weights[2]});
            }
            std::vector<ZoneBlendReport> reports;
            std::vector<unsigned char> changed;
            std::vector<std::vector<MorphDelta>> blended;
            try { blended = blend_expressions(*source.mesh, expressions, blends, reports, changed); }
            catch (const std::invalid_argument& e) { throw Error("FaceBake", e.what()); }
            auto rows = Json::array();
            for (std::size_t i = 0; i < parts.size(); ++i) {
                double size = 0, points = 0;
                for (const auto& side : reports[i].seat.sides) size += side.size * double(side.ring), points += double(side.ring);
                rows.push_back({{"zone",parts[i].zone->name},{"donor",parts[i].donor->id},{"shape",parts[i].weights[0]},{"size",parts[i].weights[1]},
                    {"position",parts[i].weights[2]},{"donor_scale",size / points},{"expressions",reports[i].expressions},
                    {"missing_expressions",expressions.size() - reports[i].expressions}});
            }
            result["parts"] = std::move(rows);
            for (std::size_t i = 0; i < expressions.size(); ++i) {
                auto& morph = *std::ranges::find(made.morphs, expressions[i]->name, &MorphTarget::name);
                morph.deltas = std::make_shared<std::vector<MorphDelta>>(std::move(blended[i]));
            }
            for (std::size_t i = 0; i < changed.size(); ++i) if (made.mesh->vertices[i].position != source.mesh->vertices[i].position) changed[i] = 1;

            // The faces that the result is judged against.
            auto start = source;
            std::erase_if(start.morphs, identity);
            std::vector<const Object*> references{&start};
            for (const auto& own : parts) if (std::ranges::find(references, own.donor) == references.end()) references.push_back(own.donor);
            const double crossing = p.value("lip_crossing_mm", FaceLimits{}.crossing);
            auto skipped = Json::array();
            if (p.value("seat",true)) try {
                const auto lids = face_zone(source, p, "lids", "paupieres", skipped), lips = face_zone(source, p, "lips", "bouche", skipped);
                const auto reached = [&](std::span<const float> zone) {
                    for (std::size_t i = 0; i < zone.size(); ++i) if (zone[i] > 0 && changed[i]) return true;
                    return false;
                };
                auto shape = face_shape(FacePoses(made, nullptr));
                std::vector<vec3> total(changed.size());
                bool moved = false;
                if (reached(lids)) {
                    Json report;
                    const auto eyes = p.contains("eyes") ? std::optional(p.at("eyes").get<std::uint32_t>()) : std::nullopt;
                    add_moves(total, seat_lids(shape, lids, eyes, {}, report, cancellation));
                    double most = 0;
                    for (const auto& row : report["expressions"]) most = std::max(most, row["max_move_mm"].get<double>());
                    result["lids"] = {{"rest",report["rest"]},{"expressions",report["expressions"].size()},{"max_expression_move_mm",most}};
                    moved = true;
                } else if (!lids.empty()) skipped.push_back("lids: no part reaches them");
                if (reached(lips)) {
                    Json report;
                    std::vector<FacePoses> sources;
                    for (const auto* reference : references) sources.emplace_back(*reference, nullptr);
                    add_moves(total, seat_lips(shape, lips, sources, crossing, report, cancellation));
                    result["lips"] = std::move(report);
                    moved = true;
                } else if (!lips.empty()) skipped.push_back("lips: no part reaches them");
                if (moved) {
                    const MorphTarget correction{"seat", 1.f, std::make_shared<std::vector<MorphDelta>>(MorphShading(*made.mesh).complete(moved_rows(total))), "FaceIdentity"};
                    made.mesh = std::make_shared<Mesh>(apply_morphs(*made.mesh, std::span(&correction, 1)));
                    for (auto& own : shape.expressions) if (own.changed)
                        std::ranges::find(made.morphs, own.name, &MorphTarget::name)->deltas = std::make_shared<std::vector<MorphDelta>>(std::move(own.rows));
                }
            } catch (const std::invalid_argument& e) { throw Error("FaceZone", e.what()); }
            if (!skipped.empty()) result["skipped"] = skipped;

            if (p.value("check",true)) {
                Json limits{{"id",source.id},{"lip_crossing_mm",crossing}};
                for (const char* key : {"lids", "lips", "eyes"}) if (p.contains(key)) limits[key] = p.at(key);
                Json report;
                try { report = check_face(made, references, limits, cancellation); }
                catch (const std::invalid_argument& e) { throw Error("FaceZone", e.what()); }
                auto review = Json::array();
                for (auto& row : report["expressions"]) if (row.contains("review")) review.push_back(std::move(row));
                result["check"] = {{"verdict",report["verdict"]},{"passed",report["passed"]},{"checks",report["checks"]},
                    {"expressions",expressions.size()},{"review",std::move(review)},{"skipped",report["skipped"]}};
            }
            if (!p.value("apply",false)) return result;

            // Normals of the new expressions. Those that did not change on an unchanged rest keep their own.
            const bool still = std::ranges::none_of(changed, [](auto c) { return c != 0; });
            const MorphShading shading(*made.mesh);
            for (const auto* expression : expressions) {
                cancellation.check();
                auto& morph = *std::ranges::find(made.morphs, expression->name, &MorphTarget::name);
                if (still) morph.deltas = expression->deltas;
                else morph.deltas = std::make_shared<std::vector<MorphDelta>>(shading.complete(*morph.deltas));
            }
            keep_edited_mesh(made);
            result["applied"] = true;
            cancellation.check();
            std::lock_guard lock(mutex_);
            if (scene_.revision != next.revision) throw Error("SceneChanged", "Repeat the preview");
            if (p.contains("name")) {
                if (next.objects.size() == max_objects) throw Error("SceneLimit", "Object limit reached");
                auto copy = duplicate_object(next, made, false, vec3(0));
                copy.id = next.selected = next_id_++;
                copy.name = p.at("name").get<std::string>();
                result["id"] = copy.id;
                next.objects.push_back(std::move(copy));
            } else edited = std::move(made);
            commit(std::move(next));
            return result;
        }, {}});
}
