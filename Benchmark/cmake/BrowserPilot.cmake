# 4.0.22 also trips the LLVM inliner crash handled for 4.0.23 by FlowUiBrowser.cmake.
# Scope the workaround to one translation unit in this benchmark build.
if(EMSCRIPTEN_VERSION VERSION_EQUAL "4.0.22")
    set_property(SOURCE "${BENCH_FLOWUI_SOURCE}/src/FlowUi/Private/Providers/storage/flowStorage/FlowStorageSystem.cpp"
        TARGET_DIRECTORY flowui APPEND PROPERTY COMPILE_OPTIONS -fno-inline-functions)
endif()

# Freeze the short page run from the same manifest as the desktop pilot.
set(protocolFile "${CMAKE_CURRENT_SOURCE_DIR}/Protocols/protocols.json")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${protocolFile}")
file(READ "${protocolFile}" protocols)
file(READ "${manifestFile}" manifest)
string(JSON firstLoad GET "${manifest}" levels 0)
string(JSON secondLoad GET "${manifest}" levels 1)
string(JSON seed GET "${manifest}" seed)
string(JSON warmup GET "${protocols}" protocols smoke warmupFrames)
string(JSON intervals GET "${protocols}" protocols smoke intervals)
foreach(setting IN ITEMS firstLoad secondLoad seed warmup intervals)
    if(NOT "${${setting}}" MATCHES "^[0-9]+$")
        message(FATAL_ERROR "Invalid browser pilot setting ${setting}")
    endif()
endforeach()
if(NOT firstLoad GREATER 0 OR NOT secondLoad GREATER firstLoad OR secondLoad GREATER 4096
   OR intervals LESS 1 OR intervals GREATER 1200 OR warmup GREATER 120 OR seed GREATER 4294967295)
    message(FATAL_ERROR "Browser pilot exceeds the workload limits")
endif()
file(CONFIGURE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/generated/BrowserPilot.hpp" CONTENT
"#pragma once
namespace bench::browserPilot {
inline constexpr unsigned loads[]{@firstLoad@u, @secondLoad@u};
inline constexpr unsigned seed=@seed@u, warmup=@warmup@u, intervals=@intervals@u;
}
" @ONLY)
