// SPDX-License-Identifier: GPL-3.0-or-later
// Assembly checks. Included inside Session::register_shapes.
    const Json pair_schema{{"type", "array"}, {"minItems", 2}, {"maxItems", 2}, {"items", id_schema}};
    const Json attachment_schema = arguments({{"id", id_schema}, {"name", label}, {"socket", socket_name},
        {"position", vec_schema()}, {"target", id_schema}, {"max_gap", numeric(0, 10000)}, {"max_depth", numeric(0, 10000)}}, {"id"});
    const Json moving_schema = arguments({{"id", id_schema}, {"group", group_schema},
        {"parts", {{"type", "array"}, {"minItems", 1}, {"maxItems", 50000}, {"items", {{"type", "integer"}, {"minimum", 0}}},
                   {"description", "Shell numbers of this object, as listed with parts=true. Omit for the whole object."}}},
        {"min_clearance", {{"type", "number"}, {"minimum", 0}, {"maximum", 1000}, {"description", "Play it needs, in metres. Default tolerance."}}},
        {"max_clearance", {{"type", "number"}, {"minimum", 0}, {"maximum", 100000}, {"description", "Farthest it may stand from its nearest neighbour. Default search."}}}}, {});
    read("scene.check_contacts", "Check how placed objects meet: gaps, penetration depth, openings along a joint, doubled surfaces, "
         "floating pieces and lost supports, with positions in world metres. A closed mesh says nothing about its neighbours, "
         "so run this after assembling. attachments name the ends that must touch, sockets included.",
        {{"ids", id_list}, {"group", group_schema},
         {"parts", {{"type", "boolean"}, {"description", "Check every disconnected shell separately. Default true for a single object."}}},
         {"tolerance", {{"type", "number"}, {"minimum", 1e-7}, {"maximum", 1000}, {"description", "Accepted gap or overlap. Default 0.0001 m."}}},
         {"search", {{"type", "number"}, {"minimum", 1e-6}, {"maximum", 1000}, {"description", "Report near misses up to this distance. Default 0.01 m."}}},
         {"max_overlap", {{"type", "number"}, {"minimum", 0}, {"maximum", 10000}, {"description", "Report deeper undeclared penetrations as issues."}}},
         {"max_opening", {{"type", "number"}, {"minimum", 0}, {"maximum", 10000}, {"description", "Report touching pairs whose facing surfaces open wider."}}},
         {"allow", {{"type", "array"}, {"maxItems", 100000}, {"items", pair_schema}, {"description", "Pairs that overlap on purpose."}}},
         {"ground", {{"type", "number"}, {"minimum", -100000}, {"maximum", 100000}, {"description", "Height that also supports pieces."}}},
         {"attachments", {{"type", "array"}, {"maxItems", 4096}, {"items", attachment_schema}}},
         {"moving", {{"type", "array"}, {"maxItems", 4096}, {"items", moving_schema}, {"description", "Pieces that must keep play, such as wheels, "
             "hatches and nozzles. Their play is no longer a gap or a floating piece. Too little of it, a contact or a distant piece is an issue. List hinge pairs in allow."}}},
         {"limit", {{"type", "integer"}, {"minimum", 1}, {"maximum", 4096}, {"description", "Entries per list. Default 64."}}}}, {},
        [this](const Json& params, const cymcp::CallContext& context) {
            const auto scene = snapshot();
            const auto check = [&] { context.cancellation.check(); };
            const double tolerance = params.value("tolerance", 1e-4);
            double search = std::max(tolerance, params.value("search", .01));
            const std::size_t limit = params.value("limit", 64u);
            std::set<std::uint64_t> chosen;
            for (const auto& id : params.value("ids", Json::array())) chosen.insert(find_object(scene, Json{{"id", id}}).id);
            if (params.contains("group")) {
                const auto path = read_group(params.at("group"));
                for (const auto& object : scene.objects) if (in_group(object, path)) chosen.insert(object.id);
                if (chosen.empty()) throw Error("GroupNotFound", "No object in this group");
            }
            const bool filtered = params.contains("ids") || params.contains("group");
            std::vector<const Object*> objects;
            for (const auto& object : scene.objects)
                if (!object.decal && !object.lod_of && !effective_mesh(object)->indices.empty() && (filtered ? chosen.contains(object.id) : object.visible))
                    objects.push_back(&object);
            if (objects.empty()) throw Error("EmptyScene", "No mesh to check");
            const bool parts = params.value("parts", objects.size() == 1 && objects[0]->array_count == 1);

            struct Unit { const Object* object; PlacedShape shape; std::uint32_t copy, part; };
            std::vector<Unit> units;
            std::map<const Mesh*, std::vector<std::shared_ptr<const ContactShape>>> shapes;
            for (const auto* object : objects) {
                check();
                const auto& mesh = effective_mesh(*object);
                auto& list = shapes[mesh.get()];
                if (list.empty()) list = contact_shapes(mesh, parts);
                for (std::uint32_t copy = 0; copy < object->array_count; ++copy)
                    for (std::uint32_t part = 0; part < list.size(); ++part)
                        units.push_back({object, {list[part], glm::dvec3(object->position) + glm::dvec3(object->array_step) * double(copy)}, copy, part});
                if (units.size() > 50000) throw Error("ContactLimit", "Too many separate pieces. Check fewer objects, or use parts=false");
            }
            // Which moving piece a unit belongs to, if any. Units of one piece move together.
            struct Moving { double low, high; };
            std::vector<Moving> moving;
            std::vector<int> mover(units.size(), -1);
            for (const auto& item : params.value("moving", Json::array())) {
                if (item.contains("id") == item.contains("group")) throw Error("Moving", "Give either an object id or a group for each moving piece");
                if (item.contains("parts") && (!parts || !item.contains("id"))) throw Error("Moving", "Shell numbers need an object id and parts=true");
                const auto low = item.value("min_clearance", tolerance);
                search = std::max(search, low);
                const auto high = item.value("max_clearance", std::max(search, low));
                if (high < low) throw Error("Moving", "max_clearance is below min_clearance");
                const auto group = item.contains("group") ? read_group(item.at("group")) : std::string();
                const auto id = item.contains("id") ? find_object(scene, item).id : 0;
                const auto chosen_parts = item.value("parts", std::set<std::uint32_t>{});
                std::size_t count = 0;
                for (std::size_t i = 0; i < units.size(); ++i) {
                    const auto& unit = units[i];
                    if (id ? unit.object->id != id || (!chosen_parts.empty() && !chosen_parts.contains(unit.part)) : !in_group(*unit.object, group)) continue;
                    if (mover[i] >= 0) throw Error("Moving", unit.object->name + " is listed in two moving pieces");
                    mover[i] = int(moving.size());
                    ++count;
                }
                if (!count) throw Error("Moving", "A moving piece is not among the checked objects");
                moving.push_back({low, high});
            }
            const auto place = [](glm::dvec3 p) { return Json::array({p.x, p.y, p.z}); };
            const auto name = [&](const Unit& unit) {
                Json out{{"id", unit.object->id}, {"name", unit.object->name}};
                if (unit.object->array_count > 1) out["copy"] = unit.copy;
                if (parts) { out["part"] = unit.part; out["triangle"] = unit.shape.shape->first_triangle; }
                return out;
            };

            // Declared relations may overlap.
            std::set<std::pair<std::uint64_t, std::uint64_t>> allowed;
            const auto allow = [&](std::uint64_t a, std::uint64_t b) { allowed.emplace(std::min(a, b), std::max(a, b)); };
            for (const auto& pair : params.value("allow", Json::array())) allow(pair[0].get<std::uint64_t>(), pair[1].get<std::uint64_t>());
            for (const auto& link : scene.connections) allow(link[0][0].get<std::uint64_t>(), link[1][0].get<std::uint64_t>());
            for (const auto& object : scene.objects) if (object.support) allow(object.id, object.support->target);

            // Sweep along X, then keep boxes within the search distance.
            std::vector<std::uint32_t> order(units.size());
            for (std::uint32_t i = 0; i < order.size(); ++i) order[i] = i;
            std::ranges::sort(order, {}, [&](auto i) { return units[i].shape.low().x; });
            struct Pair { std::uint32_t a, b; };
            std::vector<Pair> pairs;
            for (std::size_t i = 0; i < order.size(); ++i) {
                if (!(i & 255)) check();
                const auto& a = units[order[i]].shape;
                const auto high = a.high() + search, low = a.low() - search;
                for (std::size_t j = i + 1; j < order.size(); ++j) {
                    const auto& b = units[order[j]].shape;
                    if (b.low().x > high.x) break;
                    if (b.low().y > high.y || b.low().z > high.z || b.high().y < low.y || b.high().z < low.z) continue;
                    pairs.push_back({std::min(order[i], order[j]), std::max(order[i], order[j])});
                }
                if (pairs.size() > 2'000'000) throw Error("ContactLimit", "Too many neighbouring pieces. Check fewer objects at once");
            }
            std::ranges::sort(pairs, {}, [](const Pair& p) { return std::pair{p.a, p.b}; });

            struct Contact { bool found{}, joined{}, contained{}; ContactGap gap; ContactDetail detail; float angle{}; };
            std::vector<Contact> contacts(pairs.size());
            std::atomic_size_t cursor{};
            parallel_blocks(pairs.size(), 1, [&](std::size_t, std::size_t) {
                for (std::size_t i; (i = cursor++) < pairs.size();) {
                    check();
                    const auto &a = units[pairs[i].a].shape, &b = units[pairs[i].b].shape;
                    auto& out = contacts[i];
                    // One piece swallowed by the other leaves both surfaces apart.
                    const auto swallowed = [](const PlacedShape& inner, const PlacedShape& outer) {
                        return outer.shape->closed && glm::all(glm::greaterThanEqual(inner.low(), outer.low())) &&
                            glm::all(glm::lessThanEqual(inner.high(), outer.high())) &&
                            outer.shape->inside(inner.shape->corner() + inner.offset - outer.offset);
                    };
                    const auto gap = contact_gap(a, b, search, tolerance * 1e-3, check);
                    if (gap) out.gap = *gap;
                    if (!gap || gap->distance > 0) out.contained = swallowed(a, b) || swallowed(b, a);
                    if (!gap && !out.contained) continue;
                    out.found = true;
                    out.joined = out.contained || out.gap.distance <= tolerance;
                    if (out.joined) out.detail = contact_detail(a, b, search, tolerance, check);
                }
            });

            auto list = Json::array();
            // Broken links first, then the widest defects. Near misses inside one connected set come last.
            struct Issue { int rank; double size; Json entry; };
            std::vector<Issue> found;
            std::size_t touching = 0, gaps = 0, overlaps = 0, clearances = 0;
            std::vector<std::uint32_t> parent(units.size());
            for (std::uint32_t i = 0; i < parent.size(); ++i) parent[i] = i;
            const auto root = [&](std::uint32_t i) {
                while (parent[i] != i) i = parent[i] = parent[parent[i]];
                return i;
            };
            const auto report = [&](const char* kind, int rank, double size, Json entry) {
                entry["kind"] = kind;
                found.push_back({rank, size, std::move(entry)});
            };
            for (std::size_t i = 0; i < pairs.size(); ++i)
                if (contacts[i].joined && root(pairs[i].a) != root(pairs[i].b)) parent[root(pairs[i].a)] = root(pairs[i].b);
            for (std::size_t i = 0; i < pairs.size(); ++i) {
                const auto& c = contacts[i];
                if (!c.found) continue;
                const auto &a = units[pairs[i].a], &b = units[pairs[i].b];
                const bool overlap = c.contained || c.detail.depth > tolerance;
                const bool declared = allowed.contains(std::minmax(a.object->id, b.object->id));
                Json entry{{"a", name(a)}, {"b", name(b)}, {"state", !c.joined ? "gap" : c.contained ? "inside" : overlap ? "overlap" : "touch"},
                           {"position", place(c.joined && overlap ? c.detail.depth_at : (c.gap.first + c.gap.second) * .5)}};
                if (declared) entry["declared"] = true;
                const auto first = mover[pairs[i].a], second = mover[pairs[i].b];
                const bool free = first != second && !declared;
                if (free) {
                    const auto needed = std::max(first < 0 ? 0 : moving[first].low, second < 0 ? 0 : moving[second].low);
                    entry["min_clearance_m"] = needed;
                    if (!c.joined && c.gap.distance >= needed) {
                        ++clearances;
                        entry["state"] = "clearance";
                        entry["gap_m"] = c.gap.distance;
                    } else {
                        ++(!c.joined ? gaps : overlap ? overlaps : touching);
                        if (c.joined) entry["depth_m"] = overlap ? c.detail.depth : 0;
                        else entry["gap_m"] = c.gap.distance;
                        report(c.joined ? "blocked" : "clearance", 1, c.joined ? needed + (overlap ? c.detail.depth : 0) : needed - c.gap.distance, entry);
                    }
                } else if (!c.joined) {
                    ++gaps;
                    entry["gap_m"] = c.gap.distance;
                    entry["from"] = place(c.gap.first);
                    entry["to"] = place(c.gap.second);
                    const bool connected = root(pairs[i].a) == root(pairs[i].b);
                    entry["connected"] = connected;
                    report("gap", connected ? 6 : 2, connected ? -c.gap.distance : c.gap.distance, entry);
                } else {
                    ++(overlap ? overlaps : touching);
                    if (overlap) entry["depth_m"] = c.detail.depth;
                    if (c.detail.opening > 0) {
                        entry["opening_m"] = c.detail.opening;
                        entry["opening_at"] = place(c.detail.opening_at);
                        entry["opening_area_m2"] = c.detail.opening_area;
                    }
                    if (overlap && !declared && params.contains("max_overlap") && c.detail.depth > params.at("max_overlap").get<double>())
                        report("overlap", 4, c.detail.depth, entry);
                    if (params.contains("max_opening") && c.detail.opening > params.at("max_opening").get<double>()) {
                        auto issue = entry;
                        issue["position"] = place(c.detail.opening_at);
                        report("opening", 3, c.detail.opening, std::move(issue));
                    }
                    // Two surfaces at the same place with the same orientation flicker when rendered.
                    if (c.detail.duplicate_area > 100 * tolerance * tolerance) {
                        entry["doubled_area_m2"] = c.detail.duplicate_area;
                        auto issue = entry;
                        issue["position"] = place(c.detail.duplicate_at);
                        report("doubled_surface", 5, c.detail.duplicate_area, std::move(issue));
                    }
                }
                if (list.size() < limit) list.push_back(std::move(entry));
            }

            // Pieces are held by the ground when given, otherwise by the largest connected set.
            std::map<std::uint32_t, std::vector<std::uint32_t>> sets;
            for (std::uint32_t i = 0; i < units.size(); ++i) sets[root(i)].push_back(i);
            std::map<std::uint32_t, double> near; // Closest neighbour met by each set.
            for (std::size_t i = 0; i < pairs.size(); ++i) if (contacts[i].found && !contacts[i].joined)
                for (const auto [own, other] : {std::pair{root(pairs[i].a), root(pairs[i].b)}, std::pair{root(pairs[i].b), root(pairs[i].a)}})
                    if (own != other) near[own] = std::min(near.try_emplace(own, std::numeric_limits<double>::infinity()).first->second, contacts[i].gap.distance);
            for (const auto& [key, members] : sets) near.try_emplace(key, std::numeric_limits<double>::infinity());
            std::set<std::uint32_t> held;
            double largest = -1;
            std::uint32_t main = 0;
            for (const auto& [key, members] : sets) {
                double area = 0;
                for (const auto i : members) {
                    area += units[i].shape.shape->area;
                    if (params.contains("ground") && units[i].shape.low().z <= params.at("ground").get<double>() + tolerance) held.insert(key);
                }
                if (area > largest) { largest = area; main = key; }
            }
            if (!params.contains("ground")) held.insert(main);
            std::size_t floating = 0;
            for (const auto& [key, members] : sets) {
                if (held.contains(key)) continue;
                const bool mobile = std::ranges::all_of(members, [&](auto i) { return mover[i] >= 0; });
                double reach = std::numeric_limits<double>::infinity();
                if (mobile) for (const auto i : members) reach = std::min(reach, moving[mover[i]].high);
                // A neighbour within reach was met above.
                if (mobile && near[key] <= reach) continue;
                ++floating;
                if (floating > limit) continue; // The nearest neighbour search is the slow part.
                Json entry{{"pieces", Json::array()}, {"count", members.size()}};
                auto low = units[members[0]].shape.low(), high = units[members[0]].shape.high();
                for (const auto i : members) {
                    if (entry["pieces"].size() < 16) entry["pieces"].push_back(name(units[i]));
                    low = glm::min(low, units[i].shape.low());
                    high = glm::max(high, units[i].shape.high());
                }
                entry["position"] = place((low + high) * .5);
                // Nearest neighbour outside this set, closest boxes first.
                std::vector<std::pair<double, Pair>> candidates;
                for (std::uint32_t j = 0; j < units.size(); ++j) {
                    if (root(j) == key) continue;
                    for (std::size_t k = 0; k < std::min<std::size_t>(members.size(), 64); ++k) {
                        const auto &a = units[members[k]].shape, &b = units[j].shape;
                        candidates.push_back({glm::length(glm::max(glm::dvec3(0), glm::max(a.low() - b.high(), b.low() - a.high()))), {members[k], j}});
                    }
                }
                std::ranges::sort(candidates, {}, &std::pair<double, Pair>::first);
                std::optional<ContactGap> nearest;
                std::uint32_t other = 0;
                for (const auto& [distance, pair] : candidates) {
                    if (nearest && distance >= nearest->distance) break;
                    const auto gap = contact_gap(units[pair.a].shape, units[pair.b].shape, nearest ? nearest->distance : 1e9, 0, check);
                    if (gap && (!nearest || gap->distance < nearest->distance)) { nearest = gap; other = pair.b; }
                }
                if (mobile && nearest && nearest->distance <= reach) { --floating; continue; }
                if (mobile) entry["max_clearance_m"] = reach;
                if (nearest) {
                    entry["nearest"] = name(units[other]);
                    entry["gap_m"] = nearest->distance;
                    entry["position"] = place(nearest->first);
                    entry["to"] = place(nearest->second);
                }
                if (params.contains("ground")) entry["above_ground_m"] = low.z - params.at("ground").get<double>();
                report("floating", 1, nearest ? nearest->distance : 0, std::move(entry));
            }

            auto attachments = Json::array();
            std::size_t lost = 0;
            for (const auto& item : params.value("attachments", Json::array())) {
                const auto& object = find_object(scene, item);
                if (item.contains("socket") == item.contains("position")) throw Error("Attachment", "Give either a socket or a local position");
                const auto local = item.contains("socket") ? socket_at(object, item.at("socket")).position : vector(item.at("position"));
                const auto world = glm::dvec3(object.position) + glm::dvec3(local_to_object(object, local));
                const auto target = item.value("target", std::uint64_t{});
                if (target && std::ranges::none_of(objects, [&](const Object* o) { return o->id == target; }))
                    throw Error("Attachment", "The target is not among the checked objects");
                // Within one object, an end may rest on any shell but its own.
                std::uint32_t own = UINT32_MAX;
                double nearest_own = std::numeric_limits<double>::infinity();
                for (std::uint32_t i = 0; i < units.size(); ++i) if (units[i].object->id == object.id) {
                    const auto hit = units[i].shape.shape->nearest(world - units[i].shape.offset, nearest_own);
                    if (hit && hit->distance < nearest_own) { nearest_own = hit->distance; own = i; }
                }
                Json entry{{"id", object.id}, {"object", object.name}, {"end", item.value("name", item.value("socket", ""))}, {"position", place(world)}};
                std::optional<ContactShape::Hit> best;
                std::uint32_t other = 0;
                bool within = false;
                for (std::uint32_t i = 0; i < units.size(); ++i) {
                    if (i == own || (target && units[i].object->id != target) || (!parts && units[i].object->id == object.id && units[i].copy == 0)) continue;
                    const auto p = world - units[i].shape.offset;
                    const bool enclosed = units[i].shape.shape->inside(p);
                    if (within && !enclosed) continue;
                    const auto hit = units[i].shape.shape->nearest(p, best && within == enclosed ? best->distance : 1e9);
                    if (hit && (!best || enclosed != within || hit->distance < best->distance)) { best = hit; other = i; within = enclosed; }
                }
                bool ok = false;
                if (best) {
                    entry["support"] = name(units[other]);
                    entry[within ? "depth_m" : "gap_m"] = best->distance;
                    ok = within ? !item.contains("max_depth") || best->distance <= item.at("max_depth").get<double>()
                                : best->distance <= item.value("max_gap", tolerance);
                }
                entry["ok"] = ok;
                if (!ok) { ++lost; report("attachment", 0, best ? best->distance : 1e9, entry); }
                if (attachments.size() < limit) attachments.push_back(std::move(entry));
            }

            std::set<std::uint64_t> targets, present;
            for (const auto* object : objects) present.insert(object->id);
            for (const auto* object : objects) if (object->support) targets.insert(object->support->target);
            const auto surfaces = support_surfaces(scene, targets);
            std::size_t supports = 0;
            for (const auto* object : objects) if (object->support) {
                ++supports;
                const auto surface = surfaces.find(object->support->target);
                auto entry = check_support(scene, *object, surface == surfaces.end() ? nullptr : surface->second.get(), tolerance);
                if (entry.at("ok").get<bool>()) continue;
                ++lost;
                const auto size = std::abs(entry.value("gap_m", 0.));
                report("support", 0, size, std::move(entry));
            }

            std::ranges::stable_sort(found, [](const Issue& a, const Issue& b) { return a.rank != b.rank ? a.rank < b.rank : a.size > b.size; });
            auto issues = Json::array(), counts = Json::object();
            for (auto& issue : found) {
                const auto kind = issue.entry.at("kind").get<std::string>();
                counts[kind] = counts.value(kind, 0) + 1;
                if (issues.size() < limit) issues.push_back(std::move(issue.entry));
            }
            if (floating) counts["floating"] = floating;
            Json result{{"objects", objects.size()}, {"pieces", units.size()}, {"tolerance", tolerance}, {"search", search},
                {"touching", touching}, {"overlapping", overlaps}, {"gaps", gaps}, {"floating", floating}, {"groups", sets.size()},
                {"supports", supports}, {"lost_attachments", lost}, {"ok", found.empty()}, {"issue_counts", std::move(counts)}, {"issues", std::move(issues)}, {"contacts", std::move(list)},
                {"document_stamp", scene.document_stamp}};
            if (!attachments.empty()) result["attachments"] = std::move(attachments);
            if (!moving.empty()) { result["moving"] = moving.size(); result["clearances"] = clearances; }
            const auto open = std::ranges::count_if(units, [](const Unit& u) { return !u.shape.shape->closed; });
            if (open) result["open_pieces"] = open; // Penetration needs an inside.
            return result;
        });

    change("support.set", "Attach an object to the surface of another one and remember the relation. The seat is a local point of the part, "
           "its axis points out of the support. The surface is taken nearest to position, or to the present seat. "
           "After reshaping or moving the support, call support.follow.",
        {{"id", id_schema}, {"target", id_schema}, {"position", vec_schema()}, {"seat", vec_schema()}, {"axis", vec_schema()},
         {"offset", {{"type", "number"}, {"minimum", -10000}, {"maximum", 10000}, {"description", "Seat height above the surface, negative to sink it. Default keeps the present height without position, otherwise 0."}}},
         {"align", {{"type", "boolean"}, {"description", "Turn the axis along the surface normal. Default true."}}}}, {"id", "target"},
        [](Scene& next, const Json& params) {
            auto& object = find_object(next, params);
            const auto& target = find_object(next, Json{{"id", params.at("target")}});
            if (object.id == target.id || object.decal || target.decal || object.keys)
                throw Error("Support", "Use two distinct meshes, without decal or animation track");
            for (auto up = &target; up->support;) {
                if (up->support->target == object.id) throw Error("Support", "The support already rests on this object");
                const auto below = std::ranges::find(next.objects, up->support->target, &Object::id);
                if (below == next.objects.end() || &*below == up) break;
                up = &*below;
            }
            Support s;
            s.target = target.id;
            s.seat = vector(params.value("seat", array(vec3(0))));
            const auto axis = vector(params.value("axis", array(vec3(0, 0, 1))));
            if (glm::length(axis) < 1e-6f) throw Error("Support", "Use a nonzero axis");
            s.axis = glm::normalize(axis);
            s.align = params.value("align", true);
            const auto from = params.contains("position") ? vector(params.at("position")) : object.position + local_to_object(object, s.seat);
            const MeshSurface surface(effective_mesh(target));
            const auto hit = surface.nearest(from - target.position, 1e9f);
            if (!hit) throw Error("Support", "The support has no surface");
            const auto normal = glm::normalize(hit->vertex.normal);
            s.offset = params.value("offset", params.contains("position") ? 0.f : glm::dot(from - target.position - hit->vertex.position, normal));
            s.turn = glm::normalize(glm::conjugate(object_orientation(target.rotation)) * object_orientation(object.rotation));
            place_on_support(object, target, s, *hit);
            object.support = s;
            auto result = describe(object);
            return result;
        });
    change("support.clear", "Forget the support of objects without moving them.", {{"ids", id_list}}, {"ids"},
        [](Scene& next, const Json& params) {
            for (const auto& id : params.at("ids")) find_object(next, Json{{"id", id}}).support.reset();
            return Json{{"ids", params.at("ids")}};
        });
    const auto follow = [](Scene& next, const Json& params, bool apply) {
        std::set<std::uint64_t> chosen, targets;
        for (const auto& id : params.value("ids", Json::array())) {
            const auto& object = find_object(next, Json{{"id", id}});
            if (!object.support) throw Error("Support", object.name + " has no support");
            chosen.insert(object.id);
        }
        const auto target_id = params.value("target", std::uint64_t{});
        std::vector<std::uint64_t> pending;
        for (const auto& object : next.objects)
            if (object.support && (chosen.empty() || chosen.contains(object.id)) && (!target_id || object.support->target == target_id))
                pending.push_back(object.id);
        auto moved = Json::array(), lost = Json::array();
        std::size_t unchanged = 0;
        const auto total = pending.size();
        std::map<std::uint64_t, std::unique_ptr<MeshSurface>> surfaces;
        // A part may itself support others, so settle supports before what they carry.
        while (!pending.empty()) {
            auto later = std::vector<std::uint64_t>{};
            for (const auto id : pending) {
                auto& object = find_object(next, Json{{"id", id}});
                auto s = *object.support;
                if (std::ranges::find(pending, s.target) != pending.end() && s.target != id) { later.push_back(id); continue; }
                const auto target = std::ranges::find(next.objects, s.target, &Object::id);
                Json entry{{"id", id}, {"name", object.name}, {"target", s.target}};
                if (target == next.objects.end() || effective_mesh(*target)->indices.empty()) {
                    entry["reason"] = "missing_target";
                    lost.push_back(std::move(entry));
                    continue;
                }
                auto& surface = surfaces[s.target];
                if (!surface) surface = std::make_unique<MeshSurface>(effective_mesh(*target));
                const auto frame = support_frame(object, s, *target);
                const auto reach = params.value("max_shift", support_reach(*target));
                const auto hit = support_surface(*surface, frame.anchor - target->position, frame.normal, reach);
                if (!hit) {
                    entry["reason"] = "no_surface";
                    entry["position"] = array(frame.anchor);
                    entry["max_shift"] = reach;
                    lost.push_back(std::move(entry));
                    continue;
                }
                const auto before = object;
                place_on_support(object, *target, s, *hit);
                object.support = s;
                update_pose_mesh(object);
                const auto after = support_frame(object, s, *target);
                const auto shift = glm::distance(frame.seat, after.seat);
                const auto turn = glm::degrees(2 * std::acos(std::min(1.f, std::abs(glm::dot(object_orientation(before.rotation), object_orientation(object.rotation))))));
                if (shift < 1e-6f && turn < .01f) {
                    set_object_pose(object, object_pose(before));
                    object.pose_mesh = before.pose_mesh;
                    ++unchanged;
                    continue;
                }
                entry["shift_m"] = shift;
                entry["turn_deg"] = turn;
                entry["position"] = array(after.seat);
                moved.push_back(std::move(entry));
            }
            if (later.size() == pending.size()) throw Error("Support", "Supports form a loop");
            pending = std::move(later);
        }
        return Json{{"supports", total}, {"applied", apply}, {"moved", std::move(moved)}, {"unchanged", unchanged}, {"lost", std::move(lost)}};
    };
    const Json follow_fields{{"ids", id_list}, {"target", id_schema}, {"max_shift", {{"type", "number"}, {"minimum", 1e-6}, {"maximum", 10000},
        {"description", "Farthest surface accepted along the insertion direction. Default 5% of the size of the support."}}}};
    read("support.preview", "List the parts that support.follow would move, and those whose surface is gone, without editing.",
        follow_fields, {}, [this, follow](const Json& params, const cymcp::CallContext&) {
            auto scene = snapshot();
            return follow(scene, params, false);
        });
    change("support.follow", "Put supported parts back on the present surface of their support, with the recorded depth and orientation. "
           "Parts without a surface nearby stay in place and are listed as lost.",
        follow_fields, {}, [follow](Scene& next, const Json& params) { return follow(next, params, true); });
