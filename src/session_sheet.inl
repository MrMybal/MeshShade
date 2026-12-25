// SPDX-License-Identifier: GPL-3.0-or-later
// Included after render.image, inside the same availability check.
        struct NamedView { const char* name; float yaw, pitch; };
        static constexpr NamedView named_views[]{{"front", -1.570796f, 0}, {"right", 0, 0}, {"back", 1.570796f, 0},
            {"left", 3.141593f, 0}, {"top", -1.570796f, 1.53f}, {"bottom", -1.570796f, -1.53f},
            {"iso", -.785398f, .55f}, {"iso back", 2.356194f, .55f}};
        auto view_names = Json::array();
        for (const auto& view : named_views) view_names.push_back(view.name);
        add("render.sheet", "Render several framed views in one labelled picture, returned directly unless a path is given. "
            "The quickest way to check a model. Front looks along +Y, right looks along -X.", false,
            {{"path", path_schema}, {"views", {{"type", "array"}, {"minItems", 1}, {"maxItems", 8}, {"items", {{"enum", view_names}}},
                                              {"description", "Default front, right, top and iso."}}},
             {"ids", {{"type", "array"}, {"minItems", 1}, {"maxItems", max_objects}, {"items", id_schema},
                      {"description", "Show and frame only these objects."}}},
             {"group", group_schema}, {"size", {{"type", "integer"}, {"minimum", 128}, {"maximum", 1024},
                                                {"description", "Pixels per square view. Default 512."}}},
             {"focus", focus_schema},
             {"mode", {{"enum", {"raster", "path"}}}}, {"samples", {{"type", "integer"}, {"minimum", 1}, {"maximum", 64}}},
             {"include_image", include_image}}, {},
            [this, render_executable](const Json& params, const cymcp::CallContext& context) {
                auto document = snapshot();
                if (params.contains("ids") || params.contains("group")) {
                    std::set<std::uint64_t> shown;
                    for (const auto& id : params.value("ids", Json::array())) shown.insert(find_object(document, Json{{"id", id}}).id);
                    if (params.contains("group")) {
                        const auto group = read_group(params.at("group"));
                        for (const auto& object : document.objects) if (in_group(object, group)) shown.insert(object.id);
                    }
                    for (auto& object : document.objects)
                        object.visible = shown.contains(object.id) || (object.visible && object.decal && shown.contains(object.decal->target));
                }
                document.selected = 0;
                for (auto& object : document.objects) object.photos.reset();
                WorldBounds bounds;
                if (params.contains("focus")) std::tie(document, bounds) = focus_scene(document, params.at("focus"));
                else bounds = visible_bounds(document);
                const auto size = params.value("size", 512);
                const auto names = params.value("views", std::vector<std::string>{"front", "right", "top", "iso"});
                const int columns = static_cast<int>(std::ceil(std::sqrt(double(names.size()))));
                const cymcp::PrivateFile folder("sheet.png", "");
                const auto path = params.contains("path") ? std::filesystem::absolute(path_of(params.at("path"))) : folder.path();
                if (path.extension() != ".png") throw Error("ImageFormat", "Choose a .png output path");
                std::vector<SheetCell> cells;
                auto views = Json::array(), layout = Json::array();
                for (const auto& name : names) {
                    const auto view = std::ranges::find_if(named_views, [&](const NamedView& v) { return name == v.name; });
                    ViewportState camera;
                    camera.yaw = view->yaw;
                    camera.pitch = view->pitch;
                    frame_camera(camera, bounds, 1);
                    cells.push_back({folder.path().parent_path() / ("view" + std::to_string(cells.size()) + ".png"), name});
                    const Json pose{{"target", array(camera.target)}, {"yaw", camera.yaw}, {"pitch", camera.pitch}, {"distance", camera.distance}};
                    views.push_back({{"path", cymcp::path_utf8(cells.back().image)}, {"view", pose}});
                    layout.push_back({{"view", name}, {"column", (cells.size() - 1) % columns}, {"row", (cells.size() - 1) / columns}, {"camera", pose}});
                }
                drop_hidden(document);
                prepare_render_document(document);
                auto request = describe(document, true);
                request["render"] = {{"width", size}, {"height", size}, {"mode", params.value("mode", "raster")},
                                     {"samples", params.value("samples", 16)}, {"grid", !params.contains("focus") && !below_grid(bounds)}, {"views", std::move(views)}};
                const auto rendered = run_render_job(std::filesystem::absolute(render_executable), request, context);
                write_sheet(path, cells, columns);
                Json result{{"views", std::move(layout)}, {"columns", columns}, {"cell", size},
                            {"bounds", {{"min", array(bounds.low)}, {"max", array(bounds.high)}}},
                            {"backend", rendered.at("views").at(0).at("backend")}};
                if (params.contains("path")) result["path"] = cymcp::path_utf8(path);
                if (params.value("include_image", !params.contains("path"))) result["image"] = inline_image(path, inline_image_side);
                return result;
            });
