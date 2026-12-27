// SPDX-License-Identifier: GPL-3.0-or-later
// Calibrated photos over the viewport, and the strip that chooses them.
struct PhotoPictures {
    static constexpr int side = 2048, cell = 128, columns = 8;
    struct Slot {
        std::string path;
        glm::ivec2 size{};
    };
    struct Loaded { Pixels full, reduced; };
    struct OutlineKey {
        const Mesh* mesh{};
        const PhotoSet* photos{};
        std::string view;
        std::array<double, 4> window{};
        int width{}, height{};
        bool operator==(const OutlineKey&) const = default;
    };

    PaintCanvasTexture full, strip;
    Slot shown;
    std::array<Slot, max_photo_views> thumbnails;
    std::set<std::string> missing;
    std::string loading;
    std::future<Loaded> pending;
    std::optional<OutlineKey> outline_ready, outline_wanted;
    std::future<std::vector<OutlineSegment>> outline_pending;
    std::vector<OutlineSegment> lines; // Photo pixels.
    cymcp::Cancellation stop;
    ~PhotoPictures() { stop.cancel(); }

    bool busy() const { return pending.valid() || outline_pending.valid(); }

    static void upload(PaintCanvasTexture& canvas, int left, int top, const Pixels& picture) {
        auto& texture = canvas.texture;
        for (int y = 0; y < picture.height; ++y) {
            auto* out = static_cast<std::uint8_t*>(texture.GetPixelsAt(left, top + y));
            for (int x = 0; x < picture.width; ++x) {
                std::copy_n(picture.at(x, y), 3, out + 4 * x);
                out[4 * x + 3] = 255;
            }
        }
        if (texture.Status == ImTextureStatus_Destroyed) texture.SetStatus(ImTextureStatus_WantCreate);
        if (texture.Status != ImTextureStatus_WantCreate) ImTextureDataQueueUpload(&texture, left, top, picture.width, picture.height);
    }

    // One picture is read at a time, the displayed one first.
    void load(const PhotoSet& set, const PhotoView* active, bool wait) {
        for (;;) {
            if (pending.valid()) {
                if (!wait && pending.wait_for(std::chrono::seconds(0)) != std::future_status::ready) return;
                try {
                    const auto image = pending.get();
                    if (active && active->image == loading) {
                        full.attach(side);
                        upload(full, 0, 0, image.full);
                        shown = {loading, {image.full.width, image.full.height}};
                    }
                    for (std::size_t i = 0; i < set.views.size(); ++i) if (set.views[i].image == loading) {
                        strip.attach(columns * cell, static_cast<int>(max_photo_views) / columns * cell);
                        upload(strip, static_cast<int>(i) % columns * cell, static_cast<int>(i) / columns * cell, image.reduced);
                        thumbnails[i] = {loading, {image.reduced.width, image.reduced.height}};
                    }
                } catch (const std::exception&) { missing.insert(loading); }
            }
            const std::string* next = active && shown.path != active->image && !missing.contains(active->image) ? &active->image : nullptr;
            for (std::size_t i = 0; !next && i < set.views.size(); ++i)
                if (thumbnails[i].path != set.views[i].image && !missing.contains(set.views[i].image)) next = &set.views[i].image;
            if (!next) return;
            loading = *next;
            pending = std::async(std::launch::async, [path = path_of(loading)] {
                const auto image = read_image(path);
                auto large = shrink(image, side);
                auto reduced = shrink(large, cell);
                return Loaded{std::move(large), std::move(reduced)};
            });
            if (!wait) return;
        }
    }

    // Edge of the model, drawn on the processor away from the window. The last one stays until the next is ready.
    void trace(const Object& object, const PhotoFrame& frame, int width, int height, bool wait) {
        const OutlineKey key{effective_mesh(object).get(), object.photos.get(), frame.photo->name, frame.window, width, height};
        for (;;) {
            if (outline_pending.valid()) {
                if (outline_wanted != key) stop.cancel();
                if (!wait && outline_pending.wait_for(std::chrono::seconds(0)) != std::future_status::ready) return;
                try {
                    lines = outline_pending.get();
                    outline_ready = outline_wanted;
                } catch (const std::exception&) {
                    if (outline_wanted == key) { // Cancelled ones are for another picture.
                        lines.clear();
                        outline_ready = key;
                    }
                }
            }
            if (outline_ready == key) return;
            outline_wanted = key;
            stop = {};
            outline_pending = std::async(std::launch::async, [mesh = effective_mesh(object), photos = object.photos, key, camera = frame.photo->camera, token = stop] {
                const PhotoProjection projection(*photos, camera);
                const double scale = key.width / (key.window[2] - key.window[0]);
                auto points = projection.all(*mesh);
                for (auto& p : points) p = {(p.x - key.window[0]) * scale, (p.y - key.window[1]) * scale, p.z};
                auto found = outline(points, mesh->indices, key.width, key.height, std::max(.4, 8 / (scale * camera.scale)), token);
                const auto back = [&](glm::vec2& p) { p = glm::vec2(glm::dvec2(key.window[0], key.window[1]) + glm::dvec2(p) / scale); };
                for (auto& line : found) back(line.from), back(line.to);
                return found;
            });
            if (!wait) return;
        }
    }
} photo_pictures;

    static constexpr float photo_strip_height = 74;
    bool photo_shown{};     // The last frame looked through a calibrated photo.
    bool wait_pictures{};   // A captured frame shows finished pictures.

    // Go on from the place of the photo with the free camera, at the same apparent size.
    void leave_photo(const ViewRect& rect, const PhotoFrame& frame) {
        const ViewCamera view{frame.eye, frame.clip};
        const auto ray = pointer_ray(rect, view, {rect.x + rect.width * .5f, rect.y + rect.height * .5f});
        const auto top = pointer_ray(rect, view, {rect.x + rect.width * .5f, rect.y});
        const float away = static_cast<float>(frame.photo->camera.distance * .01);
        const float half = std::acos(std::clamp(glm::dot(ray, top), -1.f, 1.f));
        orbit.target = frame.eye + ray * away;
        orbit.distance = std::clamp(away * std::tan(half) / std::tan(glm::radians(18.5f)), closest_view, farthest_view);
        orbit.pitch = std::clamp(std::asin(std::clamp(-ray.z, -1.f, 1.f)), -1.53f, 1.53f);
        orbit.yaw = std::atan2(-ray.y, -ray.x);
        orbit.photo.object = 0;
    }

    void save_photo_view() {
        const auto& photo = orbit.photo;
        invoke("view.set", {{"photo", {{"id", photo.object}, {"view", photo.view}, {"mode", photo.mode}, {"opacity", photo.opacity},
                                       {"zoom", photo.zoom}, {"centre", {photo.centre.x, photo.centre.y}}}}});
    }

    // Wheel and middle button move over the photo. The camera keeps its place.
    void move_photo(const ViewRect& rect, const PhotoFrame& frame, bool over) {
        const auto& io = ImGui::GetIO();
        auto& photo = orbit.photo;
        const auto before = photo;
        const glm::vec2 size(frame.photo->size), span(frame.window[2] - frame.window[0], frame.window[3] - frame.window[1]);
        if (panning) photo.centre -= glm::vec2(io.MouseDelta.x / rect.width, io.MouseDelta.y / rect.height) * span / size;
        if (over && io.MouseWheel != 0) {
            photo.zoom = std::clamp(photo.zoom * std::exp(io.MouseWheel * .14f), 1.f, 64.f);
            // The pixel under the pointer stays there.
            const glm::vec2 pointer{(io.MousePos.x - rect.x) / rect.width - .5f, (io.MousePos.y - rect.y) / rect.height - .5f};
            photo.centre += pointer * span / size * (1 - before.zoom / photo.zoom);
        }
        photo.centre = glm::clamp(photo.centre, glm::vec2(0), glm::vec2(1));
        if (photo != before) save_photo_view();
    }

    void draw_photo(const ViewRect& rect, const PhotoFrame& frame, const Scene& scene) {
        const auto found = std::ranges::find(scene.objects, orbit.photo.object, &Object::id);
        if (found == scene.objects.end()) return;
        const auto& p = cyui::palette();
        auto& draw = *ImGui::GetWindowDrawList();
        const auto& crop = frame.window;
        const float scale = rect.width / static_cast<float>(crop[2] - crop[0]);
        const auto place = [&](glm::dvec2 pixel) {
            return ImVec2(rect.x + static_cast<float>(pixel.x - crop[0]) * scale, rect.y + static_cast<float>(pixel.y - crop[1]) * scale);
        };
        const auto& style = orbit.photo.mode;
        const ImVec2 low{rect.x, rect.y}, high{rect.x + rect.width, rect.y + rect.height};
        const float middle = rect.x + rect.width * .5f;
        draw.PushClipRect(low, high, true);
        auto& pictures = photo_pictures;
        const bool visible = style != "blink" || wait_pictures || std::fmod(glfwGetTime(), 1.) < .5;
        if (visible && pictures.shown.path == frame.photo->image) {
            constexpr float unit = 1.f / PhotoPictures::side;
            draw.PushClipRect(low, {style == "split" ? middle : high.x, high.y}, true);
            draw.AddImage(pictures.full.texture.GetTexRef(), place({0, 0}), place(glm::dvec2(frame.photo->size)), {.5f * unit, .5f * unit},
                          {(static_cast<float>(pictures.shown.size.x) - .5f) * unit, (static_cast<float>(pictures.shown.size.y) - .5f) * unit},
                          IM_COL32(255, 255, 255, style == "overlay" ? static_cast<int>(std::lround(orbit.photo.opacity * 255)) : 255));
            draw.PopClipRect();
        } else if (pictures.missing.contains(frame.photo->image))
            draw.AddText({rect.x + 16, rect.y + 56}, p.error, ("Photo not found: " + frame.photo->image).c_str());
        if (style == "split") draw.AddLine({middle, low.y}, {middle, high.y}, p.accent);
        if (style == "outline") {
            pictures.trace(*found, frame, std::clamp(static_cast<int>(rect.width), 16, 4096), std::clamp(static_cast<int>(rect.height), 16, 4096), wait_pictures);
            for (const auto& line : pictures.lines) draw.AddLine(place(line.from), place(line.to), p.accentHover, 1.4f);
        }
        for (const auto& contour : frame.photo->contours) {
            std::vector<ImVec2> path;
            path.reserve(contour.points.size());
            for (const auto& point : contour.points) path.push_back(place(point));
            draw.AddPolyline(path.data(), static_cast<int>(path.size()), cyui::alpha(p.warning, .8f), 0, 1.2f);
        }
        const auto errors = landmark_errors(*found->photos, *frame.photo, *effective_mesh(*found));
        const auto& io = ImGui::GetIO();
        for (std::size_t i = 0; i < errors.size(); ++i) {
            const auto& mark = errors[i];
            const bool misplaced = mark.mm > misplaced_landmark_mm;
            const auto at = place(frame.photo->landmarks[i].pixel);
            const auto ink = misplaced ? p.error : p.success;
            draw.AddLine(at, place(mark.model), ink, 1.3f);
            draw.AddCircleFilled(at, misplaced ? 4.f : 2.6f, ink);
            draw.AddCircle(at, misplaced ? 5.f : 3.6f, p.bg0);
            const bool hovered = ImGui::IsWindowHovered() && std::hypot(io.MousePos.x - at.x, io.MousePos.y - at.y) < 7;
            if (!misplaced && !hovered) continue;
            std::array<char, 32> value{};
            std::snprintf(value.data(), value.size(), "  %.1f mm", mark.mm);
            const auto text = mark.name + value.data();
            const auto size = ImGui::CalcTextSize(text.c_str());
            draw.AddRectFilled({at.x + 7, at.y - 9}, {at.x + 15 + size.x, at.y - 5 + size.y}, cyui::alpha(p.bg0, .85f), 3);
            draw.AddText({at.x + 11, at.y - 7}, misplaced ? p.error : p.text, text.c_str());
        }
        draw.PopClipRect();
    }

    // Photos of the selected object, or of the one on screen.
    void photo_strip(const ViewRect& rect, const Scene& scene) {
        const auto photos = [&](std::uint64_t id) {
            const auto item = std::ranges::find(scene.objects, id, &Object::id);
            return item == scene.objects.end() || !item->photos ? nullptr : &*item;
        };
        const auto* object = photos(scene.selected);
        if (!object && photo_shown) object = photos(orbit.photo.object);
        if (!object || rect.width < 260 || rect.height < 220) return;
        const auto& set = *object->photos;
        const auto active = photo_shown && orbit.photo.object == object->id ?
            std::ranges::find(set.views, orbit.photo.view, &PhotoView::name) : set.views.end();
        photo_pictures.load(set, active == set.views.end() ? nullptr : &*active, wait_pictures);

        const auto& p = cyui::palette();
        constexpr float thumb = 54, gap = 5, margin = 6, controls = 340;
        const float all = static_cast<float>(set.views.size()) * (thumb + gap) - gap + 2 * margin;
        const float space = rect.width - 12 - 92; // The axes stay free.
        const bool beside = active != set.views.end() && space - controls > thumb + 2 * margin;
        const float width = std::min(all, space - (beside ? controls : 0)), top = rect.y + rect.height - photo_strip_height - 10;
        panel("##photo-strip", {rect.x + 12, top}, {width + (beside ? controls : 0), photo_strip_height},
              ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
        auto& back = *ImGui::GetWindowDrawList();
        const auto corner = ImGui::GetWindowPos();
        back.AddRectFilled(corner, {corner.x + ImGui::GetWindowWidth(), corner.y + photo_strip_height}, cyui::alpha(p.bg2, .94f), 7);
        ImGui::SetCursorPos({margin, margin});
        ImGui::BeginChild("thumbnails", {width - 2 * margin, photo_strip_height - 2 * margin}, ImGuiChildFlags_None,
                          all > width ? ImGuiWindowFlags_HorizontalScrollbar : ImGuiWindowFlags_None);
        if (all > width && ImGui::IsWindowHovered()) ImGui::SetScrollX(ImGui::GetScrollX() - ImGui::GetIO().MouseWheel * 40);
        auto& draw = *ImGui::GetWindowDrawList();
        for (std::size_t i = 0; i < set.views.size(); ++i) {
            const auto& view = set.views[i];
            ImGui::PushID(static_cast<int>(i));
            if (i) ImGui::SameLine(0, gap);
            const bool on = active != set.views.end() && active->name == view.name;
            const auto from = ImGui::GetCursorScreenPos();
            const ImVec2 to{from.x + thumb, from.y + thumb};
            if (ImGui::InvisibleButton("##photo", {thumb, thumb})) {
                if (on) invoke("view.photo.show", {{"id", object->id}}, "Free camera");
                else if (view.solved) invoke("view.photo.show", {{"id", object->id}, {"view", view.name}}, ("Photo " + view.name).c_str());
                else message = "Place landmarks on " + view.name + " and run view.photo.solve first";
            }
            const bool hovered = ImGui::IsItemHovered();
            draw.AddRectFilled(from, to, p.bg0, 4);
            const auto& slot = photo_pictures.thumbnails[i];
            if (slot.path == view.image && slot.size.x > 0) {
                constexpr float u = 1.f / (PhotoPictures::columns * PhotoPictures::cell), v = PhotoPictures::columns * u * PhotoPictures::columns / max_photo_views;
                const float left = static_cast<float>(static_cast<int>(i) % PhotoPictures::columns * PhotoPictures::cell);
                const float high = static_cast<float>(static_cast<int>(i) / PhotoPictures::columns * PhotoPictures::cell);
                // The middle of the picture fills the square.
                const float w = static_cast<float>(slot.size.x), h = static_cast<float>(slot.size.y), s = std::min(w, h) - 1;
                const ImVec2 uv{(left + (w - s) * .5f) * u, (high + (h - s) * .5f) * v};
                draw.AddImageRounded(strip_texture(), from, to, uv, {uv.x + s * u, uv.y + s * v},
                                     IM_COL32(255, 255, 255, view.solved ? 255 : 110), 4);
            } else draw_icon(draw, Icon::image, {from.x + thumb * .5f, from.y + thumb * .42f}, p.textFaint, 18);
            draw.PushClipRect(from, to, true);
            draw.AddRectFilled({from.x, to.y - 16}, to, cyui::alpha(p.bg0, .78f), 4, ImDrawFlags_RoundCornersBottom);
            draw.AddText(cyui::uiFont(), 11, {from.x + 4, to.y - 14}, on ? p.accentHover : p.text, view.name.c_str());
            draw.PopClipRect();
            draw.AddRect(from, to, on ? p.accent : hovered ? p.lineStrong : p.line, 4, 0, on ? 2.f : 1.f);
            if (hovered) {
                if (!view.solved) ImGui::SetTooltip("%s\nNot calibrated: %zu landmarks", view.name.c_str(), view.landmarks.size());
                else {
                    const auto errors = landmark_errors(set, view, *effective_mesh(*object));
                    const auto wrong = std::ranges::count_if(errors, [](const LandmarkError& e) { return e.mm > misplaced_landmark_mm; });
                    ImGui::SetTooltip("%s\n%.1f mm over %zu landmarks%s", view.name.c_str(), rms(errors), errors.size(),
                                      wrong ? ("\n" + std::to_string(wrong) + " misplaced, in red").c_str() : "");
                }
            }
            ImGui::PopID();
        }
        ImGui::EndChild();
        if (beside) {
            constexpr std::array modes{std::pair{"overlay", "Overlay"}, std::pair{"split", "Half"}, std::pair{"blink", "Blink"}, std::pair{"outline", "Outline"}};
            for (std::size_t i = 0; i < modes.size(); ++i) {
                ImGui::SetCursorPos({width + 4 + 81 * static_cast<float>(i), margin});
                if (tab_button(modes[i].second, orbit.photo.mode == modes[i].first, {78, 27}) && orbit.photo.mode != modes[i].first) {
                    orbit.photo.mode = modes[i].first;
                    save_photo_view();
                }
            }
            ImGui::SetCursorPos({width + 6, margin + 34});
            ImGui::SetNextItemWidth(controls - 20);
            ImGui::BeginDisabled(orbit.photo.mode != "overlay");
            if (ImGui::SliderFloat("##opacity", &orbit.photo.opacity, 0, 1, "Photo %.2f", ImGuiSliderFlags_AlwaysClamp)) save_photo_view();
            ImGui::EndDisabled();
        }
        ImGui::End();
    }

    ImTextureRef strip_texture() { return photo_pictures.strip.texture.GetTexRef(); }
