# Adapted from Shaderixel's CMakeLists.txt (GPL-3.0-or-later).
# Ninja must match cl's actual /showIncludes prefix even when MSVC is localized.
set(CMAKE_CXX_SCAN_FOR_MODULES OFF)
foreach(language C CXX)
    set(CMAKE_${language}_COMPILER_LAUNCHER
        "${CMAKE_COMMAND}" -E env VSLANG=1033 ${CMAKE_${language}_COMPILER_LAUNCHER})
endforeach()

set(probe "${CMAKE_CURRENT_BINARY_DIR}/CMakeFiles/MeshShadeIncludeProbe")
file(MAKE_DIRECTORY "${probe}")
file(WRITE "${probe}/Header.h" "// Dependency probe\n")
file(WRITE "${probe}/Probe.cpp" "#include \"Header.h\"\n")
execute_process(COMMAND "${CMAKE_COMMAND}" -E env VSLANG=1033 "${CMAKE_CXX_COMPILER}"
    /nologo /showIncludes /c "/Fo${probe}/Probe.obj" "${probe}/Probe.cpp"
    OUTPUT_VARIABLE output ERROR_VARIABLE errors RESULT_VARIABLE status ENCODING NONE)
if(NOT status EQUAL 0)
    message(FATAL_ERROR "Cannot detect MSVC dependency output: ${errors}")
endif()
string(REGEX MATCH "[^\r\n]*[A-Za-z]:[/\\\\][^\r\n]*Header\\.h" include_line "${output}\n${errors}")
if(NOT include_line)
    message(FATAL_ERROR "MSVC /showIncludes did not report the probe header")
endif()
string(REGEX REPLACE "[A-Za-z]:[/\\\\].*$" "" CMAKE_CL_SHOWINCLUDES_PREFIX "${include_line}")
