// SPDX-License-Identifier: GPL-3.0-or-later

void Session::register_retopology() {
    const Json stamp{{"type", "integer"}, {"minimum", 0}};
    const auto require_draft = [](const Scene& scene) -> const Retopology& {
        if (!scene.retopology) throw Error("RetopoDraft", "Start a cage on a target surface first");
        return *scene.retopology;
    };
    const auto get_target = [](const Scene& scene, std::uint64_t id) -> const Object& {
        const auto target = std::ranges::find(scene.objects, id, &Object::id);
        if (target == scene.objects.end()) throw Error("RetopoTarget", "The target surface does not exist");
        return *target;
    };
    const auto unchanged = [](const Scene& scene, const Json& args) {
        if (args.value("expected_document_stamp", scene.document_stamp) != scene.document_stamp)
            throw Error("SceneChanged", "The retopology draft changed during the edit");
    };
    auto add = [&](const char* name, const char* description, Json fields, std::vector<std::string> required,
                   bool read, auto handler) {
        if (!read) fields["expected_document_stamp"] = stamp;
        tools_.add({name, description, arguments(std::move(fields), std::move(required)), {{"type", "object"}},
                    read, std::move(handler), {}});
    };
    const auto edit = [&](const char* name, const char* description, Json fields, std::vector<std::string> required,
                          auto handler) {
        add(name, description, std::move(fields), std::move(required), false,
            [this, require_draft, get_target, unchanged, handler](const Json& args, const cymcp::CallContext& context) {
                const auto before = snapshot();
                unchanged(before, args);
                auto draft = std::make_shared<Retopology>(require_draft(before));
                const auto& target = get_target(before, draft->target);
                auto result = handler(*draft, target, args, context);
                context.cancellation.check();
                std::lock_guard lock(mutex_);
                if (before.document_stamp != scene_.document_stamp)
                    throw Error("SceneChanged", "The target or cage changed during retopology");
                auto next = scene_;
                next.retopology = std::move(draft);
                commit(std::move(next));
                return result;
            });
    };
    const auto index = [](const Retopology& draft, const Json& value) {
        const auto id = value.get<std::uint32_t>();
        if (id >= draft.points.size()) throw Error("RetopoPoint", "The cage point does not exist");
        return id;
    };
    const auto projected = [](const MeshSurface& surface, const Json& args) {
        if (args.contains("position")) {
            if (args.contains("origin") || args.contains("direction"))
                throw Error("RetopoProjection", "Provide a local point or a ray");
            const auto hit = surface.nearest(vector(args.at("position")), args.value("max_distance", 100.f));
            if (hit) return *hit;
        } else if (args.contains("origin") && args.contains("direction")) {
            const auto hit = surface.ray(vector(args.at("origin"), -4000000, 4000000), vector(args.at("direction")));
            if (hit && hit->distance <= args.value("max_distance", 4000000.f)) return *hit;
        } else throw Error("RetopoProjection", "Provide a local point or a complete ray");
        throw Error("RetopoMiss", "The projection did not touch the target surface");
    };
    const Json projection{{"position", vec_schema()}, {"origin", vec_schema(-4000000, 4000000)},
                          {"direction", vec_schema()}, {"max_distance", numeric(.000001f, 4000000.f)}};
    const Json face_schema{{"type", "array"}, {"minItems", 3}, {"maxItems", 4}, {"items", cage_index_schema}};
    const Json selection{{"type", "array"}, {"maxItems", retopo_limit}, {"items", cage_index_schema}};
    add("retopo.inspect", "Read the active retopology cage, optionally including all points and polygon faces.",
        {{"geometry", {{"type", "boolean"}}}}, {}, true, [this](const Json& args, const auto&) {
            const auto scene = snapshot();
            if (!scene.retopology) return Json{{"active", false}};
            auto result = describe_retopology(*scene.retopology, args.value("geometry", false));
            result["active"] = true;
            return result;
        });
    add("retopo.start", "Start an editable polygon cage on a target. Optionally resume from an existing mesh.",
        {{"target", id_schema}, {"name", cage_name_schema}, {"offset", cage_offset_schema}, {"cage", id_schema}}, {"target"},
        false, [this, get_target, unchanged](const Json& args, const cymcp::CallContext& context) {
            const auto before = snapshot();
            unchanged(before, args);
            if (before.retopology) throw Error("RetopoDraft", "Finish or discard the active cage before starting another");
            const auto& target = get_target(before, args.at("target").get<std::uint64_t>());
            auto draft = std::make_shared<Retopology>();
            draft->target = target.id;
            draft->name = args.value("name", std::string("Retopology"));
            draft->offset = args.value("offset", .002f);
            if (args.contains("cage")) {
                const auto& cage = get_target(before, args.at("cage").get<std::uint64_t>());
                if (cage.id == target.id) throw Error("RetopoTarget", "Select a separate cage and target");
                if (cage.mesh->vertices.size() > retopo_limit) throw Error("RetopoLimit", "The cage has too many points");
                const auto surface = surface_for(target);
                for (const auto& point : cage.mesh->vertices) {
                    context.cancellation.check();
                    const auto local = object_to_local(target, cage.position + local_to_object(cage, point.position) - target.position);
                    const auto hit = surface->nearest(local, 10000.f);
                    if (!hit) throw Error("RetopoMiss", "Could not align the existing cage to the target");
                    draft->points.push_back(hit->vertex);
                }
                const auto faces = mesh_faces(*cage.mesh);
                append_retopology_faces(*draft, faces);
            }
            auto result = describe_retopology(*draft, false);
            std::lock_guard lock(mutex_);
            if (before.document_stamp != scene_.document_stamp) throw Error("SceneChanged", "The target changed during cage setup");
            auto next = scene_;
            next.retopology = std::move(draft);
            next.selected = target.id;
            commit(std::move(next));
            return result;
        });
    auto with_target = projection;
    with_target["target"] = id_schema;
    add("retopo.project", "Project a local point or ray onto an evaluated target mesh using its spatial index.",
        std::move(with_target), {"target"}, true,
        [this, get_target, projected](const Json& args, const auto&) {
            const auto scene = snapshot();
            const auto& target = get_target(scene, args.at("target").get<std::uint64_t>());
            const auto hit = projected(*surface_for(target), args);
            auto result = describe_cage_point(hit.vertex);
            result["triangle"] = hit.triangle;
            result["distance"] = hit.distance;
            return result;
        });
    edit("retopo.point_add", "Snap and append a cage point to the target surface.",
        projection, {}, [this, projected](Retopology& draft, const Object& target, const Json& args, const auto&) {
            if (draft.points.size() >= retopo_limit) throw Error("RetopoLimit", "Too many cage points");
            const auto point = projected(*surface_for(target), args).vertex;
            auto result = describe_cage_point(point);
            result["point"] = draft.points.size();
            draft.points.push_back(point);
            return result;
        });
    auto point_move = projection;
    point_move["point"] = cage_index_schema;
    edit("retopo.point_move", "Move a cage point along the target and keep its polygon connections.",
        std::move(point_move), {"point"}, [this, index, projected](Retopology& draft, const Object& target, const Json& args, const auto&) {
            const auto vertex = index(draft, args.at("point"));
            draft.points[vertex] = projected(*surface_for(target), args).vertex;
            check_retopology(draft);
            return describe_cage_point(draft.points[vertex]);
        });
    edit("retopo.point_remove", "Remove a point and its incident faces.",
        {{"point", cage_index_schema}}, {"point"}, [index](Retopology& draft, const Object&, const Json& args, const auto&) {
            const auto point = index(draft, args.at("point"));
            std::erase_if(draft.faces, [point](const MeshFace& face) {
                return std::find(face.vertices.begin(), face.vertices.begin() + face.size, point) != face.vertices.begin() + face.size;
            });
            for (auto& face : draft.faces) for (unsigned i = 0; i < face.size; ++i)
                if (face.vertices[i] > point) --face.vertices[i];
            draft.points.erase(draft.points.begin() + point);
            return describe_retopology(draft, false);
        });
    edit("retopo.point_merge", "Weld a cage point to another point and repair the incident polygons.",
        {{"from", cage_index_schema}, {"to", cage_index_schema}}, {"from", "to"},
        [index](Retopology& draft, const Object&, const Json& args, const auto&) {
            const auto from = index(draft, args.at("from"));
            const auto to = index(draft, args.at("to"));
            if (from == to) throw Error("RetopoPoint", "Choose two different cage points");
            for (auto& face : draft.faces) {
                MeshFace merged{{}, 0};
                for (unsigned i = 0; i < face.size; ++i) {
                    auto candidate = face.vertices[i] == from ? to : face.vertices[i];
                    if (candidate > from) --candidate;
                    const auto end = merged.vertices.begin() + merged.size;
                    if (std::find(merged.vertices.begin(), end, candidate) == end) merged.vertices[merged.size++] = candidate;
                }
                face = merged;
            }
            std::erase_if(draft.faces, [](const MeshFace& face) { return face.size < 3; });
            draft.points.erase(draft.points.begin() + from);
            check_retopology(draft);
            auto result = describe_retopology(draft, false);
            result["point"] = to - (to > from ? 1u : 0u);
            return result;
        });
    edit("retopo.face_add", "Make a triangle or quad from existing perimeter-ordered cage points.",
        {{"points", face_schema}}, {"points"}, [](Retopology& draft, const Object&, const Json& args, const auto&) {
            const auto face = cage_face(args.at("points"));
            const auto id = draft.faces.size();
            append_retopology_faces(draft, std::span(&face, 1));
            return Json{{"face", id}, {"quads", std::ranges::count(draft.faces, 4, &MeshFace::size)}};
        });
    edit("retopo.face_remove", "Remove a face and retain its points for reuse.",
        {{"face", cage_index_schema}}, {"face"}, [](Retopology& draft, const Object&, const Json& args, const auto&) {
            const auto face = args.at("face").get<std::size_t>();
            if (face >= draft.faces.size()) throw Error("RetopoFace", "The cage face does not exist");
            draft.faces.erase(draft.faces.begin() + static_cast<std::ptrdiff_t>(face));
            return describe_retopology(draft, false);
        });
    const Json resolution{{"type", "integer"}, {"minimum", 1}, {"maximum", 64}};
    const Json four{{"type", "array"}, {"minItems", 4}, {"maxItems", 4}, {"items", cage_index_schema}};
    edit("retopo.grid_patch", "Build a subdivided quad patch projected to the target through four cage points.",
        {{"corners", four}, {"columns", resolution}, {"rows", resolution}}, {"corners", "columns", "rows"},
        [this, index](Retopology& draft, const Object& target, const Json& args, const cymcp::CallContext& context) {
            const auto& corners = args.at("corners");
            const std::array points{index(draft, corners[0]), index(draft, corners[1]), index(draft, corners[2]), index(draft, corners[3])};
            auto distinct = points;
            std::ranges::sort(distinct);
            if (std::ranges::adjacent_find(distinct) != distinct.end())
                throw Error("RetopoFace", "Choose four different cage points");
            const auto cols = args.at("columns").get<std::uint32_t>();
            const auto rows = args.at("rows").get<std::uint32_t>();
            for (const auto& face : draft.faces) for (unsigned i = 0; i < face.size; ++i) {
                const auto a = face.vertices[i], b = face.vertices[(i + 1) % face.size];
                for (unsigned side = 0; side < 4; ++side) {
                    const auto c = points[side], d = points[(side + 1) % 4];
                    if (((a == c && b == d) || (a == d && b == c)) && (side % 2 == 0 ? cols : rows) > 1)
                        throw Error("RetopoEdge", "Grid subdivisions must agree with existing boundary edges");
                }
            }
            const auto count = (cols + 1) * (rows + 1);
            if (draft.points.size() + count - 4 > retopo_limit || draft.faces.size() + cols * rows > retopo_limit)
                throw Error("RetopoLimit", "The patch exceeds the cage limit");
            std::vector<std::uint32_t> grid;
            grid.reserve(count);
            const auto surface = surface_for(target);
            const std::array positions{draft.points[points[0]].position, draft.points[points[1]].position,
                                       draft.points[points[2]].position, draft.points[points[3]].position};
            for (std::uint32_t y = 0; y <= rows; ++y) {
                context.cancellation.check();
                for (std::uint32_t x = 0; x <= cols; ++x) {
                    if (y == 0 && x == 0) { grid.push_back(points[0]); continue; }
                    if (y == 0 && x == cols) { grid.push_back(points[1]); continue; }
                    if (y == rows && x == cols) { grid.push_back(points[2]); continue; }
                    if (y == rows && x == 0) { grid.push_back(points[3]); continue; }
                    const float u = static_cast<float>(x) / static_cast<float>(cols);
                    const float v = static_cast<float>(y) / static_cast<float>(rows);
                    const auto position = glm::mix(glm::mix(positions[0], positions[1], u), glm::mix(positions[3], positions[2], u), v);
                    const auto hit = surface->nearest(position, 10000.f);
                    if (!hit) throw Error("RetopoMiss", "The patch could not be projected to the target");
                    grid.push_back(static_cast<std::uint32_t>(draft.points.size()));
                    draft.points.push_back(hit->vertex);
                }
            }
            std::vector<MeshFace> faces;
            faces.reserve(cols * rows);
            for (std::uint32_t y = 0; y < rows; ++y) for (std::uint32_t x = 0; x < cols; ++x) {
                const auto a = y * (cols + 1) + x, b = a + cols + 1;
                faces.push_back({{grid[a], grid[a + 1], grid[b + 1], grid[b]}, 4});
            }
            append_retopology_faces(draft, faces);
            return describe_retopology(draft, false);
        });
    edit("retopo.relax", "Smooth the cage on the surface, optionally preserving boundaries and restricting to selected points.",
        {{"points", selection}, {"iterations", {{"type", "integer"}, {"minimum", 1}, {"maximum", 24}}},
         {"factor", numeric(0, 1)}, {"keep_boundary", {{"type", "boolean"}}}}, {},
        [this, index](Retopology& draft, const Object& target, const Json& args, const cymcp::CallContext& context) {
            std::vector<std::uint32_t> points;
            if (args.contains("points"))
                for (const auto& item : args.at("points")) points.push_back(index(draft, item));
            relax_retopology(draft, *surface_for(target), points, args.value("iterations", 1u),
                args.value("factor", .5f), args.value("keep_boundary", true), context.cancellation);
            return describe_retopology(draft, false);
        });
    edit("retopo.reproject", "Resnap the cage after the reference surface changes.",
        {{"max_distance", numeric(.000001f, 10000.f)}}, {},
        [this](Retopology& draft, const Object& target, const Json& args, const cymcp::CallContext& context) {
            const auto surface = surface_for(target);
            const auto limit = args.value("max_distance", .5f);
            for (auto& point : draft.points) {
                context.cancellation.check();
                const auto hit = surface->nearest(point.position, limit);
                if (!hit) throw Error("RetopoMiss", "A cage point is outside the reprojection distance");
                point = hit->vertex;
            }
            check_retopology(draft);
            return describe_retopology(draft, false);
        });
    edit("retopo.configure", "Set the cage name and its surface offset in local metres.",
        {{"name", cage_name_schema}, {"offset", cage_offset_schema}}, {},
        [](Retopology& draft, const Object&, const Json& args, const auto&) {
            draft.name = args.value("name", draft.name);
            draft.offset = args.value("offset", draft.offset);
            return describe_retopology(draft, false);
        });
    add("retopo.discard", "Discard the active retopology draft as an undoable edit.",
        empty, {}, false, [this, unchanged](const Json& args, const auto&) {
            std::lock_guard lock(mutex_);
            unchanged(scene_, args);
            if (!scene_.retopology) return Json{{"discarded", false}};
            auto next = scene_;
            next.retopology.reset();
            commit(std::move(next));
            return Json{{"discarded", true}};
        });
    const auto publish = [this](Scene& next, const Object& target, std::shared_ptr<const Mesh> mesh,
                                std::string name, bool hide_target) {
        if (next.objects.size() >= max_objects) throw Error("SceneLimit", "Object limit reached");
        Object result;
        result.id = next_id_++;
        result.name = std::move(name);
        result.group = target.group;
        result.source = "mesh";
        result.mesh = std::move(mesh);
        result.material.color = {0.24f, .56f, .66f};
        set_object_pose(result, object_pose(target));
        if (hide_target) std::ranges::find(next.objects, target.id, &Object::id)->visible = false;
        next.selected = result.id;
        next.objects.push_back(std::move(result));
        return describe(next.objects.back());
    };
    add("retopo.finish", "Create a separate editable mesh with the cage's quad topology and UVs.",
        {{"hide_target", {{"type", "boolean"}}}}, {}, false,
        [this, require_draft, get_target, unchanged, publish](const Json& args, const cymcp::CallContext& context) {
            const auto before = snapshot();
            unchanged(before, args);
            const auto& draft = require_draft(before);
            const auto& target = get_target(before, draft.target);
            auto mesh = std::make_shared<Mesh>(retopology_mesh(draft));
            context.cancellation.check();
            std::lock_guard lock(mutex_);
            if (before.document_stamp != scene_.document_stamp) throw Error("SceneChanged", "The cage changed before publishing");
            auto next = scene_;
            auto result = publish(next, target, std::move(mesh), draft.name, args.value("hide_target", false));
            next.retopology.reset();
            commit(std::move(next));
            return result;
        });
    add("retopo.auto", "Create a separate quad-based mesh using Blender QuadriFlow.",
        {{"target", id_schema}, {"name", cage_name_schema},
         {"faces", {{"type", "integer"}, {"minimum", 16}, {"maximum", 250000}}},
         {"preserve_sharp", {{"type", "boolean"}}}, {"preserve_boundary", {{"type", "boolean"}}},
         {"symmetry", {{"type", "boolean"}}}, {"hide_target", {{"type", "boolean"}}}}, {"target"}, false,
        [this, get_target, unchanged, publish](const Json& args, const cymcp::CallContext& context) {
            const auto before = snapshot();
            unchanged(before, args);
            const auto& target = get_target(before, args.at("target").get<std::uint64_t>());
            const auto blender = blender_executable();
            if (blender.empty()) throw Error("BlenderNotFound", "Blender is needed for QuadriFlow");
            auto request = args;
            request["action"] = "retopology";
            request["mesh"] = mesh_json(*modified_mesh(target));
            auto mesh = read_mesh(run_worker(resources_, "blender_tools.py", request, context, blender));
            context.cancellation.check();
            std::lock_guard lock(mutex_);
            if (before.document_stamp != scene_.document_stamp) throw Error("SceneChanged", "The target changed during QuadriFlow");
            auto next = scene_;
            auto result = publish(next, target, std::move(mesh), args.value("name", std::string("QuadriFlow")),
                                  args.value("hide_target", false));
            commit(std::move(next));
            return result;
        });
}
