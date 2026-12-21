// SPDX-License-Identifier: GPL-3.0-or-later

std::optional<std::string> choose_file(HWND owner, FileAction action, const char* initial) {
    using Microsoft::WRL::ComPtr;
    const HRESULT apartment = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    if (FAILED(apartment) && apartment != RPC_E_CHANGED_MODE)
        throw std::runtime_error("Could not initialize the Windows file picker");
    struct ReleaseApartment {
        bool active;
        ~ReleaseApartment() { if (active) CoUninitialize(); }
    } release{SUCCEEDED(apartment)};
    const bool folder = action == FileAction::bake_detail ||
        action == FileAction::export_decals || action == FileAction::shaderixel_maps || action == FileAction::paint_export;
    const bool save = action == FileAction::save || action == FileAction::export_mesh ||
        action == FileAction::export_step || action == FileAction::export_ifc || action == FileAction::export_plan ||
        action == FileAction::render_png || action == FileAction::bake_maps ||
        action == FileAction::save_coating || action == FileAction::unreal_instances || action == FileAction::link_unreal;
    ComPtr<IFileDialog> dialog;
    const auto check = [](HRESULT result) {
        if (FAILED(result)) throw std::runtime_error("The Windows file picker could not open the selected location");
    };
    check(CoCreateInstance(save ? CLSID_FileSaveDialog : CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER,
                           IID_PPV_ARGS(dialog.GetAddressOf())));
    FILEOPENDIALOGOPTIONS flags{};
    check(dialog->GetOptions(&flags));
    check(dialog->SetOptions(flags | FOS_NOCHANGEDIR | FOS_FORCEFILESYSTEM |
                             (folder ? FOS_PICKFOLDERS : save ? FOS_OVERWRITEPROMPT : FOS_FILEMUSTEXIST)));
    if (!folder) {
        COMDLG_FILTERSPEC filter{L"MeshShade projects", L"*.meshshade"};
        const wchar_t* extension = L"meshshade";
        switch (action) {
        case FileAction::import_mesh:
            filter = {L"3D models", L"*.blend;*.glb;*.gltf;*.obj;*.stl;*.ply;*.fbx"};
            break;
        case FileAction::export_mesh:
            filter = {L"3D models", L"*.obj;*.blend;*.glb;*.gltf;*.fbx;*.stl;*.ply"};
            extension = L"obj";
            break;
        case FileAction::import_step:
        case FileAction::export_step:
            filter = {L"STEP models", L"*.step;*.stp"};
            extension = L"step";
            break;
        case FileAction::import_ifc:
        case FileAction::export_ifc:
            filter = {L"IFC models", L"*.ifc"};
            extension = L"ifc";
            break;
        case FileAction::export_plan:
            filter = {L"SVG plans", L"*.svg"};
            extension = L"svg";
            break;
        case FileAction::place_mesh:
        case FileAction::place_projector:
        case FileAction::use_decal:
        case FileAction::replace_decal:
            filter = {L"RGBA PNG or decal preset", L"*.png;*.json"};
            break;
        case FileAction::height_map:
        case FileAction::render_png:
        case FileAction::bake_maps:
            filter = {L"PNG images", L"*.png"};
            extension = L"png";
            break;
        case FileAction::link_sxl:
            filter = {L"Shaderixel coating", L"*.sxl"};
            break;
        case FileAction::material:
            filter = {L"Shaderixel layers or coatings", L"*.json;*.sxl"};
            break;
        case FileAction::save_coating:
        case FileAction::link_unreal:
        case FileAction::unreal_instances:
            filter = {L"JSON", L"*.json"};
            extension = L"json";
            break;
        default: break;
        }
        check(dialog->SetFileTypes(1, &filter));
        if (save) {
            check(dialog->SetDefaultExtension(extension));
            if (initial[0]) check(dialog->SetFileName(path_of(initial).filename().c_str()));
        }
    }
    const auto shown = dialog->Show(owner);
    if (shown == HRESULT_FROM_WIN32(ERROR_CANCELLED)) return {};
    check(shown);
    ComPtr<IShellItem> result;
    check(dialog->GetResult(result.GetAddressOf()));
    PWSTR name = nullptr;
    check(result->GetDisplayName(SIGDN_FILESYSPATH, &name));
    const std::unique_ptr<wchar_t, decltype(&CoTaskMemFree)> path(name, CoTaskMemFree);
    return cymcp::path_utf8(std::filesystem::path(path.get()));
}
