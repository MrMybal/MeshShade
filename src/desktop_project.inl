// SPDX-License-Identifier: GPL-3.0-or-later

    void initialize_project(const std::filesystem::path& initial, const std::filesystem::path& resources,
                            bool application, bool smoke) {
        const auto install_root = resources.parent_path().parent_path();
        examples_dir = install_root / "examples";
        documentation_file = install_root / "Documentation" / "Documentation.html";
        follow_document();
        // A client may have opened a project or started working while the window was created.
        const bool untouched = initial.empty() && project_path.empty() && !modified();
        welcome = application && untouched;
        if (!application && untouched) project_name = "Study scene";
        if (!smoke) profile_file = editor_profile_path(updates);
        std::filesystem::path recovery_folder;
        if (const auto* folder = std::getenv("MESHSHADE_RECOVERY_DIR")) recovery_folder = path_of(folder);
        else if (!profile_file.empty()) recovery_folder = profile_file.parent_path() / "Recovery";
        recovery.start(std::move(recovery_folder));
        if (!profile_file.empty()) {
            try {
                if (std::filesystem::exists(profile_file)) {
                    const auto profile = read_json(profile_file, 64 * 1024);
                    dock_width = std::clamp(profile.value("dock_width", 0.f), 0.f, 1200.f);
                    scene_fraction = std::clamp(profile.value("scene_fraction", default_scene_fraction), .12f, .66f);
                    show_scene = profile.value("scene_panel", true);
                    show_inspector = profile.value("properties_panel", true);
                    for (const auto& recent : profile.value("recent", Json::array())) {
                        if (recent.is_string()) {
                            auto path = profile_project(recent, updates.portable_root());
                            if (!path.empty() && std::ranges::find(recent_projects, path) == recent_projects.end())
                                recent_projects.push_back(std::move(path));
                        }
                        if (recent_projects.size() == 8) break;
                    }
                }
            } catch (const std::exception&) {
                recent_projects.clear();
            }
        }
        refresh_document_title();
    }

#ifdef _WIN32
    void open_documentation() {
        std::error_code ec;
        if (!std::filesystem::is_regular_file(documentation_file, ec)) {
            error = "MeshShade documentation is missing from this installation.";
            return;
        }
        std::array<wchar_t, 32768> base{};
        DWORD length = static_cast<DWORD>(base.size());
        if (FAILED(UrlCreateFromPathW(documentation_file.c_str(), base.data(), &length, 0))) {
            error = "Could not open the MeshShade documentation.";
            return;
        }
        constexpr const wchar_t* topics[]{
            L"modeling/mesh", L"modeling/surface", L"engineering/cad", L"engineering/architecture",
            L"engineering/nodes", L"materials/paint", L"materials/physics", L"modeling/animation",
            L"modeling/surface"
        };
        static_assert(std::size(topics) == workspace_ids.size());
        std::wstring url = base.data();
        url += PRIMARYLANGID(GetUserDefaultUILanguage()) == LANG_FRENCH ? L"#/fr/" : L"#/en/";
        url += welcome ? L"overview" : topics[static_cast<std::size_t>(mode)];
        if (reinterpret_cast<INT_PTR>(ShellExecuteW(glfwGetWin32Window(window), L"open", url.c_str(),
                                                   nullptr, nullptr, SW_SHOWNORMAL)) <= 32)
            error = "Could not open the MeshShade documentation.";
    }
#endif

    void store_profile() const {
        if (profile_file.empty()) return;
        try {
            std::filesystem::create_directories(profile_file.parent_path());
            auto recent = Json::array();
            const auto stored_path = [&](const std::filesystem::path& path) {
                if (!path.empty() && !updates.portable_root().empty()) {
                    const auto relative = std::filesystem::weakly_canonical(path)
                        .lexically_relative(updates.portable_root());
                    if (!relative.empty() && relative != "." && *relative.begin() != "..")
                        return cymcp::path_utf8(relative);
                }
                return cymcp::path_utf8(path);
            };
            for (const auto& path : recent_projects) recent.push_back(stored_path(path));
            auto settings = std::filesystem::exists(profile_file)
                ? read_json(profile_file, 64 * 1024) : Json::object();
            if (!settings.is_object()) return;
            settings.update({{"recent", recent}, {"last_project", stored_path(project_path)}, {"dock_width", dock_width},
                {"scene_fraction", scene_fraction}, {"scene_panel", show_scene}, {"properties_panel", show_inspector}});
            write_json(profile_file, settings, 64 * 1024);
        } catch (const std::exception&) {
            // The project itself remains usable when preferences are unwritable.
        }
    }

    bool modified() const { return session.document_stamp() != session.document_file().saved_stamp; }

    // Any client can open, save or replace the document. The window always names the real one.
    void follow_document() {
        const auto file = session.document_file();
        if (file.generation == document_generation) return;
        document_generation = file.generation;
        const bool replaced = std::exchange(document_id, file.document) != file.document;
        project_path = file.path.lexically_normal();
        if (project_path.empty()) {
            if (replaced) {
                project_name = "Untitled scene";
                suggested_project.clear();
            }
        } else {
            project_name = cymcp::path_utf8(project_path.stem());
            suggested_project.clear();
            std::erase(recent_projects, project_path);
            recent_projects.insert(recent_projects.begin(), project_path);
            if (recent_projects.size() > 8) recent_projects.resize(8);
            store_profile();
        }
        if (replaced) {
            welcome = false;
            visit.reset();
            paused_visit.reset();
            moving.reset();
            reset_door_drag();
            door_locked = door_guides = door_tools = true;
            door_section = door_fault = false;
            freight = {};
            reset_paint_stroke();
            paint_queue.clear();
        }
    }

    std::string suggested_file(std::string_view fallback) const {
        if (!project_path.empty()) return cymcp::path_utf8(project_path);
        return suggested_project.empty() ? std::string(fallback) : suggested_project;
    }

    void refresh_document_title() {
        title_dirty = modified();
        const auto title = project_name + (title_dirty ? " *" : "") + " — MeshShade";
        if (last_window_title == title) return;
        glfwSetWindowTitle(window, title.c_str());
        last_window_title = title;
    }

    void begin_project_io(FileAction action, const std::filesystem::path& path) {
        job_project = std::filesystem::absolute(path).lexically_normal();
        const auto command = file_command(action);
        Json args{{"path", cymcp::path_utf8(job_project)}};
        // Only the changes the user agreed to lose may be replaced.
        if (action == FileAction::open && discard_stamp == session.document_stamp()) args["discard_changes"] = true;
        discard_stamp.reset();
        start_task(command.tool, std::move(args), command.title);
    }

    void save_project(bool choose_path) {
        if (welcome) return;
        if (file_job.valid()) {
            if (job_tool == "scene.open") message = "Another project is opening";
            else if (choose_path) message = "Save as is available when " + job_title + " completes";
            else {
                queued_save = true;
                message = "The project will be saved when " + job_title + " completes";
            }
            return;
        }
        if (choose_path || project_path.empty()) next_file = FileAction::save;
        else begin_project_io(FileAction::save, project_path);
    }

    void apply_project_request(const ProjectRequest& request) {
        switch (request.action) {
        case ProjectAction::open:
            if (request.path.empty()) next_file = FileAction::open;
            else begin_project_io(FileAction::open, request.path);
            break;
        case ProjectAction::fresh:
        case ProjectAction::demo:
            if (!invoke("scene.new", {{"reset_history", true}, {"discard_changes", discard_stamp == session.document_stamp()}},
                        "New project")) return;
            discard_stamp.reset();
            follow_document();
            welcome = false;
            if (request.action == ProjectAction::demo && invoke("scene.demo", {}, "Study scene loaded"))
                project_name = "Study scene";
            break;
        case ProjectAction::close:
            glfwSetWindowShouldClose(window, GLFW_TRUE);
            break;
        }
    }

    void request_project(ProjectAction action, std::filesystem::path path = {}) {
        if (file_job.valid()) {
            if (action == ProjectAction::close) close_requested = true;
            return;
        }
        // The question would otherwise wait unseen in a minimised window.
        if (action == ProjectAction::close && (deferred_project || modified()) && glfwGetWindowAttrib(window, GLFW_ICONIFIED))
            glfwRestoreWindow(window);
        if (deferred_project) return;
        if (modified()) {
            deferred_project = ProjectRequest{action, std::move(path)};
            confirm_project = true;
            return;
        }
        apply_project_request({action, std::move(path)});
    }

    void finish_project_io() {
        // A linked walk stores the static surroundings, not a second editable
        // project. Carry it along on Save As, without replacing an existing walk.
        if (job_tool=="scene.save" && !project_path.empty() && job_project!=project_path) {
            std::ifstream input(visit_path(),std::ios::binary);
            char magic[8];
            if (input.read(magic,8) && (std::string_view(magic,8)=="MSWALK02" || std::string_view(magic,8)=="MSWALK03")) {
                auto companion=job_project;
                companion.replace_extension(".walk");
                std::error_code ec;
                if (!std::filesystem::copy_file(visit_path(),companion,std::filesystem::copy_options::skip_existing,ec)) {
                    if (ec) error="Projet enregistré. Copie de la visite impossible.";
                    else message="Projet enregistré. Fichier de visite existant conservé.";
                }
            }
        }
        if (!restoring.empty()) {
            // A restored copy belongs to no file until the user chooses one.
            session.set_document_file({}, std::nullopt);
            recovery.adopt(restoring);
            restoring.clear();
            follow_document();
            project_name = restored_name + " (recovered)";
            suggested_project = restored_project;
            message = "Recovered project. Save it to keep it.";
        } else follow_document();
        job_project.clear();
        welcome = false;
        if (save_then_continue && deferred_project) {
            save_then_continue = false;
            const auto request = std::move(*deferred_project);
            deferred_project.reset();
            request_project(request.action, request.path);
        }
    }

    void project_confirmation() {
        if (confirm_project) {
            ImGui::OpenPopup("Unsaved project");
            confirm_project = false;
            confirmed_stamp = session.document_stamp();
        }
        ImGui::SetNextWindowSize({410, 0}, ImGuiCond_Appearing);
        if (!ImGui::BeginPopupModal("Unsaved project", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) return;
        section_title("Save your changes?");
        ImGui::TextWrapped("Changes to %s will be lost if you continue without saving.", project_name.c_str());
        ImGui::Spacing();
        if (cyui::primaryButton("Save", {77, 33})) {
            save_then_continue = true;
            save_project(false);
            ImGui::CloseCurrentPopup();
        }
        ImGui::SameLine();
        if (cyui::ghostButton("Discard changes", {135, 33}) && deferred_project) {
            const auto request = std::move(*deferred_project);
            deferred_project.reset();
            discard_stamp = confirmed_stamp;
            apply_project_request(request);
            ImGui::CloseCurrentPopup();
        }
        ImGui::SameLine();
        if (cyui::ghostButton("Cancel", {76, 33}) || ImGui::IsKeyPressed(ImGuiKey_Escape)) {
            deferred_project.reset();
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }

    void restore(std::size_t index) {
        const auto& offer = recovery.offers.at(index);
        restoring = offer.id;
        restored_name = offer.name;
        restored_project = offer.project;
        job_project = recovery.document(offer);
        start_task("scene.open", {{"path", cymcp::path_utf8(job_project)}}, "Project recovery");
    }

    void recovery_prompt() {
        if (!recovery_shown && !recovery.offers.empty()) {
            ImGui::OpenPopup("Recover unsaved work");
            recovery_shown = true;
        }
        ImGui::SetNextWindowSize({520, 0}, ImGuiCond_Appearing);
        if (!ImGui::BeginPopupModal("Recover unsaved work", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) return;
        section_title("MeshShade closed before these changes were saved");
        ImGui::TextWrapped("Restoring opens a copy. Your project files are unchanged until you save.");
        ImGui::Spacing();
        const bool busy = file_job.valid() || modified();
        for (std::size_t i = 0; i < recovery.offers.size(); ++i) {
            const auto& offer = recovery.offers[i];
            ImGui::PushID(offer.id.c_str());
            ImGui::TextUnformatted(offer.name.c_str());
            const auto saved = static_cast<std::time_t>(offer.saved_at);
            std::array<char, 64> when{};
            if (const auto* local = std::localtime(&saved)) std::strftime(when.data(), when.size(), "%Y-%m-%d %H:%M", local);
            label((std::string(when.data()) + (offer.project.empty() ? "" : " · " + offer.project)).c_str());
            ImGui::BeginDisabled(busy);
            const bool accept = cyui::primaryButton("Restore", {90, 31}) ||
                (i == 0 && !busy && ImGui::IsKeyPressed(ImGuiKey_Enter, false));
            ImGui::EndDisabled();
            ImGui::SameLine();
            const bool discard = cyui::ghostButton("Discard copy", {120, 31});
            ImGui::PopID();
            if (accept) {
                restore(i);
                ImGui::CloseCurrentPopup();
                break;
            }
            if (discard) {
                recovery.discard(i);
                break;
            }
        }
        if (modified()) label("Save the current project before restoring another one.");
        ImGui::Spacing();
        if (recovery.offers.empty() || cyui::ghostButton("Later", {76, 31}) || ImGui::IsKeyPressed(ImGuiKey_Escape))
            ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
    }

    void welcome_screen(const ViewRect& view) {
        panel("##start", {view.x, view.y}, {view.width, view.height}, ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoScrollbar);
        const auto& p = cyui::palette();
        auto* draw = ImGui::GetWindowDrawList();
        draw->AddRectFilledMultiColor({view.x, view.y}, {view.x + view.width, view.y + view.height},
            p.bg1, cyui::alpha(p.bg0, .98f), p.bg0, cyui::alpha(p.bg0, .88f));
        const float width = std::min(view.width - 76, 890.f);
        const float left = (view.width - width) * .5f;
        const float top = std::max(27.f, view.height * .17f);
        const float first = width * .43f;
        ImGui::SetCursorPos({left, top});
        ImGui::BeginGroup();
        const auto mark = ImGui::GetCursorScreenPos();
        draw->AddRectFilled(mark, {mark.x + 54, mark.y + 54}, p.bg3, 11);
        draw_icon(*draw, Icon::brand, {mark.x + 27, mark.y + 27}, p.accent, 35);
        ImGui::Dummy({54, 60});
        ImGui::PushFont(cyui::boldFont(), 40);
        ImGui::TextUnformatted("Projects");
        ImGui::PopFont();
        ImGui::Dummy({1, 7});
        ImGui::BeginDisabled(file_job.valid());
        if (cyui::primaryButton("New project", {155, 39})) request_project(ProjectAction::fresh);
        ImGui::SameLine(0, 8);
        if (cyui::ghostButton("Open project", {132, 39})) request_project(ProjectAction::open);
        ImGui::EndDisabled();
        ImGui::EndGroup();

        const float column = left + first + 24;
        draw->AddLine({view.x + column - 24, view.y + top},
                      {view.x + column - 24, view.y + std::min(top + 520, view.height - 32)},
                      p.lineStrong);
        ImGui::SetCursorPos({column, top});
        ImGui::BeginChild("project-choices", {left + width - column, std::max(220.f, view.height - top - 24)});
        const auto row = [&](const char* name, const char* subtitle, Icon icon) {
            const auto point = ImGui::GetCursorScreenPos();
            const bool clicked = ImGui::Selectable("##project", false, 0, {0, 47});
            const auto max = ImGui::GetItemRectMax();
            auto* list = ImGui::GetWindowDrawList();
            list->PushClipRect(point, max, true);
            list->AddRectFilled({point.x + 2, point.y + 7}, {point.x + 34, point.y + 39}, p.bg3, 6);
            draw_icon(*list, icon, {point.x + 18, point.y + 23}, p.accent, 18);
            list->AddText(cyui::boldFont(), 16, {point.x + 45, point.y + 4}, p.text, name);
            list->AddText(cyui::uiFont(), 13, {point.x + 45, point.y + 25}, p.textFaint, subtitle);
            list->PopClipRect();
            return clicked;
        };
        if (!recent_projects.empty()) {
            section_title("Recent");
            for (std::size_t i = 0; i < recent_projects.size(); ++i) {
                ImGui::PushID(static_cast<int>(i));
                const auto& path = recent_projects[i];
                const auto name = cymcp::path_utf8(path.stem());
                const auto parent = cymcp::path_utf8(path.parent_path());
                if (row(name.c_str(), parent.c_str(), Icon::cube)) request_project(ProjectAction::open, path);
                ImGui::PopID();
            }
            ImGui::Spacing();
            ImGui::Separator();
        }
        section_title("Sample projects");
        struct Sample { const char* name; const char* type; const char* path; Icon icon; };
        constexpr Sample samples[]{
            {"Vent grille", "Live modelling modifier stack", "Modeling/Vent-grille.meshshade", Icon::cube},
            {"Surface cage", "Manual surface retopology", "Modeling/Surface-cage.meshshade", Icon::face},
            {"Flex arm", "Armature, skin weights and animated joints", "Animation/Flex-arm.meshshade", Icon::orbit},
            {"Rotor housing", "Component editing and Blender tools", "Model/Rotor-housing.meshshade", Icon::cube},
            {"Rotor test", "Transform animation and keyframes", "Animation/Rotor-test.meshshade", Icon::orbit},
            {"Sculpt study", "Multiresolution sculpting", "Sculpt/Sculpt-study.meshshade", Icon::clay},
            {"Studio", "Modeling, sculpture and materials", "Studio.meshshade", Icon::cube},
            {"Aster", "Layered PBR paint and split UV tools", "Paint/Aster.meshshade", Icon::brush},
            {"Constrained plate", "Parametric CAD", "Engineering/Constrained-plate.meshshade", Icon::sketch},
            {"Workshop", "Architecture and IFC", "Engineering/Workshop.meshshade", Icon::cube},
            {"Procedural courtyard", "Geometry nodes", "Procedural/Procedural-Courtyard.meshshade", Icon::graph},
            {"Enamel", "PBR paint and tangent-space relief", "Paint/Enamel.meshshade", Icon::clay},
            {"Dynamics lab", "Rigid bodies, cloth and contact paint", "Physics/Dynamics-lab.meshshade", Icon::graph},
            {"Liquid lab", "Mantaflow liquid surface", "Fluids/Liquid-lab.meshshade", Icon::cube},
            {"Smoke and fire", "Baked gas density surface", "Fluids/Fire-lab.meshshade", Icon::inflate},
        };
        int available = 0;
        for (const auto& sample : samples) {
            const auto path = examples_dir / sample.path;
            std::error_code ignored;
            if (!std::filesystem::is_regular_file(path, ignored)) continue;
            ++available;
            ImGui::PushID(sample.path);
            if (row(sample.name, sample.type, sample.icon)) request_project(ProjectAction::open, path);
            ImGui::PopID();
        }
        if (!available && row("Study scene", "Box and trefoil", Icon::cube)) request_project(ProjectAction::demo);
        ImGui::EndChild();
        ImGui::End();
    }

    void file_drop(const char* filename) {
        if (file_job.valid()) return;
        auto path = path_of(filename);
        auto extension = path.extension().string();
        std::transform(extension.begin(), extension.end(), extension.begin(),
                       [](unsigned char value) { return static_cast<char>(std::tolower(value)); });
        if (extension == ".meshshade") {
            request_project(ProjectAction::open, std::move(path));
            return;
        }
        FileAction action = FileAction::none;
        if (extension == ".ifc") action = FileAction::import_ifc;
        else if (extension == ".step" || extension == ".stp") action = FileAction::import_step;
        else if (extension == ".blend" || extension == ".gltf" || extension == ".glb" || extension == ".obj" ||
                 extension == ".ply" || extension == ".stl" || extension == ".fbx") action = FileAction::import_mesh;
        if (action == FileAction::none) {
            error = "Unsupported file type";
            return;
        }
        const auto command = file_command(action);
        start_task(command.tool, {{"path", cymcp::path_utf8(path)}}, command.title);
        welcome = false;
    }
