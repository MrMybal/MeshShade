meshshade_source(cyui MrMybal/CyUI 1e9ed1f5fb6981fb54644184766c44a3cb93691e ../CyImgui_Interface)
meshshade_source(imgui ocornut/imgui b916186e66aa3c02b72c6ca17455516512ed8049 ../Cyngine/third_party/_deps/imgui)
meshshade_source(glfw glfw/glfw d9d6f0f1f967807ffade6598ea9a631ebaf37a56 ../Cyngine/third_party/_deps/glfw)
meshshade_source(vulkan_headers KhronosGroup/Vulkan-Headers b26454f3ccd67e704117a39295fa13935fd3804c ../Cyngine/third_party/_deps/vulkan_headers)
meshshade_source(volk zeux/volk b8f91c03139cbfc8bc3803d4c40d099c33f9d3f7 ../Cyngine/third_party/_deps/volk)

set(GLFW_BUILD_EXAMPLES OFF)
set(GLFW_BUILD_TESTS OFF)
set(GLFW_BUILD_DOCS OFF)
set(GLFW_INSTALL OFF)
add_subdirectory("${glfw_SOURCE_DIR}" "${CMAKE_BINARY_DIR}/deps/glfw" EXCLUDE_FROM_ALL)
set(VULKAN_HEADERS_INSTALL_DIR "${vulkan_headers_SOURCE_DIR}")
add_subdirectory("${volk_SOURCE_DIR}" "${CMAKE_BINARY_DIR}/deps/volk" EXCLUDE_FROM_ALL)

add_library(meshshade_imgui STATIC
    "${imgui_SOURCE_DIR}/imgui.cpp"
    "${imgui_SOURCE_DIR}/imgui_draw.cpp"
    "${imgui_SOURCE_DIR}/imgui_tables.cpp"
    "${imgui_SOURCE_DIR}/imgui_widgets.cpp"
    "${imgui_SOURCE_DIR}/backends/imgui_impl_glfw.cpp"
    "${imgui_SOURCE_DIR}/backends/imgui_impl_vulkan.cpp")
target_include_directories(meshshade_imgui PUBLIC "${imgui_SOURCE_DIR}" "${imgui_SOURCE_DIR}/backends")
target_link_libraries(meshshade_imgui PRIVATE glfw volk::volk)
target_compile_definitions(meshshade_imgui PUBLIC IMGUI_IMPL_VULKAN_USE_VOLK)

set(CYUI_BUILD_DEMO OFF)
set(CYUI_BUILD_GALLERY OFF)
set(CYUI_BUILD_AUDIO OFF)
set(CYUI_IMGUI_TARGET meshshade_imgui)
set(CYUI_MODULES Nodes)
add_subdirectory("${cyui_SOURCE_DIR}" "${CMAKE_BINARY_DIR}/deps/cyui" EXCLUDE_FROM_ALL)

if(NOT MESHSHADE_SHADERIXEL_DIR AND IS_DIRECTORY "${PROJECT_SOURCE_DIR}/../Shaderixel")
    set(MESHSHADE_SHADERIXEL_DIR "${PROJECT_SOURCE_DIR}/../Shaderixel")
endif()
find_program(SLANGC_EXECUTABLE NAMES slangc HINTS "${MESHSHADE_SHADERIXEL_DIR}/external/slang/bin"
    REQUIRED)
set(shader_products)
set(viewport_shader_includes
    "${PROJECT_SOURCE_DIR}/shaders/pbr_maps.slang"
    "${PROJECT_SOURCE_DIR}/shaders/pbr_lighting.slang"
    "${PROJECT_SOURCE_DIR}/shaders/lights.slang"
    "${PROJECT_SOURCE_DIR}/shaders/parallax.slang"
    "${PROJECT_SOURCE_DIR}/shaders/material_layers.slang"
    "${PROJECT_SOURCE_DIR}/shaders/shaderixel_masks.slang")
foreach(shader viewport path_preview)
    foreach(stage vertex fragment)
        set(output "${CMAKE_CURRENT_BINARY_DIR}/${shader}-${stage}.spv")
        add_custom_command(OUTPUT "${output}"
            COMMAND "${SLANGC_EXECUTABLE}" "${PROJECT_SOURCE_DIR}/shaders/${shader}.slang"
                -target spirv -profile spirv_1_3 -matrix-layout-column-major -entry ${stage}Main
                -fvk-use-entrypoint-name -o "${output}"
            DEPENDS "${PROJECT_SOURCE_DIR}/shaders/${shader}.slang" ${viewport_shader_includes}
            VERBATIM)
        list(APPEND shader_products "${output}")
    endforeach()
endforeach()
set(ray_query_shader "${CMAKE_CURRENT_BINARY_DIR}/path_preview-rayquery.spv")
add_custom_command(OUTPUT "${ray_query_shader}"
    COMMAND "${SLANGC_EXECUTABLE}" "${PROJECT_SOURCE_DIR}/shaders/path_preview.slang"
        -target spirv -profile spirv_1_4 -matrix-layout-column-major -entry fragmentMain
        -DMS_HARDWARE_RAY_QUERY=1 -fvk-use-entrypoint-name -o "${ray_query_shader}"
    DEPENDS "${PROJECT_SOURCE_DIR}/shaders/path_preview.slang" ${viewport_shader_includes}
    VERBATIM)
list(APPEND shader_products "${ray_query_shader}")
foreach(backend bvh rayquery)
    set(output "${CMAKE_CURRENT_BINARY_DIR}/path_preview-progressive-${backend}.spv")
    set(profile spirv_1_3)
    set(definitions -DMS_ACCUMULATE=1)
    if(backend STREQUAL "rayquery")
        set(profile spirv_1_4)
        list(APPEND definitions -DMS_HARDWARE_RAY_QUERY=1)
    endif()
    add_custom_command(OUTPUT "${output}"
        COMMAND "${SLANGC_EXECUTABLE}" "${PROJECT_SOURCE_DIR}/shaders/path_preview.slang"
            -target spirv -profile ${profile} -matrix-layout-column-major -entry fragmentMain
            ${definitions} -fvk-use-entrypoint-name -o "${output}"
        DEPENDS "${PROJECT_SOURCE_DIR}/shaders/path_preview.slang" ${viewport_shader_includes}
        VERBATIM)
    list(APPEND shader_products "${output}")
endforeach()
set(denoise_shader "${CMAKE_CURRENT_BINARY_DIR}/denoise-compute.spv")
add_custom_command(OUTPUT "${denoise_shader}"
    COMMAND "${SLANGC_EXECUTABLE}" "${PROJECT_SOURCE_DIR}/shaders/denoise.slang"
        -target spirv -profile spirv_1_3 -entry computeMain -fvk-use-entrypoint-name -o "${denoise_shader}"
    DEPENDS "${PROJECT_SOURCE_DIR}/shaders/denoise.slang"
    VERBATIM)
list(APPEND shader_products "${denoise_shader}")
add_custom_target(meshshade-shaders DEPENDS ${shader_products})

add_library(meshshade-desktop STATIC src/desktop.cpp src/cyinstaller_update.cpp src/vulkan_viewport.cpp src/path_scene.cpp src/workspaces.cpp
    src/sketch_editor.cpp src/walk.cpp src/walk_sync.cpp src/walk_ui.cpp)
target_link_libraries(meshshade-desktop PUBLIC MeshShade::SDK PRIVATE CyMCP::MCP CyUI::Core CyUI::Nodes glfw volk::volk)
target_include_directories(meshshade-desktop SYSTEM PRIVATE "${stb_SOURCE_DIR}")
target_compile_definitions(meshshade-desktop PRIVATE GLFW_INCLUDE_NONE MESHSHADE_RELEASE_VERSION="${PROJECT_VERSION}")

add_executable(meshshade src/desktop_entry.cpp)
target_link_libraries(meshshade PRIVATE meshshade-desktop CyMCP::MCP)
set_target_properties(meshshade PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")
if(WIN32)
    target_link_libraries(meshshade-desktop PRIVATE comctl32 ole32 uuid shell32 shlwapi)
    configure_file(assets/meshshade.rc "${CMAKE_CURRENT_BINARY_DIR}/meshshade.rc" @ONLY)
    add_executable(meshshade-app WIN32 src/desktop_entry.cpp "${CMAKE_CURRENT_BINARY_DIR}/meshshade.rc")
    target_include_directories(meshshade-app PRIVATE "${PROJECT_SOURCE_DIR}/assets")
else()
    add_executable(meshshade-app src/desktop_entry.cpp)
endif()
target_link_libraries(meshshade-app PRIVATE meshshade-desktop CyMCP::MCP)
target_compile_definitions(meshshade-app PRIVATE MESHSHADE_APPLICATION=1)
set_target_properties(meshshade-app PROPERTIES OUTPUT_NAME "MeshShade" RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}")

install(FILES "${cyui_SOURCE_DIR}/LICENSE" DESTINATION share/MeshShade/licenses RENAME CyUI.txt)
install(FILES "${imgui_SOURCE_DIR}/LICENSE.txt" DESTINATION share/MeshShade/licenses RENAME Dear-ImGui.txt)
install(FILES "${glfw_SOURCE_DIR}/LICENSE.md" DESTINATION share/MeshShade/licenses RENAME GLFW.txt)
install(FILES "${volk_SOURCE_DIR}/LICENSE.md" DESTINATION share/MeshShade/licenses RENAME volk.txt)
install(FILES "${vulkan_headers_SOURCE_DIR}/LICENSE.md" DESTINATION share/MeshShade/licenses RENAME Vulkan-Headers.md)
install(DIRECTORY "${vulkan_headers_SOURCE_DIR}/LICENSES/" DESTINATION share/MeshShade/licenses/Vulkan-Headers)
