// SPDX-License-Identifier: GPL-3.0-or-later

// Seen from the camera of a photo when one is shown. The rectangle has the given aspect.
std::optional<PhotoFrame> photo_frame(const Scene& scene, const ViewportState& view, float aspect) {
    if (!view.photo.object) return {};
    const auto object = std::ranges::find(scene.objects, view.photo.object, &Object::id);
    if (object == scene.objects.end() || !object->photos) return {};
    const auto& set = *object->photos;
    const auto photo = std::ranges::find(set.views, view.photo.view, &PhotoView::name);
    if (photo == set.views.end() || !photo->solved) return {};
    const double width = photo->size.x, height = photo->size.y;
    // The whole photo fits, then the zoom enlarges it around a chosen place.
    const double tall = std::max(height, width / aspect) / view.photo.zoom, wide = tall * aspect;
    const double x = view.photo.centre.x * width, y = view.photo.centre.y * height;
    PhotoFrame frame{&*photo, {x - wide / 2, y - tall / 2, x + wide / 2, y + tall / 2}, {}, {}};
    glm::mat4 place = glm::mat4_cast(object_orientation(object->rotation));
    for (int i = 0; i < 3; ++i) place[i] *= object->scale[i];
    place[3] = glm::vec4(object->position, 1);
    frame.clip = photo_clip(set, photo->camera, frame.window) * glm::inverse(place);
    frame.eye = vec3(place * glm::vec4(photo_eye(set, photo->camera), 1));
    return frame;
}

void Session::register_photo() {
    const auto add = [&](const char* name, const char* description, Json fields, std::vector<std::string> required,
                         bool read_only, auto handler) {
        fields["id"] = id_schema;
        required.push_back("id");
        tools_.add({name, description, arguments(std::move(fields), std::move(required)), {{"type","object"}},
                    read_only, std::move(handler), {}});
    };
    const auto edit = [&](const char* name, const char* description, Json fields, std::vector<std::string> required, auto handler) {
        add(name, description, std::move(fields), std::move(required), false,
            [this, handler](const Json& p, const cymcp::CallContext& context) {
                auto next = snapshot();
                auto& obj = find_object(next, p);
                if (obj.instance_of || obj.decal) throw Error("Photo", "Photos belong to an independent mesh");
                auto set = obj.photos ? *obj.photos : PhotoSet{};
                auto result = handler(obj, set, p, context);
                obj.photos = set.views.empty() ? nullptr : std::make_shared<const PhotoSet>(std::move(set));
                result["id"] = obj.id;
                context.cancellation.check();
                std::lock_guard lock(mutex_);
                if (scene_.revision != next.revision) throw Error("SceneChanged", "Repeat the edit on the current scene");
                commit(std::move(next));
                return result;
            });
    };
    const Json flag{{"type","boolean"}};
    const Json centimetres = vec_schema(-1e7f, 1e7f);
    const Json names{{"type","array"},{"minItems",1},{"maxItems",max_photo_marks},{"items",photo_name_schema}};
    const Json frame_fields{
        {"origin", centimetres}, {"pivot", centimetres},
        {"front", {{"enum",{"-y","+y"}},{"description","Direction the face looks at in local space, default -y. X stays the left of the subject, so choose +y for raw Unreal points."}}}};
    const auto place = [](PhotoSet& set, const Json& p) {
        const auto before = std::tuple(set.origin, set.pivot, set.front_y);
        if (p.contains("origin")) set.origin = glm::dvec3(vector(p.at("origin"), -1e7f, 1e7f));
        if (p.contains("pivot")) set.pivot = glm::dvec3(vector(p.at("pivot"), -1e7f, 1e7f));
        if (p.contains("front")) set.front_y = p.at("front") == "+y";
        // Every camera was found in the previous frame.
        if (before != std::tuple(set.origin, set.pivot, set.front_y)) for (auto& view : set.views) view.solved = false;
    };
    auto fields = frame_fields;
    fields["path"] = path_schema;
    fields["name"] = photo_name_schema;
    fields["distance"] = numeric(1, 1000000);
    fields["pose"] = {{"enum",{"front","three_quarter","profile"}},{"description","Expected turn of the head: 0, -0.60 or -1.518 radian. Pass yaw for the other side."}};
    fields["yaw"] = numeric(-6.3f, 6.3f);
    fields["yaw_tolerance"] = numeric(.0001f, 10);
    edit("view.photo.load", "Add a reference photo to a model, or replace the one of the same name. Distance is the expected one in cm, 167 by default. "
        "Then place landmarks with view.photo.mark and run view.photo.solve.", fields, {"path","name"},
        [place](Object&, PhotoSet& set, const Json& p, const cymcp::CallContext&) {
            const auto path = std::filesystem::absolute(path_of(p.at("path")));
            const auto size = image_size(path);
            place(set, p);
            const auto name = p.at("name").get<std::string>();
            auto it = std::ranges::find(set.views, name, &PhotoView::name);
            if (it == set.views.end()) {
                if (set.views.size() == max_photo_views) throw Error("Photo", "Too many photos on one model");
                set.views.push_back({name});
                it = std::prev(set.views.end());
            } else if (it->size != glm::ivec2(size[0], size[1])) it->solved = false;
            it->image = cymcp::path_utf8(path);
            it->size = {size[0], size[1]};
            it->expected_distance = p.value("distance", it->expected_distance);
            if (p.contains("pose")) {
                struct Pose { const char* name; double yaw, tolerance; };
                static constexpr std::array<Pose, 3> poses{{{"front",0,.06},{"three_quarter",-.6,.1},{"profile",-1.518,.012}}};
                const auto pose = std::ranges::find_if(poses, [&](const Pose& item) { return p.at("pose") == item.name; });
                it->expected_yaw = pose->yaw;
                it->yaw_tolerance = pose->tolerance;
            }
            if (p.contains("yaw")) it->expected_yaw = p.at("yaw").get<double>();
            it->yaw_tolerance = p.value("yaw_tolerance", it->yaw_tolerance);
            return Json{{"view",name},{"size_px",size},{"solved",it->solved}};
        });
    const Json vertex{{"type","integer"},{"minimum",0},{"maximum",mesh_vertex_limit - 1}};
    const Json mark_fields{{"name",photo_name_schema},{"px",pixel_schema},{"vertex",vertex},{"position",vec_schema()},
        {"vertices",{{"type","array"},{"minItems",3},{"maxItems",3},{"items",vertex}}},{"weights",vec_schema(-.001f,1.001f)},
        {"weight",numeric(0,100)},{"remove",flag}};
    fields = mark_fields;
    fields["view"] = photo_name_schema;
    fields["marks"] = {{"type","array"},{"minItems",1},{"maxItems",max_photo_marks},
        {"items",{{"type","object"},{"properties",mark_fields},{"required",{"name"}},{"additionalProperties",false}}}};
    edit("view.photo.mark", "Place, move or remove landmarks: a pixel of the photo and the same point of the model, as a vertex, a triangle with weights, "
        "or a local position in metres put on the nearest surface. The model point may be left out when another photo has the same landmark.",
        fields, {"view"}, [this](Object& obj, PhotoSet& set, const Json& p, const cymcp::CallContext&) {
            auto& view = set.views[photo_index(set, p.at("view").get<std::string>())];
            const auto& mesh = morphed_mesh(obj);
            std::shared_ptr<const MeshSurface> surface;
            const auto place = [&](const Json& item) {
                const auto name = item.at("name").get<std::string>();
                auto it = std::ranges::find(view.landmarks, name, &PhotoLandmark::name);
                if (item.value("remove",false)) {
                    if (it == view.landmarks.end()) throw Error("Photo", "Unknown landmark: " + name);
                    view.landmarks.erase(it);
                    return;
                }
                const bool fresh = it == view.landmarks.end();
                PhotoLandmark mark = fresh ? PhotoLandmark{name} : *it;
                const auto known = [&](const Json& index) {
                    if (index.get<std::uint64_t>() >= mesh->vertices.size()) throw Error("Photo", "Vertex out of range");
                    return index.get<std::uint32_t>();
                };
                if (item.contains("vertex")) mark.point = {{known(item.at("vertex")),known(item.at("vertex")),known(item.at("vertex"))},{1,0,0}};
                else if (item.contains("vertices")) {
                    const auto weights = vector(item.at("weights"), -.001f, 1.001f);
                    if (std::abs(weights.x + weights.y + weights.z - 1) > .001f) throw Error("Photo", "Weights add up to one");
                    for (int k = 0; k < 3; ++k) mark.point.vertices[k] = known(item.at("vertices")[k]);
                    mark.point.weights = weights;
                } else if (item.contains("position")) {
                    if (!surface) {
                        surface = surface_for(obj);
                        if (surface->mesh() != mesh) surface = std::make_shared<MeshSurface>(mesh);
                    }
                    const auto hit = surface->nearest(vector(item.at("position")), std::numeric_limits<float>::infinity());
                    if (!hit) throw Error("Photo", "This model has no surface");
                    const auto* t = mesh->indices.data() + 3 * std::size_t(hit->triangle);
                    mark.point = {{t[0],t[1],t[2]},hit->weights};
                } else if (fresh) {
                    const PhotoLandmark* same = nullptr;
                    for (const auto& other : set.views) for (const auto& candidate : other.landmarks) if (candidate.name == name) same = &candidate;
                    if (!same) throw Error("Photo", name + " needs a point of the model: vertex, vertices with weights, or position");
                    mark.point = same->point;
                }
                if (item.contains("px")) mark.pixel = read_pixel(item.at("px"));
                else if (fresh) throw Error("Photo", name + " needs a pixel of the photo");
                mark.weight = item.value("weight", mark.weight);
                if (!fresh) *it = std::move(mark);
                else {
                    if (view.landmarks.size() == max_photo_marks) throw Error("Photo", "Too many landmarks");
                    // The order of the files, so a saved document reads back the same.
                    const auto at = std::ranges::lower_bound(view.landmarks, name, {}, &PhotoLandmark::name);
                    view.landmarks.insert(at, std::move(mark));
                }
            };
            if (p.contains("marks")) for (const auto& item : p.at("marks")) place(item);
            else {
                if (!p.contains("name")) throw Error("Photo", "Give a landmark name, or a list of marks");
                place(p);
            }
            return describe_photo(set, view, *mesh);
        });
    edit("view.photo.contour", "Trace the edge of the skin on a photo, or remove it. Outside tells which side of the line is not the subject: left, right, up, down, or a direction. "
        "Inside_px gives a pixel of the subject instead, for a line that goes around it. Thickness_mm is hair or cloth between the skin and the line. "
        "Zone limits the model to the part whose edge was traced, such as the head without the neck for a jaw.",
        {{"view",photo_name_schema},{"name",photo_name_schema},{"px",{{"type","array"},{"minItems",2},{"maxItems",max_contour_points},{"items",pixel_schema}}},
         {"outside",{{"anyOf",{Json{{"enum",{"left","right","up","down"}}},pixel_schema}}}},{"inside_px",pixel_schema},
         {"thickness_mm",numeric(-100,100)},{"zone",{{"type","string"},{"maxLength",128}}},{"remove",flag}}, {"view","name"},
        [](Object& obj, PhotoSet& set, const Json& p, const cymcp::CallContext&) {
            auto& view = set.views[photo_index(set, p.at("view").get<std::string>())];
            const auto name = p.at("name").get<std::string>();
            auto it = std::ranges::find(view.contours, name, &PhotoContour::name);
            if (p.value("remove",false)) {
                if (it == view.contours.end()) throw Error("Photo", "Unknown contour: " + name);
                view.contours.erase(it);
                return Json{{"removed",name}};
            }
            PhotoContour contour = it == view.contours.end() ? PhotoContour{name} : *it;
            if (p.contains("px")) {
                contour.points.clear();
                for (const auto& point : p.at("px")) contour.points.push_back(read_pixel(point));
            }
            if (contour.points.empty()) throw Error("Photo", "Give the pixels of the contour");
            if (p.contains("inside_px")) {
                contour.from_inside = true;
                contour.outside = read_pixel(p.at("inside_px"));
            } else if (p.contains("outside")) {
                contour.from_inside = false;
                const auto& side = p.at("outside");
                contour.outside = side == "left" ? glm::dvec2(-1,0) : side == "right" ? glm::dvec2(1,0) : side == "up" ? glm::dvec2(0,-1) :
                    side == "down" ? glm::dvec2(0,1) : read_pixel(side);
            } else if (it == view.contours.end()) throw Error("Photo", "Give outside or inside_px");
            contour.thickness = p.value("thickness_mm", contour.thickness);
            contour.zone = p.value("zone", contour.zone);
            if (!contour.zone.empty()) find_zone(obj, contour.zone);
            const auto points = contour.points.size();
            if (it != view.contours.end()) *it = std::move(contour);
            else {
                if (view.contours.size() == max_photo_marks) throw Error("Photo", "Too many contours");
                view.contours.push_back(std::move(contour));
            }
            return Json{{"view",view.name},{"name",name},{"points",points}};
        });
    fields = frame_fields;
    fields["views"] = names;
    fields["identity"] = {{"type","array"},{"minItems",1},{"maxItems",256},{"items",morph_name_schema}};
    fields["pull"] = numeric(1e-6f, 1e6f);
    edit("view.photo.solve", "Find the camera of each photo from its landmarks, at least four and better twenty. Returns the error of each one in millimetres; "
        "above 6 mm it is misplaced. Identity lists FaceIdentity morphs whose weights are searched together with the cameras, for a face still far from the photo. "
        "Pull keeps those weights near zero, 0.6 by default.", fields, {},
        [place](Object& obj, PhotoSet& set, const Json& p, const cymcp::CallContext& context) {
            if (set.views.empty()) throw Error("Photo", "Add a photo first with view.photo.load");
            place(set, p);
            std::vector<std::size_t> chosen;
            if (p.contains("views")) for (const auto& name : p.at("views")) {
                const auto index = photo_index(set, name.get<std::string>());
                if (std::ranges::find(chosen, index) == chosen.end()) chosen.push_back(index);
            } else for (std::size_t i = 0; i < set.views.size(); ++i) if (set.views[i].landmarks.size() >= 4) chosen.push_back(i);
            if (chosen.empty()) throw Error("Photo", "Place at least four landmarks on a photo");
            std::vector<std::size_t> shapes;
            for (const auto& name : p.value("identity", std::vector<std::string>{})) {
                const auto it = std::ranges::find(obj.morphs, name, &MorphTarget::name);
                if (it == obj.morphs.end() || it->category != "FaceIdentity") throw Error("Morph", name + " is not a FaceIdentity target");
                shapes.push_back(static_cast<std::size_t>(it - obj.morphs.begin()));
                it->weight = 0;
            }
            std::vector<const MorphTarget*> identity;
            for (const auto i : shapes) identity.push_back(&obj.morphs[i]);
            const auto start = shapes.empty() ? morphed_mesh(obj) : std::make_shared<const Mesh>(apply_morphs(*obj.mesh, obj.morphs));
            const auto weights = solve_photos(set, chosen, *start, identity, p.value("pull",.6), context.cancellation);
            Json result{{"views",Json::array()}};
            for (std::size_t i = 0; i < shapes.size(); ++i) {
                obj.morphs[shapes[i]].weight = static_cast<float>(weights[i]);
                result["identity"][obj.morphs[shapes[i]].name] = weights[i];
            }
            const auto solved = shapes.empty() ? start : std::make_shared<const Mesh>(apply_morphs(*obj.mesh, obj.morphs));
            for (const auto i : chosen) result["views"].push_back(describe_photo(set, set.views[i], *solved));
            return result;
        });
    add("view.photo.list", "Photos of a model with their cameras, contours and landmark errors in millimetres.", {}, {}, true,
        [this](const Json& p, const cymcp::CallContext&) {
            const auto scene = snapshot();
            const auto& obj = find_object(scene, p);
            auto result = describe_photos(obj.photos ? *obj.photos : PhotoSet{}, *morphed_mesh(obj));
            result["id"] = obj.id;
            return result;
        });
    edit("view.photo.remove", "Remove a photo with its landmarks and contours. The picture file stays.", {{"view",photo_name_schema}}, {"view"},
        [](Object&, PhotoSet& set, const Json& p, const cymcp::CallContext&) {
            const auto index = photo_index(set, p.at("view").get<std::string>());
            set.views.erase(set.views.begin() + std::ptrdiff_t(index));
            return Json{{"removed",p.at("view")}};
        });
    add("view.photo.show", "Look through the camera of a calibrated photo, with the photo over the model. Without a view, return to the free camera. "
        "Opacity is that of the photo in overlay mode. Zoom enlarges around centre, from 0 to 1 across the photo.",
        {{"view",photo_name_schema},{"mode",photo_modes},{"opacity",numeric(0,1)},{"zoom",numeric(1,64)},{"centre",pixel_schema}}, {}, false,
        [this](const Json& p, const cymcp::CallContext&) {
            std::lock_guard lock(mutex_);
            const auto& obj = find_object(scene_, p);
            Json photo = nullptr;
            if (p.contains("view")) {
                const auto& set = photos_of(obj);
                if (!set.views[photo_index(set, p.at("view").get<std::string>())].solved) throw Error("Photo", "Run view.photo.solve first");
                photo = p;
            }
            viewport_ = apply_view(viewport_, {{"photo",photo}});
            return Json{{"id",obj.id},{"photo",describe_view(viewport_).value("photo",Json(nullptr))}};
        });
    add("view.photo.save", "Write the photos of a model, their cameras, landmarks and contours to a meshshade.photo_views.v1 JSON file in cm. "
        "Pictures stay where they are and are named relative to the file.", {{"path",path_schema},{"replace",flag}}, {"path"}, false,
        [this](const Json& p, const cymcp::CallContext&) {
            const auto scene = snapshot();
            const auto& obj = find_object(scene, p);
            const auto path = std::filesystem::absolute(path_of(p.at("path")));
            if (!p.value("replace",false) && std::filesystem::exists(path)) throw Error("Photo", "Choose a new file, or pass replace=true");
            auto data = describe_photos(photos_of(obj));
            for (auto& view : data.at("views")) relative_to(view.at("image"), path.parent_path());
            write_json(path, data, max_scene_bytes);
            return Json{{"id",obj.id},{"path",cymcp::path_utf8(path)},{"views",data.at("views").size()}};
        });
    edit("view.photo.open", "Read a meshshade.photo_views.v1 file onto a model with the same vertex order. It replaces the photos the model has. "
        "In a file without front, the model looks towards +Y.", {{"path",path_schema},{"front",frame_fields.at("front")}}, {"path"},
        [](Object& obj, PhotoSet& set, const Json& p, const cymcp::CallContext&) {
            const auto path = std::filesystem::absolute(path_of(p.at("path")));
            auto data = read_json(path, max_scene_bytes);
            if (p.contains("front")) data["front"] = p.at("front");
            set = read_photos(data, obj.mesh->vertices.size());
            auto missing = Json::array();
            for (auto& view : set.views) {
                const auto image = path_of(view.image);
                if (image.is_relative()) view.image = cymcp::path_utf8((path.parent_path() / image).lexically_normal());
                std::error_code ec;
                if (!std::filesystem::is_regular_file(path_of(view.image), ec)) missing.push_back(view.image);
            }
            auto result = describe_photos(set, *morphed_mesh(obj));
            if (!missing.empty()) result["missing_images"] = std::move(missing);
            return result;
        });
    const Json pictures{{"path",path_schema},{"include_image",include_image}};
    fields = pictures;
    fields["views"] = names;
    fields["contours"] = names;
    fields["zone"] = morph_name_schema;
    fields["reach_mm"] = numeric(1, 200);
    fields["spacing_mm"] = numeric(.05f, 50);
    fields["size"] = {{"type","integer"},{"minimum",128},{"maximum",2048}};
    add("mesh.photo.measure", "Gap in millimetres between the contours traced on the photos and the edge of the model. Positive is too wide. "
        "Nothing is changed. The picture shows each contour, green on the skin, red where the model is too wide and blue where it is too narrow.",
        fields, {}, true, [this](const Json& p, const cymcp::CallContext& context) {
            const auto scene = snapshot();
            const auto& obj = find_object(scene, p);
            const auto& set = photos_of(obj);
            const auto& mesh = morphed_mesh(obj);
            const ContourOptions options{p.value("reach_mm",16.), p.value("spacing_mm",1.)};
            const auto wanted = p.value("contours", std::vector<std::string>{});
            std::set<std::string> found;
            Json result{{"id",obj.id},{"document_stamp",scene.document_stamp},{"views",Json::array()}};
            std::vector<Pixels> cells;
            std::vector<std::string_view> labels;
            const int side = p.value("size",768);
            for (const auto index : solved_photos(set, p)) {
                const auto& view = set.views[index];
                const PhotoProjection projection(set, view.camera);
                const auto points = projection.all(*mesh);
                std::vector<ContourGap> gaps;
                Json rows = Json::array();
                double total = 0, sizes = 0, worst = 0;
                std::size_t samples = 0;
                for (const auto& contour : view.contours) {
                    if (!wanted.empty() && std::ranges::find(wanted, contour.name) == wanted.end()) continue;
                    found.insert(contour.name);
                    const auto zone = p.contains("zone") ? p.at("zone").get<std::string>() : contour.zone;
                    const auto weights = zone.empty() ? std::vector<float>{} : zone_weights(find_zone(obj, zone), mesh->vertices.size());
                    gaps.push_back(measure_contour(*mesh, points, projection, contour, weights, options, context.cancellation));
                    const auto& gap = gaps.back();
                    const auto measured = gap.samples.size() - gap.missed;
                    Json row{{"name",contour.name},{"samples",measured},{"missed",gap.missed}};
                    if (measured) {
                        row.update({{"mean_mm",gap.mean},{"mean_size_mm",gap.mean_size},{"max_mm",gap.worst},
                                    {"model",std::abs(gap.mean) < .05 ? "on the line" : gap.mean > 0 ? "too wide" : "too narrow"}});
                        total += gap.mean * double(measured);
                        sizes += gap.mean_size * double(measured);
                        samples += measured;
                        if (std::abs(gap.worst) > std::abs(worst)) worst = gap.worst;
                    }
                    rows.push_back(std::move(row));
                }
                if (gaps.empty()) continue;
                Json entry{{"name",view.name},{"contours",std::move(rows)}};
                if (samples) entry.update({{"mean_mm",total/double(samples)},{"mean_size_mm",sizes/double(samples)},{"max_mm",worst}});
                result["views"].push_back(std::move(entry));
                cells.push_back(contour_picture(view, gaps, side));
                labels.push_back(view.name);
            }
            for (const auto& name : wanted) if (!found.contains(name)) throw Error("Photo", "Unknown contour: " + name);
            if (cells.empty()) throw Error("Photo", "Trace a contour first with view.photo.contour");
            return picture_reply(std::move(result), tile(cells, labels, static_cast<int>(std::ceil(std::sqrt(double(cells.size()))))), p);
        });
    fields = Json{{"apply",flag},{"expected_document_stamp",{{"type","integer"},{"minimum",0}}}};
    fields["views"] = names;
    fields["contours"] = names;
    fields["landmarks"] = {{"type","array"},{"maxItems",max_photo_marks},{"items",photo_name_schema},{"description","Landmarks to follow. Default all of them, an empty list none."}};
    fields["zone"] = {{"type","string"},{"minLength",1},{"maxLength",128},{"description","Part that may move, following its weights. Default the whole model."}};
    fields["lock"] = {{"type","array"},{"maxItems",64},{"items",morph_name_schema},{"description","Zones that never move, for example the eyes."}};
    fields["stiffness"] = {{"type","number"},{"minimum",1e-6},{"maximum",1e6},{"description","Default 0.02. Larger is smoother and less exact."}};
    fields["keep_asymmetry"] = {{"type","number"},{"minimum",0},{"maximum",1},{"description","Part of the asymmetry of the photos to keep, default 0.45."}};
    fields["max_move_mm"] = {{"type","number"},{"minimum",.001},{"maximum",1e6},{"description","Default 15. A larger displacement stops with the name of the nearest contour."}};
    fields["passes"] = {{"type","integer"},{"minimum",1},{"maximum",50}};
    fields["output"] = {{"enum",{"morph","mesh"}},{"description","morph, the default, writes a FaceIdentity target. mesh changes the neutral shape."}};
    fields["name"] = morph_name_schema;
    fields["mirror_axis"] = {{"enum",{"X","Y"}}};
    fields["plane"] = numeric(-100000,100000);
    add("mesh.photo.fit_shape", "Find the smoothest displacement that brings a zone onto the landmarks and contours of calibrated photos, and refine their cameras. "
        "Preview by default, with the gaps before and after. apply=true writes a morph named photo_fit, or the mesh. Everything outside the zone stays.",
        fields, {}, false, [this](const Json& p, const cymcp::CallContext& context) {
            auto next = snapshot();
            if (next.document_stamp != p.value("expected_document_stamp", next.document_stamp)) throw Error("SceneChanged", "Repeat the preview");
            auto& obj = find_object(next, p);
            if (obj.instance_of || obj.decal || obj.design || obj.lod_of || !obj.sculpt_levels.empty() || obj.modifiers)
                throw Error("PhotoFit", "Use an independent, baked mesh");
            if (!obj.morph_edit.empty()) throw Error("PhotoFit", "Leave morph editing first with mesh.morph.edit");
            auto set = photos_of(obj);
            const auto n = obj.mesh->vertices.size();
            auto freedom = p.contains("zone") ? zone_weights(find_zone(obj, p.at("zone")), n) : std::vector<float>(n, 1.f);
            for (const auto& name : p.value("lock", std::vector<std::string>{}))
                for (const auto& v : *find_zone(obj, name).values) if (v.value > 0) freedom[v.vertex] = 0;
            PhotoFitOptions options;
            options.stiffness = p.value("stiffness", options.stiffness);
            options.keep_asymmetry = p.value("keep_asymmetry", options.keep_asymmetry);
            options.max_move = p.value("max_move_mm", options.max_move);
            options.passes = p.value("passes", options.passes);
            options.mirror_axis = p.value("mirror_axis","X") == "Y" ? 1 : 0;
            options.plane = p.value("plane", 0.f);
            const auto views = solved_photos(set, p);
            const auto known = [&](const std::vector<std::string>& wanted, auto list, const char* what) {
                for (const auto& name : wanted) if (std::ranges::none_of(views, [&](auto v) {
                    return std::ranges::any_of(set.views[v].*list, [&](const auto& item) { return item.name == name; });
                })) throw Error("Photo", std::string("Unknown ") + what + ": " + name);
            };
            if (p.contains("contours")) known(options.contours = p.at("contours").get<std::vector<std::string>>(), &PhotoView::contours, "contour");
            if (p.contains("landmarks")) known(*(options.landmarks = p.at("landmarks").get<std::vector<std::string>>()), &PhotoView::landmarks, "landmark");
            // A repeated fit starts again from the shape without the previous one.
            const auto name = p.value("name", std::string("photo_fit"));
            auto others = obj.morphs;
            std::erase_if(others, [&](const auto& morph) { return morph.name == name; });
            const auto start = apply_morphs(*obj.mesh, others);
            PhotoFit fit;
            try {
                fit = fit_photos(set, views, start, freedom, [&](const std::string& zone) { return zone_weights(find_zone(obj, zone), n); }, options, context.cancellation);
            } catch (const std::invalid_argument& e) { throw Error("PhotoFit", e.what()); }

            Json result{{"id",obj.id},{"document_stamp",next.document_stamp},{"max_move_mm",fit.max_move_mm},{"mean_move_mm",fit.mean_move_mm},
                {"flipped_faces",fit.flipped_faces},{"nodes",fit.nodes},{"constraints",fit.constraints},{"views",Json::array()},{"applied",false}};
            if (fit.spacing_mm > 0) result["node_spacing_mm"] = fit.spacing_mm;
            for (const auto& view : fit.views) {
                Json entry{{"name",view.name},{"landmarks_mm",{{"before",view.landmarks_before},{"after",view.landmarks_after}}},{"contours",Json::array()}};
                for (const auto& row : view.contours) entry["contours"].push_back({{"name",row.name},{"before_mm",row.before},{"after_mm",row.after}});
                result["views"].push_back(std::move(entry));
            }
            if (!p.value("apply",false)) return result;
            std::vector<MorphDelta> moves;
            for (std::uint32_t i = 0; i < n; ++i) if (fit.moves[i] != vec3(0)) moves.push_back({i, fit.moves[i], {}});
            MorphTarget morph{name, 1.f, std::make_shared<std::vector<MorphDelta>>(MorphShading(*obj.mesh).complete(moves)), "FaceIdentity"};
            if (p.value("output","morph") == "mesh") {
                obj.mesh = std::make_shared<Mesh>(apply_morphs(*obj.mesh, std::span(&morph, 1)));
                obj.morphs = std::move(others);
                keep_edited_mesh(obj);
            } else {
                store_morph(obj, std::move(morph));
                result["morph"] = name;
            }
            obj.photos = std::make_shared<const PhotoSet>(std::move(set));
            result["applied"] = true;
            context.cancellation.check();
            std::lock_guard lock(mutex_);
            if (scene_.revision != next.revision) throw Error("SceneChanged", "Repeat the preview");
            commit(std::move(next));
            return result;
        });
    fields = pictures;
    fields["views"] = {{"type","array"},{"minItems",1},{"maxItems",16},{"items",photo_name_schema},
        {"description","Calibrated photos, or front, right, back, left, top, bottom and three_quarter. Default every calibrated photo, else front, three_quarter and right."}};
    fields["size"] = {{"type","integer"},{"minimum",64},{"maximum",4096},{"description","Pixels a side of each view. Default 768."}};
    fields["side_by_side"] = {{"type","boolean"},{"description","Put the photo on the left of each calibrated view, with the same framing."}};
    fields["frame"] = {{"type","string"},{"minLength",1},{"maxLength",128},{"description","Zone to frame. Default the whole model."}};
    fields["poses"] = {{"type","array"},{"minItems",1},{"maxItems",16},{"items",arguments({{"name",photo_name_schema},
        {"weights",{{"type","object"},{"additionalProperties",numeric(-100,100)}}}},{"weights"})},
        {"description","One row of pictures each, with these morph weights over the present ones. Nothing is changed."}};
    add("mesh.preview_image", "Grey picture of one model drawn on the processor, without Vulkan. Sees through the cameras of calibrated photos, or straight from a side.",
        fields, {}, false, [this](const Json& p, const cymcp::CallContext& context) {
            const auto scene = snapshot();
            const auto& obj = find_object(scene, p);
            const int side = p.value("size",768);
            const auto weights = p.contains("frame") ? zone_weights(find_zone(obj, p.at("frame")), obj.mesh->vertices.size()) : std::vector<float>{};
            auto views = p.value("views", std::vector<std::string>{});
            if (views.empty() && obj.photos) for (const auto& view : obj.photos->views) if (view.solved) views.push_back(view.name);
            if (views.empty()) views = {"front","three_quarter","right"};
            const bool pair = p.value("side_by_side",false);
            const auto poses = p.contains("poses") ? p.at("poses") : Json::array({Json{{"weights",Json::object()}}});
            if (views.size() * poses.size() > 64) throw Error("Preview", "Ask for at most 64 pictures at once");
            std::vector<Pixels> cells;
            std::vector<std::string> labels;
            Json result{{"id",obj.id},{"document_stamp",scene.document_stamp},{"cells",Json::array()}};
            for (const auto& pose : poses) {
                auto mesh = local_mesh(obj);
                if (!pose.at("weights").empty()) {
                    auto morphs = obj.morphs;
                    for (const auto& [name, weight] : pose.at("weights").items()) {
                        const auto it = std::ranges::find(morphs, name, &MorphTarget::name);
                        if (it == morphs.end()) throw Error("Morph", "Unknown target: " + name);
                        it->weight = weight.get<float>();
                    }
                    mesh = std::make_shared<const Mesh>(apply_morphs(*obj.mesh, morphs));
                }
                if (!weights.empty() && weights.size() != mesh->vertices.size()) throw Error("Zone", "Bake the modifiers before framing a zone");
                for (const auto& name : views) {
                    context.cancellation.check();
                    Pixels picture(side, side, 90);
                    const auto label = pose.contains("name") ? pose.at("name").get<std::string>() + " " + name : name;
                    Json cell{{"view",name},{"column",0},{"row",0}};
                    if (pose.contains("name")) cell["pose"] = pose.at("name");
                    const auto* set = obj.photos.get();
                    const auto photo = set ? std::ranges::find(set->views, name, &PhotoView::name) : std::vector<PhotoView>::const_iterator{};
                    if (set && photo != set->views.end()) {
                        if (!photo->solved) throw Error("Photo", "Run view.photo.solve on " + name);
                        auto points = PhotoProjection(*set, photo->camera).all(*mesh);
                        const auto window = photo_window(*photo, points, mesh->indices, weights);
                        cell["window_px"] = window;
                        if (pair) {
                            Pixels original(side, side, 40);
                            paste_window(read_image(path_of(photo->image)), window, original, 0, 0, side, side);
                            cells.push_back(std::move(original));
                            labels.push_back(label);
                            auto left = cell;
                            left["photo"] = true;
                            result["cells"].push_back(std::move(left));
                        }
                        draw_clay(*mesh, photo_clay(*set, *photo, std::move(points), window, side), picture, context.cancellation);
                    } else {
                        if (std::ranges::find(straight_views, name) == straight_views.end()) throw Error("Preview", "Unknown view: " + name);
                        draw_clay(*mesh, straight_view(*mesh, name, weights, side, side), picture, context.cancellation);
                    }
                    cells.push_back(std::move(picture));
                    labels.push_back(label);
                    result["cells"].push_back(std::move(cell));
                }
            }
            // One row a pose. A single pose is laid out as a square, keeping each photo beside its model.
            const auto row = static_cast<int>(cells.size() / poses.size());
            const bool pairs = pair && row == 2 * static_cast<int>(views.size());
            int columns = poses.size() > 1 ? row : static_cast<int>(std::ceil(std::sqrt(double(row))));
            if (pairs && columns % 2) ++columns;
            for (std::size_t i = 0; i < cells.size(); ++i) {
                result["cells"][i]["column"] = i % std::size_t(columns);
                result["cells"][i]["row"] = i / std::size_t(columns);
            }
            result["cell"] = side;
            return picture_reply(std::move(result), tile(cells, {labels.begin(), labels.end()}, columns), p);
        });
}
