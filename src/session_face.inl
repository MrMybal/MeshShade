// SPDX-License-Identifier: GPL-3.0-or-later
// Checks of a talking head: eyelids over the eyes, lips, folded faces and size of the expressions.

namespace {
bool is_expression(const MorphTarget& morph) { return morph.category == "FacsExpression"; }

// The head at rest with its present shape, then its expressions one at a time.
struct FacePoses {
    std::vector<vec3> rest;
    std::vector<const MorphTarget*> expressions;

    // Null names keep every FacsExpression target.
    FacePoses(const Object& object, const Json* names) {
        std::vector<MorphTarget> shape;
        if (names) for (const auto& name : *names) {
            const auto it = std::ranges::find(object.morphs, name.get_ref<const std::string&>(), &MorphTarget::name);
            if (it == object.morphs.end()) throw Error("Morph", "Unknown expression: " + name.get<std::string>());
            expressions.push_back(&*it);
        } else for (const auto& morph : object.morphs) if (is_expression(morph)) expressions.push_back(&morph);
        for (const auto& morph : object.morphs)
            if (!is_expression(morph) && std::ranges::find(expressions, &morph) == expressions.end()) shape.push_back(morph);
        mesh = apply_morphs(*object.mesh, shape);
        rest = positions_of(mesh);
    }
    std::vector<vec3> at(const MorphTarget& expression, float weight = 1) const {
        auto result = rest;
        for (const auto& d : *expression.deltas) result[d.vertex] += weight * d.position;
        return result;
    }
    Mesh mesh;
};

bool closes_eye(const std::string& name) {
    auto lower = name;
    std::ranges::transform(lower, lower.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return lower.find("blink") != std::string::npos;
}

struct FaceLimits {
    double lid_low = -.2, lid_high = 1.5;   // Millimetres.
    double opening = .15;
    double crossing = 2.5;                  // Behind the line where the lips meet, nobody sees it.
    double expression = 8, base = 12;       // Centimetres.
    double folds = .1;                      // More than the reference.
};
FaceLimits face_limits(const Json& p) {
    FaceLimits result;
    if (p.contains("lid_gap_mm")) {
        result.lid_low = p["lid_gap_mm"][0].get<double>();
        result.lid_high = p["lid_gap_mm"][1].get<double>();
        if (!(result.lid_low < result.lid_high)) throw Error("FaceZone", "lid_gap_mm needs its lower limit first");
    }
    result.crossing = p.value("lip_crossing_mm", result.crossing);
    result.expression = p.value("max_expression_cm", result.expression);
    result.base = p.value("max_base_cm", result.base);
    result.folds = p.value("fold_margin", result.folds);
    return result;
}

// The zones named in the call, or the usual names when the head has them.
std::vector<float> face_zone(const Object& object, const Json& p, const char* key, const char* usual, Json& skipped) {
    const auto name = p.contains(key) ? p.at(key) : Json(usual);
    if (!p.contains(key) && std::ranges::find(object.zones, usual, &Zone::name) == object.zones.end()) {
        skipped.push_back(std::string(key) + ": no zone named " + usual);
        return {};
    }
    return zone_weights(find_zone(object, name), object.mesh->vertices.size());
}

// The first reference is the starting head. Any of them may have as many folded faces.
Json check_face(const Object& object, std::span<const Object* const> references, const Json& p, const cymcp::Cancellation& cancellation) {
    const auto limits = face_limits(p);
    const auto verdict = [](bool good) { return good ? "bon" : "à revoir"; };
    const FacePoses poses(object, p.contains("expressions") ? &p.at("expressions") : nullptr);
    auto skipped = Json::array();
    const auto lids = face_zone(object, p, "lids", "paupieres", skipped), lips = face_zone(object, p, "lips", "bouche", skipped);
    Face::Options options{lids, lips, {}};
    if (p.contains("eyes")) options.eyes = p.at("eyes").get<std::uint32_t>();
    const Face face(poses.mesh, options, cancellation);

    bool all = true;
    auto eyes = Json::array(), checks = Json::array();
    const auto check = [&](Json row, bool good) {
        row["verdict"] = verdict(good);
        all &= good;
        checks.push_back(std::move(row));
    };
    std::vector<Face::Lids> rest_lids;
    std::vector<std::vector<unsigned char>> near_eye;
    for (std::size_t i = 0; i < face.eyes().size(); ++i) {
        const auto& eye = face.eyes()[i];
        eyes.push_back({{"eye",i + 1},{"centre_m",{eye.centre.x,eye.centre.y,eye.centre.z}},{"radius_mm",1000 * eye.radius}});
        const auto state = rest_lids.emplace_back(face.lids(i, poses.rest, cancellation));
        const double lowest = std::min(state.lowest, state.sunk_edge);
        check({{"check","lid_gap"},{"eye",i + 1},{"lowest_mm",lowest},{"edge_mm",state.edge},{"limit_mm",{limits.lid_low,limits.lid_high}}},
            lowest >= limits.lid_low && state.edge >= limits.lid_low && state.edge <= limits.lid_high);
        auto& own = near_eye.emplace_back(poses.rest.size());
        for (const auto* patch : {&eye.lids, &eye.ball}) for (const auto v : patch->vertices) own[v] = 1;
    }
    if (face.has_lips()) {
        const auto state = face.lips(poses.rest, cancellation);
        check({{"check","lips_closed"},{"value_mm",state.opening},{"limit_mm",limits.opening * 2}}, state.opening <= limits.opening * 2);
        check({{"check","lips_crossing"},{"value_mm",state.crossing},{"limit_mm",limits.crossing}}, state.crossing <= limits.crossing);
    }
    std::vector<FacePoses> others;
    for (const auto* reference : references) others.emplace_back(*reference, nullptr);
    if (others.empty()) skipped.push_back("folded faces and distance to the base: no reference");
    const auto allowed = [&](std::size_t count) { return static_cast<std::size_t>(std::ceil(double(count) * (1 + limits.folds))); };
    const auto folds = face.folds(poses.rest);
    if (!others.empty()) {
        std::size_t base = 0;
        for (const auto& other : others) base = std::max(base, face.folds(other.rest));
        check({{"check","folded_faces"},{"value",folds},{"reference",base}}, folds <= allowed(base));
        // The head is what the expressions move. The rest of the body follows its bones.
        std::vector<unsigned char> head(poses.expressions.empty() ? 0 : poses.rest.size());
        for (const auto* expression : poses.expressions) for (const auto& d : *expression->deltas) head[d.vertex] = 1;
        float move = 0;
        for (std::size_t i = 0; i < poses.rest.size(); ++i) if (head.empty() || head[i]) move = std::max(move, glm::distance(poses.rest[i], others.front().rest[i]));
        check({{"check","base_distance"},{"value_cm",100 * double(move)},{"limit_cm",limits.base}}, 100 * double(move) <= limits.base);
    }

    std::vector<Json> rows(poses.expressions.size());
    parallel_jobs(rows.size(), [&](std::size_t index) {
        const auto* expression = poses.expressions[index];
        cancellation.check();
        Json row{{"name",expression->name}};
        auto review = Json::array();
        float move = 0;
        for (const auto& d : *expression->deltas) move = std::max(move, glm::length(d.position));
        row["move_cm"] = 100 * double(move);
        if (100 * double(move) > limits.expression) review.push_back("move");
        const auto pose = poses.at(*expression);
        row["folded_faces"] = face.folds(pose);
        // A reference without this expression still brings the folds of its rest.
        std::size_t count = 0;
        bool known = false;
        for (std::size_t i = 0; i < others.size(); ++i) {
            const auto it = std::ranges::find(references[i]->morphs, expression->name, &MorphTarget::name);
            count = std::max(count, face.folds(it == references[i]->morphs.end() ? others[i].rest : others[i].at(*it)));
            known |= it != references[i]->morphs.end();
        }
        if (known) {
            row["reference_folded_faces"] = count;
            if (row["folded_faces"].get<std::size_t>() > allowed(count)) review.push_back("folded_faces");
        }
        auto moved = Json::array();
        std::size_t closing = face.eyes().size();
        double least = 1e30;
        std::vector<Face::Lids> states(face.eyes().size());
        std::vector<unsigned char> touched(face.eyes().size());
        for (std::size_t i = 0; i < face.eyes().size(); ++i) {
            touched[i] = std::ranges::any_of(*expression->deltas, [&](const auto& d) { return near_eye[i][d.vertex] && glm::length(d.position) > 1e-5f; });
            if (!touched[i]) continue;
            states[i] = face.lids(i, pose, cancellation);
            if (const double left = states[i].opening / std::max(1e-9, rest_lids[i].opening); left < least) least = left, closing = i;
        }
        for (std::size_t i = 0; i < face.eyes().size(); ++i) if (touched[i]) {
            Json lid{{"eye",i + 1},{"lowest_mm",states[i].lowest},{"opening_mm",states[i].opening}};
            if (states[i].lowest < limits.lid_low) review.push_back("lid_gap");
            // A blink of one side is judged on the eye that it closes most.
            if (closes_eye(expression->name) && (i == closing || states[i].opening < .5 * rest_lids[i].opening) && states[i].opening > limits.opening)
                review.push_back("closed_eye");
            moved.push_back(std::move(lid));
        }
        if (!moved.empty()) row["lids"] = std::move(moved);
        if (!review.empty()) row["review"] = review;
        row["verdict"] = verdict(review.empty());
        rows[index] = std::move(row);
    });
    for (const auto& row : rows) all &= !row.contains("review");
    if (checks.empty() && rows.empty()) all = false; // Nothing was measured. The skipped list tells why.
    return {{"id",object.id},{"verdict",verdict(all)},{"passed",all},{"eyes",std::move(eyes)},{"checks",std::move(checks)},
            {"expressions",std::move(rows)},{"skipped",std::move(skipped)}};
}

Object& editable_face(Scene& scene, const Json& p) {
    auto& obj = find_object(scene, p);
    if (obj.instance_of || obj.decal || obj.design || obj.lod_of || !obj.sculpt_levels.empty() || obj.modifiers)
        throw Error("FaceZone", "Use an independent, baked mesh");
    if (!obj.morph_edit.empty()) throw Error("FaceZone", "Leave morph editing first with mesh.morph.edit");
    return obj;
}

// A head under correction with its expressions, as displacements from its rest.
struct FaceShape {
    Mesh rest;
    struct Expression { std::string name; std::vector<MorphDelta> rows; bool changed{}; };
    std::vector<Expression> expressions;

    std::vector<vec3> moves_of(const Expression& expression) const {
        std::vector<vec3> result(rest.vertices.size());
        for (const auto& d : expression.rows) result[d.vertex] = d.position;
        return result;
    }
    static void store(Expression& expression, std::span<const vec3> moves) {
        std::vector<MorphDelta> rows;
        for (std::uint32_t i = 0; i < moves.size(); ++i) if (moves[i] != vec3(0)) rows.push_back({i, moves[i], {}});
        const auto same = [](const MorphDelta& a, const MorphDelta& b) { return a.vertex == b.vertex && a.position == b.position; };
        if (std::ranges::equal(rows, expression.rows, same)) return;
        expression.rows = std::move(rows);
        expression.changed = true;
    }
};

std::vector<vec3> pose_of(std::span<const vec3> rest, std::span<const vec3> moves, float weight) {
    std::vector<vec3> result(rest.begin(), rest.end());
    for (std::size_t i = 0; i < result.size(); ++i) result[i] += weight * moves[i];
    return result;
}
double add_moves(std::vector<vec3>& to, std::span<const vec3> moves, float weight = 1) {
    float most = 0;
    for (std::size_t i = 0; i < to.size(); ++i) {
        to[i] += weight * moves[i];
        most = std::max(most, glm::length(moves[i]));
    }
    return 1000 * double(weight * most);
}

FaceShape face_shape(FacePoses poses) {
    FaceShape shape{std::move(poses.mesh), {}};
    for (const auto* expression : poses.expressions) shape.expressions.push_back({expression->name, *expression->deltas});
    return shape;
}

struct LidSeat {
    double low = .1, high = 1.4, dive = 1;
    bool lining = true;
};

// Moves the lids of the rest, then of each expression half way and complete. Returns the displacement of the rest.
std::vector<vec3> seat_lids(FaceShape& shape, std::span<const float> zone, std::optional<std::uint32_t> material, const LidSeat& wanted, Json& report, const cymcp::Cancellation& cancellation) {
    Face face(shape.rest, {zone, {}, material}, cancellation);
    const Face::Seating seating(shape.rest, face, zone, cancellation);
    const auto eyes = face.eyes().size();
    const auto states = [&](std::span<const vec3> pose) {
        std::vector<Face::Lids> result;
        for (std::size_t i = 0; i < eyes; ++i) result.push_back(face.lids(i, pose, cancellation));
        return result;
    };
    const auto describe = [&](const std::vector<Face::Lids>& before, const std::vector<Face::Lids>& after) {
        const auto one = [](const Face::Lids& s) { return Json{{"lowest_mm",std::min(s.lowest, s.sunk_edge)},{"edge_mm",s.edge},{"opening_mm",s.opening}}; };
        auto result = Json::array();
        for (std::size_t i = 0; i < before.size(); ++i) result.push_back({{"eye",i + 1},{"before",one(before[i])},{"after",one(after[i])}});
        return result;
    };
    Face::Seat seat{wanted.low, wanted.high, wanted.dive, true, {}, false};
    auto rest = positions_of(shape.rest);
    const auto origin = rest;
    const auto start = states(rest);
    // The edge of a sunk lid only shows once a part of it is out. The next turn finds more of it.
    for (int turn = 0; turn < 6 && add_moves(rest, seating.lids(rest, seat)) > .05; ++turn) face.search(rest, cancellation);
    seat.lining = wanted.lining;
    if (seat.lining) add_moves(rest, seating.lids(rest, seat));
    face.search(rest, cancellation); // The expressions are judged with the edges of the new rest.
    for (std::size_t i = 0; i < rest.size(); ++i) shape.rest.vertices[i].position = rest[i];
    std::vector<vec3> correction(rest.size());
    float most = 0;
    for (std::size_t i = 0; i < rest.size(); ++i) {
        correction[i] = rest[i] - origin[i];
        most = std::max(most, glm::length(correction[i]));
    }
    const auto calm = states(rest);
    report["rest"] = {{"max_move_mm",1000 * double(most)},{"eyes",describe(start, calm)}};
    seat.rest = false;
    std::vector<Json> rows(shape.expressions.size());
    parallel_jobs(rows.size(), [&](std::size_t index) {
        auto& expression = shape.expressions[index];
        cancellation.check();
        auto moves = shape.moves_of(expression);
        std::vector<unsigned char> touched(eyes);
        for (std::size_t i = 0; i < eyes; ++i) touched[i] = std::ranges::any_of(face.eyes()[i].cover.vertices, [&](auto v) { return glm::length(moves[v]) > 1e-5f; });
        if (std::ranges::none_of(touched, [](auto t) { return t != 0; })) return;
        const auto before = states(pose_of(rest, moves, 1));
        // An eye that a blink leaves open stays open.
        std::vector<unsigned char> close(eyes);
        if (closes_eye(expression.name)) for (std::size_t i = 0; i < eyes; ++i) close[i] = before[i].opening < .5 * calm[i].opening;
        const auto full = [&] {
            auto own = seat;
            own.close = close;
            return add_moves(moves, seating.lids(pose_of(rest, moves, 1), own));
        };
        auto half = seat;
        half.lining = false;
        double move = add_moves(moves, seating.lids(pose_of(rest, moves, .5f), half), 2);
        move = std::max(move, full());
        const auto after = states(pose_of(rest, moves, 1));
        FaceShape::store(expression, moves);
        rows[index] = {{"name",expression.name},{"max_move_mm",move},{"eyes",describe(before, after)}};
    });
    std::erase_if(rows, [](const Json& row) { return row.is_null(); });
    report["expressions"] = std::move(rows);
    return correction;
}

std::vector<MorphDelta> moved_rows(std::span<const vec3> moves) {
    std::vector<MorphDelta> rows;
    for (std::uint32_t i = 0; i < moves.size(); ++i) if (moves[i] != vec3(0)) rows.push_back({i, moves[i], {}});
    return rows;
}
} // namespace

void Session::register_face() {
    const Json limit_fields{
        {"lids",{{"type","string"},{"minLength",1},{"maxLength",128},{"description","Zone of the eyelids around both eyes. Default paupieres."}}},
        {"lips",{{"type","string"},{"minLength",1},{"maxLength",128},{"description","Zone of the lips. Default bouche."}}},
        {"eyes",{{"type","integer"},{"minimum",0},{"description","Material slot of the eyeballs. Default the separate round parts behind the lids."}}},
        {"lid_gap_mm",{{"type","array"},{"minItems",2},{"maxItems",2},{"items",numeric(-20,20)},{"description","Normal gap between the lids and the eyeball, default -0.2 to 1.5."}}}};
    auto fields = limit_fields;
    fields["id"] = id_schema;
    fields["reference"] = {{"type","integer"},{"minimum",1},{"description","Starting head with the same vertices. Gives the folded faces and the distance to the base."}};
    fields["expressions"] = {{"type","array"},{"maxItems",4096},{"items",morph_name_schema},{"description","Default every FacsExpression target."}};
    fields["lip_crossing_mm"] = numeric(0,20);
    fields["max_expression_cm"] = numeric(0,10000);
    fields["max_base_cm"] = numeric(0,10000);
    fields["fold_margin"] = {{"type","number"},{"minimum",0},{"maximum",10},{"description","Folded faces allowed over the reference, default 0.1 for ten percent."}};
    tools_.add({"mesh.face.check", "Check a talking head without changing it: gap between lids and eyeballs, closed eyes in a blink, lips at rest, folded faces, size of every "
        "expression and distance to the base. Each line answers bon or à revoir.",
        arguments(std::move(fields), {"id"}), {{"type","object"}}, true, [this](const Json& p, const cymcp::CallContext& context) {
            const auto scene = snapshot();
            const auto& object = find_object(scene, p);
            std::vector<const Object*> references;
            if (p.contains("reference")) {
                references.push_back(&find_object(scene, Json{{"id",p.at("reference")}}));
                if (!same_topology(*object.mesh, *references.front()->mesh)) throw Error("FaceZone", "The reference needs the same vertex and polygon order");
            }
            try { return check_face(object, references, p, context.cancellation); }
            catch (const std::invalid_argument& e) { throw Error("FaceZone", e.what()); }
        }, {}});

    fields = {{"id",id_schema},{"lids",limit_fields["lids"]},{"eyes",limit_fields["eyes"]},
        {"gap_mm",{{"type","array"},{"minItems",2},{"maxItems",2},{"items",numeric(-20,20)},{"description","Gap wanted between the edge of the lids and the eyeball, default 0.1 to 1.4."}}},
        {"expressions",{{"type","array"},{"maxItems",4096},{"items",morph_name_schema},{"description","Default every FacsExpression target. Those that leave the lids alone are not changed."}}},
        {"lining",{{"type","boolean"},{"description","Take the lining under the eyeball right behind the edge. Default true."}}},
        {"lining_depth_mm",numeric(0,20)},
        {"name",morph_name_schema},
        {"output",{{"enum",{"morph","mesh"}},{"description","Where the correction of the rest goes. The expressions are always corrected in place."}}},
        {"apply",{{"type","boolean"}}},{"expected_document_stamp",{{"type","integer"},{"minimum",1}}}};
    tools_.add({"mesh.face.seat_lids", "Seat the eyelids on the eyeballs at rest and in every expression: the edge comes back to a normal gap, the lining goes under the eyeball, blinks close completely. "
        "Only the zone of the lids moves. Preview by default, with the gaps before and after. apply=true writes a morph named lid_seat, or the mesh, and corrects the expressions.",
        arguments(std::move(fields), {"id"}), {{"type","object"}}, false, [this](const Json& p, const cymcp::CallContext& context) {
            auto next = snapshot();
            if (next.document_stamp != p.value("expected_document_stamp", next.document_stamp)) throw Error("SceneChanged", "Repeat the preview");
            auto& obj = editable_face(next, p);
            const auto name = p.value("name", std::string("lid_seat"));
            LidSeat wanted;
            if (p.contains("gap_mm")) {
                wanted.low = p["gap_mm"][0].get<double>();
                wanted.high = p["gap_mm"][1].get<double>();
                if (!(wanted.low < wanted.high)) throw Error("FaceZone", "gap_mm needs its lower limit first");
            }
            wanted.dive = p.value("lining_depth_mm", wanted.dive);
            wanted.lining = p.value("lining", true);
            // A repeated correction starts again from the rest without the previous one.
            auto bare = obj;
            std::erase_if(bare.morphs, [&](const auto& morph) { return morph.name == name; });
            FacePoses poses(bare, p.contains("expressions") ? &p.at("expressions") : nullptr);
            auto shape = face_shape(std::move(poses));
            Json result{{"id",obj.id},{"document_stamp",next.document_stamp},{"applied",false}};
            const auto zone = zone_weights(find_zone(obj, p.contains("lids") ? p.at("lids") : Json("paupieres")), obj.mesh->vertices.size());
            std::vector<vec3> moves;
            try {
                moves = seat_lids(shape, zone, p.contains("eyes") ? std::optional(p.at("eyes").get<std::uint32_t>()) : std::nullopt, wanted, result, context.cancellation);
            } catch (const std::invalid_argument& e) { throw Error("FaceZone", e.what()); }
            if (!p.value("apply",false)) return result;
            const MorphShading shading(*obj.mesh);
            MorphTarget rest{name, 1.f, std::make_shared<std::vector<MorphDelta>>(shading.complete(moved_rows(moves))), "FaceIdentity"};
            obj.morphs = std::move(bare.morphs);
            for (const auto& own : shape.expressions) if (own.changed) {
                context.cancellation.check();
                std::ranges::find(obj.morphs, own.name, &MorphTarget::name)->deltas = std::make_shared<std::vector<MorphDelta>>(shading.complete(own.rows));
            }
            if (p.value("output","morph") == "mesh") {
                obj.mesh = std::make_shared<Mesh>(apply_morphs(*obj.mesh, std::span(&rest, 1)));
                keep_edited_mesh(obj);
            } else {
                store_morph(obj, std::move(rest));
                result["morph"] = name;
            }
            result["applied"] = true;
            context.cancellation.check();
            std::lock_guard lock(mutex_);
            if (scene_.revision != next.revision) throw Error("SceneChanged", "Repeat the preview");
            commit(std::move(next));
            return result;
        }, {}});
}
