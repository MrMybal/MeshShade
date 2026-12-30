cmake_minimum_required(VERSION 3.24)
set(MESHSHADE_VERSION "0.19.0" CACHE STRING "MeshShade release version")
project(MeshShade VERSION "${MESHSHADE_VERSION}" LANGUAGES C CXX)

if(MSVC AND CMAKE_GENERATOR MATCHES "Ninja")
    include(cmake/MsvcNinjaDependencies.cmake)
endif()

include(FetchContent)
include(CTest)

option(MESHSHADE_DESKTOP "Build the Vulkan desktop editor" ON)
option(MESHSHADE_RADIAL_LAYOUT "Include the optional v3 station layout in the CLI and editor" ON)
option(MESHSHADE_HTTP "Enable loopback automation for the desktop editor" ON)
option(MESHSHADE_AI "Build the local design assistant" ${MESHSHADE_HTTP})
option(MESHSHADE_APP_LOCAL_CRT "Install the redistributable MSVC runtime with the Windows binaries" OFF)
set(MESHSHADE_SHADERIXEL_DIR "" CACHE PATH "Optional Shaderixel checkout (local Slang compiler)")
set(MESHSHADE_CYVEYL_SOURCE_DIR "" CACHE PATH "Optional Cyveyl 2.4 source tree for the viewport and PNG exports")
set(MESHSHADE_PYTHON_RUNTIME "" CACHE PATH "Optional embeddable Python runtime directory")
set(MESHSHADE_PYTHON_PACKAGES "" CACHE PATH "Optional worker packages directory produced by pip --target")

function(meshshade_source name repository revision local_path)
    string(TOUPPER "${name}" upper)
    set(default "")
    if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/${local_path}")
        get_filename_component(default "${CMAKE_CURRENT_SOURCE_DIR}/${local_path}" ABSOLUTE)
    endif()
    set("FETCHCONTENT_SOURCE_DIR_${upper}" "${default}" CACHE PATH "Local ${name} sources")
    FetchContent_Declare(${name}
        URL "https://github.com/${repository}/archive/${revision}.tar.gz"
        SOURCE_SUBDIR "_meshshade_no_subdirectory")
    FetchContent_MakeAvailable(${name})
    set("${name}_SOURCE_DIR" "${${name}_SOURCE_DIR}" PARENT_SCOPE)
endfunction()

meshshade_source(cymcpsdk MrMybal/CyMCPSDK 35d2d4fd85982d3d0ba278594e85fa37f325b4f2 ../CyMCPSDK)
meshshade_source(glm g-truc/glm 8d1fd52e5ab5590e2c81768ace50c72bae28f2ed ../Cyngine/third_party/_deps/glm)
meshshade_source(stb nothings/stb 9600522de53973336fa033a289858a4354cbb04c ../Cyngine/third_party/_deps/stb)
set(CYMCP_BUILD_HTTP ${MESHSHADE_HTTP})
set(CYMCP_BUILD_PLATFORM ON)
set(CYMCP_BUILD_MCP ON)
set(CYMCP_BUILD_AI ${MESHSHADE_AI})
set(CYMCP_BUILD_LOCAL OFF)
set(CYMCP_BUILD_EXAMPLES OFF)
set(CYMCP_BUILD_TESTS OFF)
add_subdirectory("${cymcpsdk_SOURCE_DIR}" "${CMAKE_BINARY_DIR}/deps/cymcpsdk" EXCLUDE_FROM_ALL)

add_library(meshshade_sdk STATIC src/animation.cpp src/bim.cpp src/bevel.cpp src/automation.cpp src/boolean.cpp src/exact_cut.cpp src/contacts.cpp src/native_exchange.cpp src/parameter_docs.cpp src/uv_unwrap.cpp src/revolve.cpp
    src/geometry.cpp src/graph.cpp src/graph_operators.cpp src/modifiers.cpp src/plan.cpp src/facility.cpp src/freight.cpp
    src/character_fit.cpp src/cydna_export.cpp src/image.cpp src/morph.cpp src/face.cpp src/face_seat.cpp src/photo.cpp src/photo_fit.cpp src/preview.cpp src/raster.cpp src/smooth_field.cpp src/mesh_file.cpp src/paint.cpp src/physics.cpp src/plugins.cpp src/retopology.cpp src/rig.cpp src/session.cpp src/shaderixel_bake.cpp src/surface.cpp src/surface_report.cpp
    src/textures.cpp src/production.cpp src/topology.cpp src/workflow.cpp src/sweep.cpp src/edge_wear.cpp src/workers.cpp)
find_package(Threads REQUIRED)
add_library(meshshade_shaderixel_baker STATIC third_party/shaderixel/mesh/MeshBake.cpp)
target_compile_features(meshshade_shaderixel_baker PRIVATE cxx_std_20)
target_include_directories(meshshade_shaderixel_baker SYSTEM PUBLIC third_party/shaderixel)
target_link_libraries(meshshade_shaderixel_baker PRIVATE Threads::Threads)
add_library(meshshade_xatlas STATIC third_party/xatlas/xatlas.cpp)
target_include_directories(meshshade_xatlas SYSTEM PUBLIC third_party/xatlas)
target_compile_features(meshshade_xatlas PRIVATE cxx_std_17)
# xatlas reports __FILE__ in its diagnostics. Keep paths relative in distributed binaries.
if(MSVC AND CMAKE_CXX_COMPILER_ID STREQUAL "MSVC")
    target_compile_options(meshshade_xatlas PRIVATE "/d1trimfile:${PROJECT_SOURCE_DIR}/")
elseif(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(meshshade_xatlas PRIVATE "-fmacro-prefix-map=${PROJECT_SOURCE_DIR}/=")
endif()
target_link_libraries(meshshade_xatlas PRIVATE Threads::Threads)
add_library(MeshShade::SDK ALIAS meshshade_sdk)
target_compile_features(meshshade_sdk PUBLIC cxx_std_20)
target_include_directories(meshshade_sdk PUBLIC include)
target_include_directories(meshshade_sdk SYSTEM PUBLIC "${glm_SOURCE_DIR}")
target_include_directories(meshshade_sdk SYSTEM PRIVATE "${stb_SOURCE_DIR}")
target_link_libraries(meshshade_sdk PUBLIC CyMCP::Core PRIVATE CyMCP::Platform meshshade_shaderixel_baker meshshade_xatlas)
if(MESHSHADE_AI)
    if(NOT MESHSHADE_HTTP)
        message(FATAL_ERROR "MESHSHADE_AI requires MESHSHADE_HTTP")
    endif()
    meshshade_source(cymodelhub MrMybal/CyModelHub bda477b76f563fef6b02213fe630a87530399c9f ../CyModelHub)
    set(CYMODELHUB_BUILD_SERVICE OFF)
    set(CYMODELHUB_BUILD_APP OFF)
    set(CYMODELHUB_BUILD_TESTS OFF)
    add_subdirectory("${cymodelhub_SOURCE_DIR}" "${CMAKE_BINARY_DIR}/deps/cymodelhub" EXCLUDE_FROM_ALL)
    target_sources(meshshade_sdk PRIVATE src/session_ai.cpp)
    target_link_libraries(meshshade_sdk PRIVATE CyMCP::AI CyModelHub::Client)
    target_compile_definitions(meshshade_sdk PUBLIC MESHSHADE_HAS_AI)
endif()

add_executable(meshshade-cli src/cli.cpp)
target_link_libraries(meshshade-cli PRIVATE MeshShade::SDK CyMCP::MCP)
target_compile_definitions(meshshade-cli PRIVATE "MESHSHADE_VERSION=\"${MESHSHADE_VERSION}\"")
set_target_properties(meshshade-cli PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")

if(MESHSHADE_DESKTOP)
    include(cmake/Desktop.cmake)
    if(MESHSHADE_CYVEYL_SOURCE_DIR)
        include(cmake/Cyveyl.cmake)
    endif()
endif()

if(MESHSHADE_RADIAL_LAYOUT)
    # Keep project-specific generation out of MeshShade::SDK. Only the hosts
    # that request this format install its layout provider.
    add_library(meshshade_radial OBJECT extensions/radial/layout.cpp)
    target_link_libraries(meshshade_radial PRIVATE MeshShade::SDK)
    if(MSVC)
        target_compile_options(meshshade_radial PRIVATE /utf-8 /permissive- /W4)
        target_compile_definitions(meshshade_radial PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
    endif()
    foreach(host meshshade-cli meshshade meshshade-app)
        if(TARGET ${host})
            target_sources(${host} PRIVATE $<TARGET_OBJECTS:meshshade_radial>)
        endif()
    endforeach()
    if(TARGET meshshade-desktop)
        target_compile_definitions(meshshade-desktop PRIVATE MESHSHADE_RADIAL_LAYOUT)
    endif()
endif()

if(MSVC)
    # The unified operation registry instantiates more than 65k COFF sections on MSVC.
    set_property(SOURCE src/session.cpp APPEND PROPERTY COMPILE_OPTIONS /bigobj)
    foreach(target meshshade_sdk meshshade-cli meshshade meshshade-desktop meshshade-app)
        if(TARGET ${target})
            target_compile_options(${target} PRIVATE /W4 /permissive- /utf-8)
            target_compile_definitions(${target} PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN _CRT_SECURE_NO_WARNINGS)
        endif()
    endforeach()
endif()

set(meshshade_resources
    "${PROJECT_SOURCE_DIR}/scripts/reconstruction.py"
    "${PROJECT_SOURCE_DIR}/scripts/reconstruction_components.py"
    "${PROJECT_SOURCE_DIR}/scripts/reconstruction_engines.py"
    "${PROJECT_SOURCE_DIR}/scripts/reconstruction_scheduler.py"
    "${PROJECT_SOURCE_DIR}/scripts/unreal_instances.py"
    "${PROJECT_SOURCE_DIR}/scripts/unreal_assembly.py"
    "${PROJECT_SOURCE_DIR}/scripts/unreal_decals.py"
    "${PROJECT_SOURCE_DIR}/scripts/blender_materials.py"
    "${PROJECT_SOURCE_DIR}/scripts/blender_surface.py"
    "${PROJECT_SOURCE_DIR}/scripts/blender_tools.py"
    "${PROJECT_SOURCE_DIR}/scripts/meshshade_exchange.py"
    "${PROJECT_SOURCE_DIR}/scripts/blender_physics.py"
    "${PROJECT_SOURCE_DIR}/scripts/engineering_worker.py"
    "${PROJECT_SOURCE_DIR}/scripts/sketch_solver.py"
    "${PROJECT_SOURCE_DIR}/scripts/bim_exchange.py"
    "${PROJECT_SOURCE_DIR}/scripts/plugin_host.py"
    "${PROJECT_SOURCE_DIR}/scripts/meshshade_sdk.py"
    "${PROJECT_SOURCE_DIR}/assets/shaderixel-brass.json"
    ${shader_products})
add_custom_target(meshshade-resources ALL
    COMMAND ${CMAKE_COMMAND} -E make_directory "$<TARGET_FILE_DIR:meshshade-cli>/resources"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different ${meshshade_resources}
        "$<TARGET_FILE_DIR:meshshade-cli>/resources"
    COMMAND ${CMAKE_COMMAND} -E copy_directory "${PROJECT_SOURCE_DIR}/plugins"
        "$<TARGET_FILE_DIR:meshshade-cli>/resources/plugins"
    VERBATIM)
add_dependencies(meshshade-cli meshshade-resources)
if(TARGET meshshade)
    add_dependencies(meshshade-resources meshshade-shaders)
    add_dependencies(meshshade meshshade-resources)
    install(TARGETS meshshade RUNTIME DESTINATION bin)
endif()
if(TARGET meshshade-app)
    add_dependencies(meshshade-app meshshade-resources)
    install(TARGETS meshshade-app RUNTIME DESTINATION .)
endif()
install(TARGETS meshshade-cli RUNTIME DESTINATION bin)
if(UNIX)
    install(PROGRAMS scripts/meshshade-reconstruction-peer DESTINATION bin)
endif()
install(FILES ${meshshade_resources} DESTINATION bin/resources)
install(DIRECTORY unreal/MeshShadeLive DESTINATION Unreal PATTERN "__pycache__" EXCLUDE)
install(DIRECTORY unreal/MeshShadeUpdate DESTINATION Unreal PATTERN "__pycache__" EXCLUDE)
install(FILES scripts/unreal_instances.py DESTINATION Unreal/MeshShadeLive/Content/Python RENAME meshshade_instances.py)
install(DIRECTORY plugins/ DESTINATION bin/resources/plugins PATTERN "__pycache__" EXCLUDE)
if(MESHSHADE_PYTHON_RUNTIME)
    install(DIRECTORY "${MESHSHADE_PYTHON_RUNTIME}/" DESTINATION bin/resources/python)
endif()
if(MESHSHADE_PYTHON_PACKAGES)
    install(DIRECTORY "${MESHSHADE_PYTHON_PACKAGES}/" DESTINATION bin/resources/python-packages
        PATTERN "__pycache__" EXCLUDE
        REGEX "/numpy/([^/]+/)*tests(/|$)" EXCLUDE)
endif()
if(WIN32 AND MSVC AND MESHSHADE_APP_LOCAL_CRT)
    set(CMAKE_INSTALL_SYSTEM_RUNTIME_LIBS_SKIP TRUE)
    include(InstallRequiredSystemLibraries)
    if(CMAKE_INSTALL_SYSTEM_RUNTIME_LIBS)
        install(PROGRAMS ${CMAKE_INSTALL_SYSTEM_RUNTIME_LIBS} DESTINATION bin)
        if(TARGET meshshade-app)
            install(PROGRAMS ${CMAKE_INSTALL_SYSTEM_RUNTIME_LIBS} DESTINATION .)
        endif()
        if(MESHSHADE_PYTHON_RUNTIME)
            install(PROGRAMS ${CMAKE_INSTALL_SYSTEM_RUNTIME_LIBS} DESTINATION bin/resources/python)
        endif()
    endif()
endif()
install(FILES README.md README.fr.md VERSION.md VERSION.fr.md CHANGELOG.md LICENSE requirements-engineering.txt
    DESTINATION share/MeshShade)
install(DIRECTORY Documentation/ DESTINATION Documentation)
install(FILES third_party/shaderixel/NOTICE.md DESTINATION share/MeshShade/licenses RENAME Shaderixel.md)
if(MESHSHADE_AI)
    install(FILES "${cymodelhub_SOURCE_DIR}/LICENSE-MIT"
        DESTINATION share/MeshShade/licenses RENAME CyModelHub-Client.txt)
endif()
install(FILES .cyinstaller/LICENSE.engine DESTINATION share/MeshShade/licenses RENAME CyInstaller.txt)
install(FILES "${cymcpsdk_SOURCE_DIR}/LICENSE" DESTINATION share/MeshShade/licenses RENAME CyMCPSDK.txt)
install(FILES "${cymcpsdk_SOURCE_DIR}/third_party/nlohmann/LICENSE.MIT"
    DESTINATION share/MeshShade/licenses RENAME nlohmann-json.txt)
install(FILES "${cymcpsdk_SOURCE_DIR}/third_party/picosha2/LICENSE"
    DESTINATION share/MeshShade/licenses RENAME PicoSHA2.txt)
install(FILES "${glm_SOURCE_DIR}/copying.txt" DESTINATION share/MeshShade/licenses RENAME GLM.txt)
install(FILES "${stb_SOURCE_DIR}/LICENSE" DESTINATION share/MeshShade/licenses RENAME stb.txt)
install(FILES third_party/xatlas/LICENSE DESTINATION share/MeshShade/licenses RENAME xatlas.txt)
if(MESHSHADE_HTTP)
    install(FILES "${cymcpsdk_SOURCE_DIR}/third_party/httplib/LICENSE"
        DESTINATION share/MeshShade/licenses RENAME cpp-httplib.txt)
    install(FILES "${cymcpsdk_SOURCE_DIR}/third_party/curl/COPYING"
        DESTINATION share/MeshShade/licenses RENAME curl.txt)
endif()

if(BUILD_TESTING)
    add_executable(meshshade_fine_boundary tests/fine_boundary.cpp)
    target_compile_features(meshshade_fine_boundary PRIVATE cxx_std_20)
    target_include_directories(meshshade_fine_boundary PRIVATE src "${glm_SOURCE_DIR}")
    add_test(NAME meshshade_fine_boundary COMMAND meshshade_fine_boundary)
    set(MESHSHADE_CYDNA_SOURCE_DIR "" CACHE PATH "Optional CyDNA checkout for testing binary interoperability")
    if(MESHSHADE_CYDNA_SOURCE_DIR)
        add_subdirectory("${MESHSHADE_CYDNA_SOURCE_DIR}" "${CMAKE_BINARY_DIR}/deps/cydna" EXCLUDE_FROM_ALL)
        add_executable(meshshade_cydna_exchange tests/cydna_exchange.cpp)
        target_link_libraries(meshshade_cydna_exchange PRIVATE MeshShade::SDK CyDNA::Core)
        add_test(NAME meshshade_cydna_exchange COMMAND meshshade_cydna_exchange)
    endif()
    if(MESHSHADE_AI)
        add_executable(meshshade_modelhub_fixture tests/modelhub_completion_fixture.cpp)
        target_compile_features(meshshade_modelhub_fixture PRIVATE cxx_std_20)
        set_target_properties(meshshade_modelhub_fixture PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")
    endif()
    if(MESHSHADE_DESKTOP AND MESHSHADE_HTTP)
        add_executable(meshshade_mcp_probe tests/mcp_discovery_probe.cpp)
        target_link_libraries(meshshade_mcp_probe PRIVATE CyMCP::MCP)
        set_target_properties(meshshade_mcp_probe PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")
    endif()
    find_package(Python3 COMPONENTS Interpreter)
    if(Python3_Interpreter_FOUND)
        add_test(NAME meshshade_character
            COMMAND "${Python3_EXECUTABLE}" -B "${PROJECT_SOURCE_DIR}/tests/character_test.py"
                "$<TARGET_FILE:meshshade-cli>")
        if(DEFINED ENV{MESHSHADE_BLENDER})
            add_test(NAME meshshade_character_exchange
                COMMAND "${Python3_EXECUTABLE}" -B "${PROJECT_SOURCE_DIR}/tests/character_test.py"
                    "$<TARGET_FILE:meshshade-cli>" --exchange)
            set_tests_properties(meshshade_character_exchange PROPERTIES
                ENVIRONMENT "MESHSHADE_BLENDER=$ENV{MESHSHADE_BLENDER}")
        endif()
        add_test(NAME meshshade_face_composer
            COMMAND "${Python3_EXECUTABLE}" -B "${PROJECT_SOURCE_DIR}/tests/face_composer_test.py"
                "$<TARGET_FILE:meshshade-cli>")
        add_test(NAME meshshade_photo
            COMMAND "${Python3_EXECUTABLE}" -B "${PROJECT_SOURCE_DIR}/tests/photo_test.py"
                "$<TARGET_FILE:meshshade-cli>")
        add_test(NAME meshshade_face_check
            COMMAND "${Python3_EXECUTABLE}" -B "${PROJECT_SOURCE_DIR}/tests/face_check_test.py"
                "$<TARGET_FILE:meshshade-cli>")
        add_test(NAME meshshade_unreal_update
            COMMAND "${Python3_EXECUTABLE}" -B "${PROJECT_SOURCE_DIR}/tests/unreal_update_test.py"
                "$<TARGET_FILE:meshshade-cli>")
        add_test(NAME meshshade_ai_tools
            COMMAND "${Python3_EXECUTABLE}" -B "${PROJECT_SOURCE_DIR}/tests/ai_tools.py"
                "$<TARGET_FILE:meshshade-cli>")
        # Renders only when the build includes the desktop renderer.
        add_test(NAME meshshade_assembly_checks
            COMMAND "${Python3_EXECUTABLE}" -B "${PROJECT_SOURCE_DIR}/tests/assembly_checks.py"
                $<TARGET_FILE:meshshade-cli>)
        add_test(NAME meshshade_modeling_checks
            COMMAND "${Python3_EXECUTABLE}" -B "${PROJECT_SOURCE_DIR}/tests/modeling_checks.py"
                "$<TARGET_FILE:meshshade-cli>")
        add_test(NAME meshshade_ai_images
            COMMAND "${Python3_EXECUTABLE}" -B "${PROJECT_SOURCE_DIR}/tests/ai_images.py"
                "$<TARGET_FILE:meshshade-cli>")
        add_test(NAME meshshade_mesh_regressions
            COMMAND "${Python3_EXECUTABLE}" -B "${PROJECT_SOURCE_DIR}/tests/mesh_regressions.py"
                "$<TARGET_FILE:meshshade-cli>")
        set_tests_properties(meshshade_mesh_regressions PROPERTIES SKIP_RETURN_CODE 77)
        add_test(NAME meshshade_plan
            COMMAND "${Python3_EXECUTABLE}" -B "${PROJECT_SOURCE_DIR}/tests/plan.py"
                "$<TARGET_FILE:meshshade-cli>")
        add_test(NAME meshshade_facility
            COMMAND "${Python3_EXECUTABLE}" -B "${PROJECT_SOURCE_DIR}/tests/facility.py"
                "$<TARGET_FILE:meshshade-cli>")
        if(MESHSHADE_RADIAL_LAYOUT)
            add_test(NAME meshshade_station
                COMMAND "${Python3_EXECUTABLE}" -B "${PROJECT_SOURCE_DIR}/tests/station.py"
                    "$<TARGET_FILE:meshshade-cli>")
            add_test(NAME meshshade_incremental
                COMMAND "${Python3_EXECUTABLE}" -B "${PROJECT_SOURCE_DIR}/tests/incremental.py"
                    "$<TARGET_FILE:meshshade-cli>")
        endif()
        add_test(NAME meshshade_layouts
            COMMAND "${Python3_EXECUTABLE}" -B "${PROJECT_SOURCE_DIR}/tests/layouts.py"
                "$<TARGET_FILE:meshshade-cli>")
        add_test(NAME meshshade_bay
            COMMAND "${Python3_EXECUTABLE}" -B "${PROJECT_SOURCE_DIR}/tests/bay.py"
                "$<TARGET_FILE:meshshade-cli>")
        if(NOT MESHSHADE_RADIAL_LAYOUT)
            set_tests_properties(meshshade_bay PROPERTIES ENVIRONMENT "MESHSHADE_TEST_NO_RADIAL=1")
        endif()
        add_test(NAME meshshade_project_regressions
            COMMAND "${Python3_EXECUTABLE}" -B "${PROJECT_SOURCE_DIR}/tests/project_regressions.py"
                "$<TARGET_FILE:meshshade-cli>")
        add_test(NAME meshshade_production_tools
            COMMAND "${Python3_EXECUTABLE}" -B "${PROJECT_SOURCE_DIR}/tests/production_tools_test.py"
                "$<TARGET_FILE:meshshade-cli>")
        add_test(NAME meshshade_reconstruction
            COMMAND "${Python3_EXECUTABLE}" -B "${PROJECT_SOURCE_DIR}/tests/reconstruction_test.py"
                "$<TARGET_FILE:meshshade-cli>")
        add_test(NAME meshshade_exchange_regressions
            COMMAND "${Python3_EXECUTABLE}" -B "${PROJECT_SOURCE_DIR}/tests/exchange_regressions.py"
                "$<TARGET_FILE:meshshade-cli>")
        # Without Blender or Pillow.
        set_tests_properties(meshshade_exchange_regressions PROPERTIES SKIP_REGULAR_EXPRESSION "skipped:")
        add_test(NAME meshshade_automation
            COMMAND "${Python3_EXECUTABLE}" "${PROJECT_SOURCE_DIR}/tests/automation.py"
                "$<TARGET_FILE:meshshade-cli>")
        if(MESHSHADE_DESKTOP)
            add_test(NAME meshshade_visit
                COMMAND "${Python3_EXECUTABLE}" -B "${PROJECT_SOURCE_DIR}/tests/visit.py"
                    "$<TARGET_FILE:meshshade>")
        endif()
        if(MESHSHADE_DESKTOP AND MESHSHADE_HTTP)
            add_test(NAME meshshade_desktop_regressions
                COMMAND "${Python3_EXECUTABLE}" -B "${PROJECT_SOURCE_DIR}/tests/desktop_regressions.py"
                    "$<TARGET_FILE:meshshade>")
            set_tests_properties(meshshade_desktop_regressions PROPERTIES RUN_SERIAL TRUE TIMEOUT 300 SKIP_RETURN_CODE 77)
            if(NOT MESHSHADE_RADIAL_LAYOUT)
                set_tests_properties(meshshade_desktop_regressions PROPERTIES ENVIRONMENT "MESHSHADE_TEST_NO_RADIAL=1")
            endif()
        endif()
    endif()
endif()
