// SPDX-License-Identifier: GPL-3.0-or-later
    add("material.audit", "Check every material slot without changing the scene: image files found or missing, relief that a Shaderixel profile "
        "describes and the slot lacks, textures without UVs, and effects to rebuild in another program. "
        "Each issue names the object, the slot and, when possible, the call that fixes it.",
        true, {{"id", id_schema},
            {"include_hidden", {{"type", "boolean"}, {"description", "Also check hidden objects. Default true."}}},
            {"profiles", {{"type", "string"}, {"minLength", 1}, {"maxLength", 4096}, {"description",
                "Folder searched with its subfolders for .sxmat.json and .sxdecal.json profiles, matched by image content. "
                "Profiles beside the images are always read."}}},
            {"details", {{"type", "boolean"}, {"description", "List every slot, not only those with an issue or an effect to rebuild. Default false."}}}}, {},
        [this](const Json& params, const cymcp::CallContext& context) {
            const auto scene = snapshot();
            if (params.contains("id")) find_object(scene, params);
            SurfaceProfiles profiles;
            if (params.contains("profiles")) profiles.add_folder(path_of(params.at("profiles")), context.cancellation);
            Json slots = Json::array(), counts = Json::object();
            std::size_t objects = 0, checked = 0, matched = 0;
            std::map<std::string, bool> present;
            for (const auto& object : scene.objects) {
                if (params.contains("id") ? object.id != params.at("id") : !object.visible && !params.value("include_hidden", true)) continue;
                const auto& mesh = *effective_mesh(object);
                if (mesh.indices.empty()) continue;
                context.cancellation.check();
                ++objects;
                std::vector<bool> used(object.material_count());
                for (std::size_t face = 0; face < mesh.face_count(); ++face)
                    if (mesh.slot(face) < used.size()) used[mesh.slot(face)] = true;
                for (std::size_t slot = 0; slot < object.material_count(); ++slot) {
                    const auto& mat = object.material_at(slot);
                    ++checked;
                    Json issues = Json::array(), rebuild = Json::array(), textures = Json::object();
                    const Json target{{"id", object.id}, {"slot", slot}};
                    const auto issue = [&](const char* kind, std::string message, Json extra = Json()) {
                        counts[kind] = counts.value(kind, 0) + 1;
                        extra["kind"] = kind;
                        extra["message"] = std::move(message);
                        issues.push_back(std::move(extra));
                    };
                    const auto files = mat.texture_files ? *mat.texture_files : Json::object();
                    for (const auto& [channel, value] : files.items()) {
                        if (!value.is_string()) continue;
                        const auto file = value.get<std::string>();
                        const auto [entry, added] = present.try_emplace(file);
                        std::error_code ignored;
                        if (added) entry->second = std::filesystem::is_regular_file(path_of(file), ignored);
                        textures[channel] = {{"file", file}, {"found", entry->second}};
                        if (!entry->second) issue("missing_texture", channel + " points to a file that does not exist: " + file, {{"channel", channel}});
                    }
                    if (mat.unpainted_textures) for (std::size_t i = 0; i < TextureSet::layers; ++i)
                        if (textures.contains(TextureSet::names[i])) {
                            const auto& image = *mat.unpainted_textures->images[i];
                            textures[TextureSet::names[i]]["size"] = {image.width, image.height};
                        }
                    if (mat.texture_files && !mat.unpainted_textures && !issues.size())
                        issue("unreadable_texture", "The image files exist but at least one is not a readable PNG");
                    if (!files.empty() && used[slot] && !has_uv(mesh))
                        issue("no_uv", "The slot has textures and the mesh has no UV0", {{"fix", {{"tool", "mesh.unwrap"}, {"arguments", {{"id", object.id}}}}}});
                    if (!used[slot]) issue("unused_slot", "No face uses this slot", {{"fix", {{"tool", "material.remove"}, {"arguments", target}}}});
                    const auto* profile = profiles.find(files);
                    if (profile) {
                        ++matched;
                        const Json source{{"profile", cymcp::path_utf8(profile->file)}};
                        if (!profile->parallax.is_null() && (!files.contains("height") || mat.parallax.depth <= 0)) {
                            auto fix = target;
                            fix.update(profile->parallax);
                            fix["height"] = profile->maps.at("height");
                            auto extra = source;
                            extra["fix"] = {{"tool", "material.parallax"}, {"arguments", std::move(fix)}};
                            issue("relief_not_loaded", "The Shaderixel profile has active parallax, and this slot has " +
                                std::string(files.contains("height") ? "a height map with zero depth" : "no height map"), std::move(extra));
                        } else if (!profile->parallax.is_null() && std::abs(profile->parallax.at("depth").get<float>() - mat.parallax.depth) > 1e-5f) {
                            auto extra = source;
                            extra["profile_depth"] = profile->parallax.at("depth");
                            extra["depth"] = mat.parallax.depth;
                            issue("relief_differs", "The parallax depth is not the one of the Shaderixel profile", std::move(extra));
                        }
                        if (files.contains("normal") && profile->maps.contains("directx_normal") &&
                            files.value("directx_normal", false) != profile->maps.at("directx_normal").get<bool>() &&
                            path_of(files.at("normal")).filename() == path_of(profile->maps.at("normal")).filename())
                            issue("normal_convention", "The slot and the Shaderixel profile disagree on the green channel of the normal map", source);
                    } else if (files.contains("height") && mat.parallax.depth <= 0)
                        issue("relief_off", "The slot has a height map and a parallax depth of zero, so the relief is not drawn");
                    const auto effect = [&](const char* name, const char* reason) { rebuild.push_back({{"effect", name}, {"reason", reason}}); };
                    if (mat.parallax.depth > 0) effect("parallax", "Lost in FBX, OBJ, STL and PLY. A GLB stores it in extras.MeshShade.relief, that other programs ignore");
                    if (mat.shaderixel) effect("shaderixel_layers", "Drawn procedurally by MeshShade. Only the base color is exported. Bake it with material.bake_high_to_low");
                    if (mat.coating) effect("coating", "Flattened to PBR images. Its instance parameters stay in MeshShade, or in material.shaderixel_export");
                    if (object.decal && object.decal->target) effect("projected_decal", "Exported as a mesh patch. Use scene.export_decals to rebuild projectors");
                    if (mat.gltf && mat.gltf->contains("extensions"))
                        for (const auto& [name, unused] : mat.gltf->at("extensions").items()) effect(name.c_str(), "Kept in GLB only");
                    if (issues.empty() && rebuild.empty() && !params.value("details", false)) continue;
                    Json row({{"id", object.id}, {"object", object.name}, {"slot", slot}, {"material", mat.name}, {"textures", textures},
                              {"issues", issues}, {"rebuild", rebuild}});
                    if (mat.parallax.depth > 0) row["parallax"] = {{"depth", mat.parallax.depth}, {"min_steps", mat.parallax.min_steps}, {"max_steps", mat.parallax.max_steps}};
                    if (profile) row["profile"] = cymcp::path_utf8(profile->file);
                    slots.push_back(std::move(row));
                }
            }
            return Json{{"ok", counts.empty()}, {"objects", objects}, {"checked_slots", checked}, {"matched_profiles", matched},
                        {"profiles_read", profiles.library_size()}, {"issue_counts", counts}, {"slots", std::move(slots)}};
        });
