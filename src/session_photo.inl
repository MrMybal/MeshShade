// SPDX-License-Identifier: GPL-3.0-or-later
// Photographs seen through the camera that took them, and pictures drawn without a graphics card.
const PhotoSet& photos_of(const Object& object) {
    if (!object.photos || object.photos->views.empty()) throw Error("Photo", "Add a photo first with view.photo.load");
    return *object.photos;
}

std::size_t photo_index(const PhotoSet& set, const std::string& name) {
    const auto view = std::ranges::find(set.views, name, &PhotoView::name);
    if (view == set.views.end()) throw Error("Photo", "Unknown photo: " + name);
    return static_cast<std::size_t>(view - set.views.begin());
}

// The named photos, or every calibrated one.
std::vector<std::size_t> solved_photos(const PhotoSet& set, const Json& params) {
    std::vector<std::size_t> result;
    if (params.contains("views")) for (const auto& name : params.at("views")) {
        result.push_back(photo_index(set, name.get<std::string>()));
        if (!set.views[result.back()].solved) throw Error("Photo", "Run view.photo.solve on " + name.get<std::string>());
    } else for (std::size_t i = 0; i < set.views.size(); ++i) if (set.views[i].solved) result.push_back(i);
    if (result.empty()) throw Error("Photo", "Run view.photo.solve first");
    return result;
}

Json describe_photo(const PhotoSet& set, const PhotoView& view, const Mesh& mesh) {
    Json out{{"name", view.name}, {"image", view.image}, {"size_px", {view.size.x, view.size.y}}, {"solved", view.solved},
             {"landmarks", view.landmarks.size()}, {"contours", Json::array()}};
    for (const auto& contour : view.contours) out["contours"].push_back(contour.name);
    if (!view.solved) return out;
    const auto& c = view.camera;
    out["camera"] = {{"pitch", c.pitch}, {"yaw", c.yaw}, {"roll", c.roll}, {"px_per_cm", c.scale}, {"centre_px", {c.centre.x, c.centre.y}},
                     {"distance_cm", c.distance}};
    const auto errors = landmark_errors(set, view, mesh);
    out["rms_mm"] = rms(errors);
    auto& rows = out["errors"] = Json::array();
    for (const auto& e : errors) {
        rows.push_back({{"name", e.name}, {"mm", e.mm}});
        if (e.mm > misplaced_landmark_mm) rows.back()["misplaced"] = true;
    }
    return out;
}

Json describe_photos(const PhotoSet& set, const Mesh& mesh) {
    auto views = Json::array();
    for (const auto& view : set.views) views.push_back(describe_photo(set, view, mesh));
    Json out{{"views", std::move(views)}, {"front", set.front_y ? "+y" : "-y"}, {"pivot_cm", {set.pivot.x, set.pivot.y, set.pivot.z}}};
    if (set.origin) out["origin_cm"] = {set.origin->x, set.origin->y, set.origin->z};
    return out;
}

glm::dvec2 read_pixel(const Json& value) { return {value[0].get<double>(), value[1].get<double>()}; }

// Square of the picture around the drawn part, kept where the photo has pixels.
std::array<double, 4> photo_window(const PhotoView& view, std::span<const ScreenPoint> points, std::span<const std::uint32_t> indices,
                                   std::span<const float> frame) {
    glm::dvec2 low(std::numeric_limits<double>::max()), high(std::numeric_limits<double>::lowest());
    for (const auto i : indices) if ((frame.empty() || frame[i] > 0) && std::isfinite(points[i].z)) {
        low = glm::min(low, glm::dvec2(points[i]));
        high = glm::max(high, glm::dvec2(points[i]));
    }
    const glm::dvec2 size(view.size);
    const auto margin = .05 * (high - low);
    low = glm::max(low - margin, glm::dvec2(0));
    high = glm::min(high + margin, size);
    if (!(low.x < high.x && low.y < high.y)) low = {}, high = size;
    const double side = std::max(high.x - low.x, high.y - low.y);
    const auto middle = (low + high) * .5;
    return {middle.x - side / 2, middle.y - side / 2, middle.x + side / 2, middle.y + side / 2};
}

ClayView photo_clay(const PhotoSet& set, const PhotoView& view, std::vector<ScreenPoint> points, std::array<double, 4> window, int side) {
    const double scale = side / (window[2] - window[0]);
    for (auto& p : points) p = {(p.x - window[0]) * scale, (p.y - window[1]) * scale, p.z};
    const auto rows = glm::transpose(photo_rotation(view.camera));
    ClayView clay{std::move(points), {rows[0], rows[1], rows[2]}};
    if (!set.front_y) for (auto& axis : clay.axes) axis.y = -axis.y;
    return clay;
}

Json picture_reply(Json result, const Pixels& picture, const Json& params) {
    const bool named = params.contains("path");
    const cymcp::PrivateFile temporary("preview.png", "");
    const auto path = named ? std::filesystem::absolute(path_of(params.at("path"))) : temporary.path();
    if (path.extension() != ".png") throw Error("ImageFormat", "Choose a .png output path");
    write_png(path, picture);
    result["width"] = picture.width;
    result["height"] = picture.height;
    if (named) result["path"] = cymcp::path_utf8(path);
    if (params.value("include_image", !named)) result["image"] = inline_image(path, inline_image_side);
    return result;
}

// Write a path inside the folder without it, so both can move together.
void relative_to(Json& path, const std::filesystem::path& folder) {
    const auto rel = path_of(path).lexically_relative(folder);
    if (rel.empty()) return;
    const auto wire = rel.generic_u8string();
    path = std::string(wire.begin(), wire.end());
}

std::array<unsigned char, 3> gap_color(double mm) {
    const double t = std::clamp((std::abs(mm) - .3) / 2.7, 0., 1.);
    const auto mix = [&](double from, double to) { return static_cast<unsigned char>(from + (to - from) * std::sqrt(t)); };
    return mm > 0 ? std::array{mix(80, 255), mix(220, 60), mix(100, 50)} : std::array{mix(80, 50), mix(220, 130), mix(100, 255)};
}

// The traced lines, coloured by the gap, and the edge of the model in white.
Pixels contour_picture(const PhotoView& view, const std::vector<ContourGap>& gaps, int side) {
    glm::dvec2 low(std::numeric_limits<double>::max()), high(std::numeric_limits<double>::lowest());
    for (const auto& gap : gaps) for (const auto& s : gap.samples) {
        low = glm::min(low, s.pixel);
        high = glm::max(high, s.pixel);
    }
    const double size = std::max({high.x - low.x, high.y - low.y, 16.}) * 1.15, scale = side / size;
    const auto start = (low + high) * .5 - size / 2;
    Pixels picture(side, side, 40);
    std::error_code ec;
    if (std::filesystem::is_regular_file(path_of(view.image), ec)) {
        paste_window(read_image(path_of(view.image)), {start.x, start.y, start.x + size, start.y + size}, picture, 0, 0, side, side);
        for (auto& v : picture.rgb) v = static_cast<unsigned char>(v * .55);
    }
    const double thick = std::max(1.5, side / 300.);
    const auto line = [&](glm::dvec2 a, glm::dvec2 b, std::array<unsigned char, 3> color, double thickness) {
        a = (a - start) * scale;
        b = (b - start) * scale;
        draw_line(picture, a.x, a.y, b.x, b.y, color, thickness);
    };
    for (const auto& gap : gaps) for (std::size_t i = 0; i < gap.samples.size(); ++i) {
        const auto& s = gap.samples[i];
        const auto& next = gap.samples[std::min(i + 1, gap.samples.size() - 1)];
        line(s.pixel, next.pixel, s.found ? gap_color(s.gap) : std::array<unsigned char, 3>{150, 150, 150}, 2 * thick);
        if (s.found && next.found && glm::length(next.edge - s.edge) < 6 * glm::length(next.pixel - s.pixel) + 2)
            line(s.edge, next.edge, {255, 255, 255}, thick * .7);
    }
    return picture;
}
