cmake_minimum_required(VERSION 3.25)

project(FlowUi VERSION 0.1.0 LANGUAGES CXX)

option(FLOWUI_INSTALL "Enable install rules" ON)
option(FLOWUI_BUILD_FONT_BAKER "Build FlowUi offline font baker tool" ON)
option(FLOWUI_ENABLE_RUNTIME_FONT_BAKING "Enable runtime TTF->MSDF atlas generation" OFF)
if(DEFINED FLOWUI_PUBLIC_VULKAN_INTEROP AND NOT DEFINED FLOWUI_VIEWPORT_INTEROP)
    set(FLOWUI_VIEWPORT_INTEROP "${FLOWUI_PUBLIC_VULKAN_INTEROP}" CACHE BOOL "Permit the selected renderer's native viewport extension")
endif()
option(FLOWUI_VIEWPORT_INTEROP "Permit the selected renderer's native viewport extension" ON)
set(FLOWUI_PUBLIC_VULKAN_INTEROP "${FLOWUI_VIEWPORT_INTEROP}" CACHE BOOL "Legacy alias of FLOWUI_VIEWPORT_INTEROP" FORCE)
option(FLOWUI_INCLUDE_ICON_MANAGER "Enable IconManager support (PlutoSVG)." ON)
option(FLOW_UI_DEV_MODE "Enable the modern FlowUi developer systems and APIs." OFF)
option(AGENTIC_WORKFLOW "Build FlowUi agentic workflow services and tools. Requires FLOW_UI_DEV_MODE." OFF)
if(AGENTIC_WORKFLOW AND NOT FLOW_UI_DEV_MODE)
    message(FATAL_ERROR "AGENTIC_WORKFLOW requires -DFLOW_UI_DEV_MODE=ON -DAGENTIC_WORKFLOW=ON.")
endif()
option(FLOW_UI_ENABLE_BAKED_CHANGES "Enable automatic compilation of baked FlowUi changes." ON)
set(FLOW_UI_DEV_CAPTURE_CLAY_DEFAULT ${FLOW_UI_DEV_MODE})
option(FLOW_UI_DEV_CAPTURE_CLAY
    "Capture Clay's post-layout element forest for developer tooling. Requires FLOW_UI_DEV_MODE."
    ${FLOW_UI_DEV_CAPTURE_CLAY_DEFAULT})
unset(FLOW_UI_DEV_CAPTURE_CLAY_DEFAULT)
set(FLOWUI_DEV_TIMING_LEVEL "2" CACHE STRING
    "Maximum compiled development CPU timing detail: 0=frame, 1=summary, 2=balanced, 3=deep.")
set_property(CACHE FLOWUI_DEV_TIMING_LEVEL PROPERTY STRINGS 0 1 2 3)
if(NOT FLOWUI_DEV_TIMING_LEVEL MATCHES "^[0-3]$")
    message(FATAL_ERROR "FLOWUI_DEV_TIMING_LEVEL must be 0, 1, 2, or 3.")
endif()
set(FLOWUI_DEV_MEMORY_LEVEL "2" CACHE STRING
    "Maximum compiled development memory detail: 0=disabled, 1=storage, 2=subsystems, 3=lifetimes, 4=deep.")
set_property(CACHE FLOWUI_DEV_MEMORY_LEVEL PROPERTY STRINGS 0 1 2 3 4)
if(NOT FLOWUI_DEV_MEMORY_LEVEL MATCHES "^[0-4]$")
    message(FATAL_ERROR "FLOWUI_DEV_MEMORY_LEVEL must be 0, 1, 2, 3, or 4.")
endif()
set(FLOWUI_DEV_ERROR_LEVEL "2" CACHE STRING
    "Maximum compiled development error detail: 0=disabled, 1=summary, 2=causal, 3=stack/state, 4=deep.")
set_property(CACHE FLOWUI_DEV_ERROR_LEVEL PROPERTY STRINGS 0 1 2 3 4)
if(NOT FLOWUI_DEV_ERROR_LEVEL MATCHES "^[0-4]$")
    message(FATAL_ERROR "FLOWUI_DEV_ERROR_LEVEL must be 0, 1, 2, 3, or 4.")
endif()
option(COMPILE_FSELI "Include the Flow Standard Element Library in FlowUi/Public/Core/application/Flow.hpp." ON)
set(FLOWUI_COMPILE_FSELI_ENABLED ${COMPILE_FSELI})
if(FLOW_UI_DEV_MODE AND NOT FLOWUI_COMPILE_FSELI_ENABLED)
    message(STATUS "FLOW_UI_DEV_MODE enables FSEL for this build.")
    set(FLOWUI_COMPILE_FSELI_ENABLED ON)
endif()
if(CMAKE_SOURCE_DIR STREQUAL PROJECT_SOURCE_DIR)
    set(FLOWUI_BUILD_TESTS_DEFAULT ON)
else()
    set(FLOWUI_BUILD_TESTS_DEFAULT OFF)
endif()
option(FLOWUI_BUILD_TESTS "Build FlowUi managed runtime verification targets." ${FLOWUI_BUILD_TESTS_DEFAULT})
option(
    FLOWUI_REQUIRE_VULKAN_TEST_DEVICE
    "Fail storage integration tests instead of skipping when no headless Vulkan device is available."
    OFF
)
unset(FLOWUI_BUILD_TESTS_DEFAULT)
set(FLOWUI_INCLUDE_ICON_MANAGER "${FLOWUI_INCLUDE_ICON_MANAGER}")
set(FLOWUI_GLFW_PROVIDER "auto" CACHE STRING "GLFW provider: auto, system, vendored")
set_property(CACHE FLOWUI_GLFW_PROVIDER PROPERTY STRINGS auto system vendored)

set(FLOWUI_PLATFORM_PROVIDER_HEADER "" CACHE STRING "Custom complete platform provider header; empty selects GLFW")
set(FLOWUI_PLATFORM_PROVIDER_TYPE "" CACHE STRING "Fully qualified custom platform provider type")
set(FLOWUI_ADDITIONAL_TRANSLATORS_HEADER "" CACHE STRING "Header defining an additional input translator pack")
set(FLOWUI_ADDITIONAL_TRANSLATORS_TYPE "" CACHE STRING "Fully qualified additional input translator pack type")
set(FLOWUI_STORAGE_SYSTEM_HEADER "" CACHE STRING "Custom complete storage system header; empty selects FlowStorageSystem")
set(FLOWUI_STORAGE_SYSTEM_TYPE "" CACHE STRING "Fully qualified custom storage system type")
foreach(domain IN ITEMS TEXT_LAYOUT FONT_MSDF ICON_RASTER)
    set(FLOWUI_${domain}_PROVIDER_HEADER "" CACHE STRING "Custom ${domain} provider header; empty selects the built-in")
    set(FLOWUI_${domain}_PROVIDER_TYPE "" CACHE STRING "Fully qualified custom ${domain} provider type")
endforeach()
foreach(selection IN ITEMS PLATFORM_PROVIDER ADDITIONAL_TRANSLATORS STORAGE_SYSTEM TEXT_LAYOUT_PROVIDER FONT_MSDF_PROVIDER ICON_RASTER_PROVIDER)
    if((FLOWUI_${selection}_HEADER STREQUAL "" AND NOT FLOWUI_${selection}_TYPE STREQUAL "") OR
       (FLOWUI_${selection}_TYPE STREQUAL "" AND NOT FLOWUI_${selection}_HEADER STREQUAL ""))
        message(FATAL_ERROR "FLOWUI_${selection}_HEADER and FLOWUI_${selection}_TYPE must both be set or both be empty.")
    endif()
    if(NOT FLOWUI_${selection}_HEADER STREQUAL "")
        if(FLOWUI_${selection}_HEADER MATCHES "[\";\n\r]" OR
           NOT FLOWUI_${selection}_TYPE MATCHES "^(::)?[A-Za-z_][A-Za-z_0-9]*(::[A-Za-z_][A-Za-z_0-9]*)*$")
            message(FATAL_ERROR "FLOWUI_${selection} requires a header spelling and a qualified C++ type name.")
        endif()
        set(FLOWUI_CONFIG_CUSTOM_${selection} 1)
    else()
        set(FLOWUI_CONFIG_CUSTOM_${selection} 0)
    endif()
endforeach()
set(FLOWUI_RENDERER_MANIFEST_HEADER "" CACHE STRING "Custom whole-build renderer manifest header; empty selects Vulkan")
set(FLOWUI_RENDERER_MANIFEST_TYPE "" CACHE STRING "Fully qualified custom renderer manifest type")
foreach(role IN ITEMS SERVICE RESOURCE_OPS FORWARD PLATFORM_BRIDGE)
    set(FLOWUI_RENDERER_${role}_HEADER "" CACHE STRING "Custom selected renderer ${role} header")
endforeach()
set(FLOWUI_CONFIG_CUSTOM_RENDERER 0)
if(NOT FLOWUI_RENDERER_MANIFEST_HEADER STREQUAL "")
    if(NOT FLOWUI_RENDERER_MANIFEST_TYPE MATCHES "^(::)?[A-Za-z_][A-Za-z_0-9]*(::[A-Za-z_][A-Za-z_0-9]*)*$")
        message(FATAL_ERROR "FLOWUI_RENDERER_MANIFEST_TYPE must name the selected coherent renderer manifest.")
    endif()
    foreach(role IN ITEMS SERVICE RESOURCE_OPS FORWARD PLATFORM_BRIDGE)
        if(FLOWUI_RENDERER_${role}_HEADER STREQUAL "")
            message(FATAL_ERROR "A custom renderer requires FLOWUI_RENDERER_${role}_HEADER; roles cannot independently fall back to Vulkan.")
        endif()
    endforeach()
    set(FLOWUI_CONFIG_CUSTOM_RENDERER 1)
elseif(NOT FLOWUI_RENDERER_MANIFEST_TYPE STREQUAL "")
    message(FATAL_ERROR "Renderer manifest header and type must both be supplied.")
else()
    foreach(role IN ITEMS SERVICE RESOURCE_OPS FORWARD PLATFORM_BRIDGE)
        if(NOT FLOWUI_RENDERER_${role}_HEADER STREQUAL "")
            message(FATAL_ERROR "A renderer role header requires a selected custom manifest.")
        endif()
    endforeach()
endif()
foreach(header IN ITEMS MANIFEST SERVICE RESOURCE_OPS FORWARD PLATFORM_BRIDGE)
    if(FLOWUI_RENDERER_${header}_HEADER MATCHES "[\";\n\r]")
        message(FATAL_ERROR "Renderer header spellings must not contain quotes, semicolons, or line breaks.")
    endif()
endforeach()
if(FLOWUI_CONFIG_CUSTOM_RENDERER)
    set(FLOWUI_RENDERER_VULKAN_VALUE 0)
else()
    set(FLOWUI_RENDERER_VULKAN_VALUE 1)
endif()
include(cmake/FlowUiRenderer.cmake)
include(cmake/FlowUiSelection.cmake)
include(cmake/FlowUiPlatformProvider.cmake)
include(cmake/FlowUiStorageSystem.cmake)
include(cmake/FlowUiContentProviders.cmake)
if(FLOWUI_CONFIG_CUSTOM_ICON_RASTER_PROVIDER AND NOT FLOWUI_INCLUDE_ICON_MANAGER)
    message(FATAL_ERROR "A custom icon raster provider requires FLOWUI_INCLUDE_ICON_MANAGER=ON.")
endif()
set(FLOWUI_CONFIG_DEFAULT_FONT_BAKING 0)
if(NOT FLOWUI_CONFIG_CUSTOM_FONT_MSDF_PROVIDER AND (FLOWUI_BUILD_FONT_BAKER OR FLOWUI_ENABLE_RUNTIME_FONT_BAKING))
    set(FLOWUI_CONFIG_DEFAULT_FONT_BAKING 1)
endif()
set(FLOWUI_NEEDS_DEFAULT_ICON 0)
if(FLOWUI_INCLUDE_ICON_MANAGER AND NOT FLOWUI_CONFIG_CUSTOM_ICON_RASTER_PROVIDER)
    set(FLOWUI_NEEDS_DEFAULT_ICON 1)
endif()

set(FLOWUI_RENDERER_PACKAGE_REQUIREMENTS "")
if(NOT FLOWUI_CONFIG_CUSTOM_RENDERER)
    string(APPEND FLOWUI_RENDERER_PACKAGE_REQUIREMENTS "find_dependency(Vulkan)\n")
else()
    get_property(FLOWUI_SELECTED_RENDERER_PACKAGES GLOBAL PROPERTY FLOWUI_RENDERER_PACKAGES)
    list(REMOVE_DUPLICATES FLOWUI_SELECTED_RENDERER_PACKAGES)
    foreach(package IN LISTS FLOWUI_SELECTED_RENDERER_PACKAGES)
        string(APPEND FLOWUI_RENDERER_PACKAGE_REQUIREMENTS "find_dependency(${package})\n")
    endforeach()
endif()

include(GNUInstallDirs)
set(FLOWUI_RESOURCE_SUBDIRECTORY "flowui" CACHE STRING "Resource pack directory name")
if(WIN32)
    set(FLOWUI_DEFAULT_RESOURCE_INSTALL "${CMAKE_INSTALL_BINDIR}/${FLOWUI_RESOURCE_SUBDIRECTORY}")
else()
    set(FLOWUI_DEFAULT_RESOURCE_INSTALL "${CMAKE_INSTALL_DATADIR}/${FLOWUI_RESOURCE_SUBDIRECTORY}")
endif()
set(FLOWUI_INSTALL_RESOURCE_DIRECTORY "${FLOWUI_DEFAULT_RESOURCE_INSTALL}" CACHE STRING "Installed resource pack destination")
include(cmake/FlowUiResources.cmake)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON CACHE BOOL "Generate compile_commands.json" FORCE)

# Default single-config generators (Ninja/Unix Makefiles) to optimized builds.
if(NOT CMAKE_CONFIGURATION_TYPES AND NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Release CACHE STRING "Build type" FORCE)
    set_property(CACHE CMAKE_BUILD_TYPE PROPERTY STRINGS Debug Release RelWithDebInfo MinSizeRel)
endif()

# Ensure release configurations use -O3 on GCC/Clang-like toolchains.
if(NOT MSVC)
    string(FIND " ${CMAKE_CXX_FLAGS_RELEASE} " " -O3 " FLOWUI_HAS_O3_RELEASE)
    if(FLOWUI_HAS_O3_RELEASE EQUAL -1)
        set(CMAKE_CXX_FLAGS_RELEASE "${CMAKE_CXX_FLAGS_RELEASE} -O3")
    endif()

    string(FIND " ${CMAKE_CXX_FLAGS_RELWITHDEBINFO} " " -O3 " FLOWUI_HAS_O3_RELWITHDEBINFO)
    if(FLOWUI_HAS_O3_RELWITHDEBINFO EQUAL -1)
        set(CMAKE_CXX_FLAGS_RELWITHDEBINFO "${CMAKE_CXX_FLAGS_RELWITHDEBINFO} -O3")
    endif()
endif()

if(FLOWUI_VIEWPORT_INTEROP)
    set(FLOWUI_VIEWPORT_INTEROP_VALUE 1)
else()
    set(FLOWUI_VIEWPORT_INTEROP_VALUE 0)
endif()
if(FLOWUI_VIEWPORT_INTEROP AND NOT FLOWUI_CONFIG_CUSTOM_RENDERER)
    set(FLOWUI_PUBLIC_VULKAN_INTEROP_VALUE 1)
else()
    set(FLOWUI_PUBLIC_VULKAN_INTEROP_VALUE 0)
endif()

if(FLOWUI_INCLUDE_ICON_MANAGER)
    set(FLOWUI_INCLUDE_ICON_MANAGER_VALUE 1)
else()
    set(FLOWUI_INCLUDE_ICON_MANAGER_VALUE 0)
endif()

if(FLOW_UI_DEV_MODE)
    set(FLOW_UI_DEV_MODE_VALUE 1)
else()
    set(FLOW_UI_DEV_MODE_VALUE 0)
endif()

set(FLOW_UI_AGENTIC_WORKFLOW_VALUE 0)
if(AGENTIC_WORKFLOW)
    set(FLOW_UI_AGENTIC_WORKFLOW_VALUE 1)
endif()

if(FLOW_UI_ENABLE_BAKED_CHANGES)
    set(FLOW_UI_HAS_BAKED_CHANGES_VALUE 1)
else()
    set(FLOW_UI_HAS_BAKED_CHANGES_VALUE 0)
endif()

if(FLOW_UI_DEV_CAPTURE_CLAY)
    set(FLOW_UI_DEV_CAPTURE_CLAY_VALUE 1)
else()
    set(FLOW_UI_DEV_CAPTURE_CLAY_VALUE 0)
endif()

if(FLOWUI_COMPILE_FSELI_ENABLED)
    set(COMPILE_FSELI_VALUE 1)
else()
    set(COMPILE_FSELI_VALUE 0)
endif()

# Compile with the target toolchain and dialect. Cross builds never run the probe.
include(CheckCXXSourceCompiles)
function(flowui_probe_result_backend)
    set(CMAKE_TRY_COMPILE_TARGET_TYPE STATIC_LIBRARY)
    check_cxx_source_compiles([=[
        #include <expected>
        #if !defined(__cpp_lib_expected) || __cpp_lib_expected < 202202L
        #error "Use the FlowUi fallback"
        #endif
        std::expected<void, int> value;
    ]=] FLOWUI_HAS_STD_EXPECTED)
    check_cxx_source_compiles([=[
        #include <functional>
        #include <memory>
        std::move_only_function<int()> callback = [value = std::make_unique<int>(1)] {
            return *value;
        };
    ]=] FLOWUI_HAS_MOVE_ONLY_FUNCTION)
    if(FLOWUI_HAS_MOVE_ONLY_FUNCTION)
        set(FLOWUI_STD_MOVE_ONLY_FUNCTION 1 PARENT_SCOPE)
    else()
        set(FLOWUI_STD_MOVE_ONLY_FUNCTION 0 PARENT_SCOPE)
    endif()
    if(FLOWUI_HAS_STD_EXPECTED)
        set(FLOWUI_STD_EXPECTED 1 PARENT_SCOPE)
    else()
        set(FLOWUI_STD_EXPECTED 0 PARENT_SCOPE)
    endif()
endfunction()
flowui_probe_result_backend()

# Link-time identity for construction across installed generated-header/library boundaries.
string(CONCAT FLOWUI_ABI_INPUT
    "resource-layout1;${CMAKE_SYSTEM_NAME};${CMAKE_SIZEOF_VOID_P};"
    "managed-run2;move-only-callback2;${FLOWUI_STD_MOVE_ONLY_FUNCTION};element-service1;execution1;renderer6;viewport5;platform3;"
    "native-viewport2;storage-bridge3;storage-contract6;storage12;resource-key1;packet4;common3;dev-observation1;policy1;"
    "${FLOWUI_EXECUTION_MANIFEST_HEADER};${FLOWUI_EXECUTION_MANIFEST_TYPE};${FLOWUI_EXECUTION_MODE};"
    "${FLOWUI_EXECUTION_OPTIONS_HEADER};${FLOWUI_EXECUTION_OPTIONS_TYPE};${FLOWUI_EXECUTION_OPTIONS_REVISION};"
    "${FLOWUI_PLATFORM_OPTIONS_HEADER};${FLOWUI_PLATFORM_OPTIONS_TYPE};${FLOWUI_PLATFORM_OPTIONS_REVISION};"
    "${FLOWUI_RENDERER_MANIFEST_HEADER};${FLOWUI_RENDERER_MANIFEST_TYPE};${FLOWUI_RENDERER_SERVICE_HEADER};"
    "${FLOWUI_RENDERER_RESOURCE_OPS_HEADER};${FLOWUI_RENDERER_FORWARD_HEADER};${FLOWUI_RENDERER_PLATFORM_BRIDGE_HEADER};"
    "${FLOWUI_PLATFORM_PROVIDER_HEADER};${FLOWUI_PLATFORM_PROVIDER_TYPE};${FLOWUI_STORAGE_SYSTEM_HEADER};${FLOWUI_STORAGE_SYSTEM_TYPE};"
    "${FLOWUI_RENDERER_REVISION};${FLOWUI_PLATFORM_REVISION};${FLOWUI_STORAGE_REVISION};"
    "${FLOWUI_RENDERER_POLICY};${FLOWUI_PLATFORM_POLICY};${FLOWUI_STORAGE_POLICY};${FLOWUI_STD_EXPECTED};"
    "${FLOWUI_RENDERER_VULKAN_VALUE};${FLOWUI_VIEWPORT_INTEROP_VALUE};${FLOW_UI_DEV_MODE_VALUE};"
    "${FLOW_UI_HAS_BAKED_CHANGES_VALUE};${FLOW_UI_AGENTIC_WORKFLOW_VALUE};${FLOW_UI_DEV_CAPTURE_CLAY_VALUE};"
    "${FLOWUI_INCLUDE_ICON_MANAGER_VALUE};${COMPILE_FSELI_VALUE};${FLOWUI_DEV_MEMORY_LEVEL};"
    "${FLOWUI_DEV_TIMING_LEVEL};${FLOWUI_DEV_ERROR_LEVEL}")
string(SHA256 FLOWUI_RENDERER_ABI_HASH "${FLOWUI_ABI_INPUT}")
string(SUBSTRING "${FLOWUI_RENDERER_ABI_HASH}" 0 16 FLOWUI_RENDERER_ABI_ID)
set(FLOWUI_RENDERER_ABI_SYMBOL "flowui_renderer_abi_${FLOWUI_RENDERER_ABI_ID}")

set(FLOWUI_GENERATED_INCLUDE_DIR "${CMAKE_CURRENT_BINARY_DIR}/include")
configure_file(
    ${CMAKE_CURRENT_SOURCE_DIR}/cmake/FlowUiBuildConfig.hpp.in
    ${FLOWUI_GENERATED_INCLUDE_DIR}/FlowUi/Public/Core/configuration/BuildConfig.hpp
    @ONLY
)

# Dependencies are owned by the selected renderer family.
set(FLOWUI_SHADER_OUTPUT_DIR "${CMAKE_CURRENT_BINARY_DIR}/shaders")
set(FLOWUI_SHADER_SPIRV_FILES)
if(NOT FLOWUI_CONFIG_CUSTOM_RENDERER)
find_package(Vulkan REQUIRED)

set(FLOWUI_SHADER_SOURCE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/shaders")
set(FLOWUI_SHADER_OUTPUT_DIR "${CMAKE_CURRENT_BINARY_DIR}/shaders")
set(FLOWUI_SHADER_SOURCES
    "${FLOWUI_SHADER_SOURCE_DIR}/flowui_ui_solid.vert"
    "${FLOWUI_SHADER_SOURCE_DIR}/flowui_ui_msdf.vert"
    "${FLOWUI_SHADER_SOURCE_DIR}/flowui_ui_textured.vert"
    "${FLOWUI_SHADER_SOURCE_DIR}/flowui_ui_solid.frag"
    "${FLOWUI_SHADER_SOURCE_DIR}/flowui_ui_msdf.frag"
    "${FLOWUI_SHADER_SOURCE_DIR}/flowui_ui_textured.frag"
)

if(CMAKE_CROSSCOMPILING)
    find_program(FLOWUI_HOST_GLSLC NAMES glslc HINTS "$ENV{VULKAN_SDK}/Bin" "$ENV{VULKAN_SDK}/bin" NO_CMAKE_FIND_ROOT_PATH)
    find_program(FLOWUI_HOST_GLSLANG NAMES glslangValidator HINTS "$ENV{VULKAN_SDK}/Bin" "$ENV{VULKAN_SDK}/bin" NO_CMAKE_FIND_ROOT_PATH)
    set(Vulkan_GLSLC_EXECUTABLE "${FLOWUI_HOST_GLSLC}")
    set(Vulkan_GLSLANG_VALIDATOR_EXECUTABLE "${FLOWUI_HOST_GLSLANG}")
endif()
if(Vulkan_GLSLC_EXECUTABLE)
    set(FLOWUI_SHADER_COMPILER "${Vulkan_GLSLC_EXECUTABLE}")
    set(FLOWUI_SHADER_COMPILE_ARGS -O)
elseif(Vulkan_GLSLANG_VALIDATOR_EXECUTABLE)
    set(FLOWUI_SHADER_COMPILER "${Vulkan_GLSLANG_VALIDATOR_EXECUTABLE}")
    set(FLOWUI_SHADER_COMPILE_ARGS -V)
    message(WARNING "Vulkan glslc was not found; using glslangValidator to compile FlowUi shaders.")
else()
    message(FATAL_ERROR "No shader compiler found. Install Vulkan glslc (preferred) or glslangValidator.")
endif()

set(FLOWUI_SHADER_SPIRV_FILES)
foreach(FLOWUI_SHADER_SOURCE IN LISTS FLOWUI_SHADER_SOURCES)
    get_filename_component(FLOWUI_SHADER_FILE_NAME "${FLOWUI_SHADER_SOURCE}" NAME)
    set(FLOWUI_SHADER_SPIRV "${FLOWUI_SHADER_OUTPUT_DIR}/${FLOWUI_SHADER_FILE_NAME}.spv")

    add_custom_command(
        OUTPUT "${FLOWUI_SHADER_SPIRV}"
        COMMAND ${CMAKE_COMMAND} -E make_directory "${FLOWUI_SHADER_OUTPUT_DIR}"
        COMMAND "${FLOWUI_SHADER_COMPILER}" ${FLOWUI_SHADER_COMPILE_ARGS} "${FLOWUI_SHADER_SOURCE}" -o "${FLOWUI_SHADER_SPIRV}"
        DEPENDS "${FLOWUI_SHADER_SOURCE}" "${FLOWUI_SHADER_SOURCE_DIR}/flowui_ui_coverage.glsl"
        COMMENT "Compiling FlowUi shader ${FLOWUI_SHADER_FILE_NAME}"
        VERBATIM
    )

    list(APPEND FLOWUI_SHADER_SPIRV_FILES "${FLOWUI_SHADER_SPIRV}")
endforeach()

endif()

include(cmake/FlowUiResourcePack.cmake)

set(FLOWUI_MSDF_ATLAS_GEN_DIR "${CMAKE_CURRENT_SOURCE_DIR}/external/msdf-atlas-gen")

set(FLOWUI_ARTERY_DIR "")
if(NOT FLOWUI_CONFIG_CUSTOM_FONT_MSDF_PROVIDER)
if(EXISTS "${FLOWUI_MSDF_ATLAS_GEN_DIR}/artery-font-format")
    set(FLOWUI_ARTERY_DIR "${FLOWUI_MSDF_ATLAS_GEN_DIR}/artery-font-format")
elseif(EXISTS "${FLOWUI_MSDF_ATLAS_GEN_DIR}/external/artery-font-format")
    set(FLOWUI_ARTERY_DIR "${FLOWUI_MSDF_ATLAS_GEN_DIR}/external/artery-font-format")
elseif(EXISTS "${FLOWUI_MSDF_ATLAS_GEN_DIR}/subprojects/artery-font-format")
    set(FLOWUI_ARTERY_DIR "${FLOWUI_MSDF_ATLAS_GEN_DIR}/subprojects/artery-font-format")
endif()

if(FLOWUI_ARTERY_DIR STREQUAL "")
    message(FATAL_ERROR "Could not find artery-font-format inside external/msdf-atlas-gen (did you init submodules with --recursive?)")
endif()

endif()

add_library(flowui_artery INTERFACE)
add_library(FlowUi::artery ALIAS flowui_artery)
set_target_properties(flowui_artery PROPERTIES EXPORT_NAME artery)
if(NOT FLOWUI_CONFIG_CUSTOM_FONT_MSDF_PROVIDER)
target_include_directories(flowui_artery SYSTEM INTERFACE
    $<BUILD_INTERFACE:${FLOWUI_ARTERY_DIR}>
    $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}/external/artery-font-format>
)

endif()

set(FLOWUI_NEED_MSDF_ATLAS_GEN OFF)
if(FLOWUI_CONFIG_DEFAULT_FONT_BAKING)
    set(FLOWUI_NEED_MSDF_ATLAS_GEN ON)
endif()

if(FLOWUI_NEED_MSDF_ATLAS_GEN)
    # Vendor defaults select /MT; follow the consuming project's CRT selection.
    if(NOT DEFINED CMAKE_MSVC_RUNTIME_LIBRARY OR CMAKE_MSVC_RUNTIME_LIBRARY MATCHES "DLL")
        set(MSDF_ATLAS_DYNAMIC_RUNTIME ON CACHE BOOL "Use the project's dynamic MSVC runtime" FORCE)
    else()
        set(MSDF_ATLAS_DYNAMIC_RUNTIME OFF CACHE BOOL "Use the project's dynamic MSVC runtime" FORCE)
    endif()
    set(MSDF_ATLAS_INSTALL ${FLOWUI_INSTALL} CACHE BOOL "Generate installation target" FORCE)
    set(MSDF_ATLAS_BUILD_STANDALONE OFF CACHE BOOL "" FORCE)
    set(MSDF_ATLAS_USE_VCPKG OFF CACHE BOOL "" FORCE)
    set(MSDF_ATLAS_USE_SKIA OFF CACHE BOOL "" FORCE)
    add_subdirectory(external/msdf-atlas-gen)
    foreach(msdf_target msdf-atlas-gen msdfgen-core msdfgen-ext)
        if(TARGET ${msdf_target})
            set_target_properties(${msdf_target} PROPERTIES POSITION_INDEPENDENT_CODE ON)
            if(DEFINED CMAKE_MSVC_RUNTIME_LIBRARY)
                set_property(TARGET ${msdf_target} PROPERTY MSVC_RUNTIME_LIBRARY "${CMAKE_MSVC_RUNTIME_LIBRARY}")
            endif()
        endif()
    endforeach()
endif()

if(FLOWUI_NEEDS_DEFAULT_ICON)
    if(NOT EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/external/plutosvg/CMakeLists.txt")
        message(FATAL_ERROR "Could not find external/plutosvg (did you init submodules with --recursive?)")
    endif()
    set(PLUTOSVG_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
    set(PLUTOVG_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
    set(PLUTOSVG_ENABLE_FREETYPE OFF CACHE BOOL "" FORCE)
    add_subdirectory(external/plutosvg)
endif()

if(FLOWUI_BUILD_FONT_BAKER)
    add_executable(flowui_font_baker tools/flowui_font_baker/main.cpp)
    target_link_libraries(flowui_font_baker PRIVATE flowui_font_cpu)
    target_include_directories(flowui_font_baker PRIVATE "${FLOWUI_GENERATED_INCLUDE_DIR}" "${CMAKE_CURRENT_SOURCE_DIR}/include")
    target_compile_features(flowui_font_baker PRIVATE cxx_std_23)
    target_compile_options(flowui_font_baker PRIVATE $<$<CXX_COMPILER_ID:MSVC>:/utf-8>)
    if(MSVC)
        target_sources(flowui_font_baker PRIVATE tools/utf8.manifest)
    endif()
endif()

if(FLOW_UI_ENABLE_BAKED_CHANGES)
    if(CMAKE_CROSSCOMPILING)
        set(FLOWUI_HOST_DEV_GENERATOR "" CACHE FILEPATH "Prebuilt native flowui-dev-generate; empty builds a host tool")
        if(FLOWUI_HOST_DEV_GENERATOR)
            add_executable(flowui-dev-generate IMPORTED GLOBAL)
            set_property(TARGET flowui-dev-generate PROPERTY IMPORTED_LOCATION "${FLOWUI_HOST_DEV_GENERATOR}")
        else()
            include(ExternalProject)
            find_program(FLOWUI_HOST_CXX_COMPILER NAMES c++ clang++ g++ cl REQUIRED NO_CMAKE_FIND_ROOT_PATH)
            set(host_generator_directory "${CMAKE_CURRENT_BINARY_DIR}/host-tools/dev-generate")
            set(host_executable_suffix "")
            if(CMAKE_HOST_WIN32)
                set(host_executable_suffix ".exe")
            endif()
            set(host_generator "${host_generator_directory}/flowui-dev-generate${host_executable_suffix}")
            ExternalProject_Add(flowui_host_generator
                SOURCE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/tools/flowui-dev-generate"
                BINARY_DIR "${host_generator_directory}"
                CMAKE_GENERATOR Ninja
                CMAKE_ARGS "-DCMAKE_CXX_COMPILER=${FLOWUI_HOST_CXX_COMPILER}" -DCMAKE_BUILD_TYPE=Release -DCMAKE_TOOLCHAIN_FILE=
                INSTALL_COMMAND ""
                BUILD_ALWAYS TRUE
                BUILD_BYPRODUCTS "${host_generator}")
            add_executable(flowui-dev-generate IMPORTED GLOBAL)
            set_property(TARGET flowui-dev-generate PROPERTY IMPORTED_LOCATION "${host_generator}")
            add_dependencies(flowui-dev-generate flowui_host_generator)
        endif()
    else()
        add_subdirectory(tools/flowui-dev-generate)
    endif()
endif()

if(NOT FLOWUI_CONFIG_CUSTOM_PLATFORM_PROVIDER)
if(FLOWUI_GLFW_PROVIDER STREQUAL "vendored" OR
   (FLOWUI_GLFW_PROVIDER STREQUAL "auto" AND EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/external/glfw/CMakeLists.txt"))
    set(GLFW_BUILD_DOCS OFF CACHE BOOL "" FORCE)
    set(GLFW_BUILD_TESTS OFF CACHE BOOL "" FORCE)
    set(GLFW_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
    set(GLFW_INSTALL ${FLOWUI_INSTALL} CACHE BOOL "" FORCE)

    add_subdirectory(external/glfw)
    set(FLOWUI_GLFW_TARGET glfw)
else()
    find_package(glfw3 CONFIG QUIET)
    if(NOT TARGET glfw AND NOT TARGET glfw3)
        find_package(glfw3 REQUIRED)
    endif()

    if(TARGET glfw)
        set(FLOWUI_GLFW_TARGET glfw)
    elseif(TARGET glfw3)
        set(FLOWUI_GLFW_TARGET glfw3)
    else()
        message(FATAL_ERROR "The glfw3 package must provide the glfw or glfw3 target for relocatable FlowUi exports.")
    endif()
endif()
flowui_register_platform_dependencies(TARGETS ${FLOWUI_GLFW_TARGET} PACKAGES glfw3)
endif()
get_property(FLOWUI_PLATFORM_DEPENDENCY_TARGETS GLOBAL PROPERTY FLOWUI_PLATFORM_DEPENDENCY_TARGETS)
get_property(FLOWUI_PLATFORM_DEPENDENCY_PACKAGES GLOBAL PROPERTY FLOWUI_PLATFORM_DEPENDENCY_PACKAGES)
list(REMOVE_DUPLICATES FLOWUI_PLATFORM_DEPENDENCY_TARGETS)
list(REMOVE_DUPLICATES FLOWUI_PLATFORM_DEPENDENCY_PACKAGES)
set(FLOWUI_PLATFORM_PACKAGE_REQUIREMENTS "")
foreach(package IN LISTS FLOWUI_PLATFORM_DEPENDENCY_PACKAGES)
    string(APPEND FLOWUI_PLATFORM_PACKAGE_REQUIREMENTS "find_dependency(${package})\n")
endforeach()
foreach(dependency IN LISTS FLOWUI_PLATFORM_DEPENDENCY_TARGETS)
    if(NOT TARGET ${dependency})
        message(FATAL_ERROR "Registered platform dependency target does not exist: ${dependency}")
    endif()
endforeach()
get_property(FLOWUI_STORAGE_DEPENDENCY_TARGETS GLOBAL PROPERTY FLOWUI_STORAGE_DEPENDENCY_TARGETS)
get_property(FLOWUI_STORAGE_DEPENDENCY_PACKAGES GLOBAL PROPERTY FLOWUI_STORAGE_DEPENDENCY_PACKAGES)
list(REMOVE_DUPLICATES FLOWUI_STORAGE_DEPENDENCY_TARGETS)
list(REMOVE_DUPLICATES FLOWUI_STORAGE_DEPENDENCY_PACKAGES)
set(FLOWUI_STORAGE_PACKAGE_REQUIREMENTS "")
foreach(package IN LISTS FLOWUI_STORAGE_DEPENDENCY_PACKAGES)
    string(APPEND FLOWUI_STORAGE_PACKAGE_REQUIREMENTS "find_dependency(${package})\n")
endforeach()
foreach(dependency IN LISTS FLOWUI_STORAGE_DEPENDENCY_TARGETS)
    if(NOT TARGET ${dependency})
        message(FATAL_ERROR "Registered storage dependency target does not exist: ${dependency}")
    endif()
endforeach()
set(FLOWUI_HAS_GLFW_PROVIDER OFF)
if("glfw3" IN_LIST FLOWUI_PLATFORM_DEPENDENCY_PACKAGES)
    set(FLOWUI_HAS_GLFW_PROVIDER ON)
    if(NOT FLOWUI_GLFW_TARGET)
        if(TARGET glfw)
            set(FLOWUI_GLFW_TARGET glfw)
        elseif(TARGET glfw3)
            set(FLOWUI_GLFW_TARGET glfw3)
        endif()
    endif()
endif()

add_library(flowui_image_decode STATIC src/FlowUi/Private/Core/resources/images/RgbaImageDecode.cpp)
set_target_properties(flowui_image_decode PROPERTIES POSITION_INDEPENDENT_CODE ON)
target_include_directories(flowui_image_decode PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/external")
set_property(GLOBAL APPEND PROPERTY FLOWUI_CONTENT_PROVIDER_MODULES flowui_image_decode)

flowui_add_content_module(flowui_text_provider TEXT_LAYOUT
    "${CMAKE_CURRENT_SOURCE_DIR}/src/FlowUi/Private/Providers/textLayout/basic/BasicTextLayoutProvider.cpp")
add_library(flowui_font_validation STATIC src/FlowUi/Private/Contracts/resources/fontMSDF/FontCpuAssetValidation.cpp)
set_target_properties(flowui_font_validation PROPERTIES POSITION_INDEPENDENT_CODE ON)
target_compile_features(flowui_font_validation PUBLIC cxx_std_23)
target_include_directories(flowui_font_validation PRIVATE "${FLOWUI_GENERATED_INCLUDE_DIR}" "${CMAKE_CURRENT_SOURCE_DIR}/include")
set_property(GLOBAL APPEND PROPERTY FLOWUI_CONTENT_PROVIDER_MODULES flowui_font_validation)

flowui_add_content_module(flowui_font_cpu FONT_MSDF
    "${CMAKE_CURRENT_SOURCE_DIR}/src/FlowUi/Private/Providers/resources/fontMSDF/msdfAtlas/ArteryFontCodec.cpp")
get_target_property(flowui_font_module_type flowui_font_cpu TYPE)
if(flowui_font_module_type STREQUAL "INTERFACE_LIBRARY")
    target_link_libraries(flowui_font_cpu INTERFACE flowui_font_validation)
else()
    target_link_libraries(flowui_font_cpu PRIVATE flowui_font_validation)
endif()
if(NOT FLOWUI_CONFIG_CUSTOM_FONT_MSDF_PROVIDER)
    target_link_libraries(flowui_font_cpu PRIVATE FlowUi::artery flowui_image_decode)
    if(FLOWUI_CONFIG_DEFAULT_FONT_BAKING)
        # Generation is one shared implementation. Runtime consumers without the
        # baking policy need only the codec, even when the standalone tool is built.
        add_library(flowui_font_baking STATIC src/FlowUi/Private/Providers/resources/fontMSDF/msdfAtlas/MsdfAtlasFontBaker.cpp)
        set_target_properties(flowui_font_baking PROPERTIES POSITION_INDEPENDENT_CODE ON EXPORT_NAME font_baking)
        target_include_directories(flowui_font_baking PRIVATE "${FLOWUI_GENERATED_INCLUDE_DIR}" "${CMAKE_CURRENT_SOURCE_DIR}/include" "${CMAKE_CURRENT_SOURCE_DIR}/external")
        target_compile_features(flowui_font_baking PUBLIC cxx_std_23)
        target_link_libraries(flowui_font_baking PRIVATE msdf-atlas-gen::msdf-atlas-gen flowui_font_validation)
        target_link_libraries(flowui_font_cpu PRIVATE $<BUILD_INTERFACE:flowui_font_baking>)
        if(FLOWUI_ENABLE_RUNTIME_FONT_BAKING)
            target_link_libraries(flowui_font_cpu PRIVATE $<INSTALL_INTERFACE:FlowUi::font_baking>)
        endif()
        if(FLOWUI_ENABLE_RUNTIME_FONT_BAKING)
            set_property(GLOBAL APPEND PROPERTY FLOWUI_CONTENT_PROVIDER_MODULES flowui_font_baking)
        else()
            set(FLOWUI_OPTIONAL_FONT_BAKING_EXPORT ON)
        endif()
    else()
        target_sources(flowui_font_cpu PRIVATE src/FlowUi/Private/Providers/resources/fontMSDF/msdfAtlas/MsdfAtlasFontBaker.cpp)
    endif()
endif()
if(FLOWUI_INCLUDE_ICON_MANAGER)
    flowui_add_content_module(flowui_icon_provider ICON_RASTER
        "${CMAKE_CURRENT_SOURCE_DIR}/src/FlowUi/Private/Providers/resources/iconRaster/plutoSvg/PlutoSvgIconRasterProvider.cpp")
    if(FLOWUI_NEEDS_DEFAULT_ICON)
        target_link_libraries(flowui_icon_provider PRIVATE plutosvg::plutosvg)
    endif()
endif()
set(FLOWUI_CONTENT_PACKAGE_REQUIREMENTS "")
foreach(domain IN ITEMS TEXT_LAYOUT FONT_MSDF ICON_RASTER)
    if(FLOWUI_CONFIG_CUSTOM_${domain}_PROVIDER)
        get_property(provider_targets GLOBAL PROPERTY FLOWUI_${domain}_PROVIDER_TARGETS)
        get_property(provider_packages GLOBAL PROPERTY FLOWUI_${domain}_PROVIDER_PACKAGES)
        foreach(package IN LISTS provider_packages)
            string(APPEND FLOWUI_CONTENT_PACKAGE_REQUIREMENTS "find_dependency(${package})\n")
        endforeach()
    endif()
endforeach()

add_library(flowui)
add_library(FlowUi::FlowUi ALIAS flowui)
get_target_property(flowui_library_type flowui TYPE)
if(flowui_library_type STREQUAL "SHARED_LIBRARY")
    target_compile_definitions(flowui PUBLIC FLOWUI_SHARED_LIBRARY=1)
endif()
set_target_properties(flowui PROPERTIES
    WINDOWS_EXPORT_ALL_SYMBOLS ON
    POSITION_INDEPENDENT_CODE ON
    FLOWUI_RESOURCE_DIRECTORY "${FLOWUI_RESOURCE_DIRECTORY}"
    FLOWUI_RESOURCE_SUBDIRECTORY "${FLOWUI_RESOURCE_SUBDIRECTORY}"
    FLOWUI_RESOURCE_INVENTORY "${FLOWUI_RESOURCE_INVENTORY}"
    FLOWUI_RESOURCE_FILES "${FLOWUI_RESOURCE_FILES}")
target_compile_options(flowui PUBLIC
    $<$<CXX_COMPILER_ID:MSVC>:/Zc:preprocessor>
    $<$<CXX_COMPILER_ID:MSVC>:/bigobj>
    $<$<CXX_COMPILER_ID:MSVC>:/utf-8>)
target_link_libraries(flowui PRIVATE ${CMAKE_DL_LIBS})
add_dependencies(flowui flowui_resources)
set_target_properties(flowui PROPERTIES EXPORT_NAME FlowUi)
add_dependencies(flowui flowui_shaders)

# Keep the hot Clay_EndLayout bucket scan aligned when the linked launcher changes size.
if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU" AND CMAKE_SYSTEM_PROCESSOR MATCHES "^(x86_64|AMD64|amd64)$")
    set_property(SOURCE src/FlowUi/Private/Core/layout/clay/Clay.cpp APPEND PROPERTY
        COMPILE_OPTIONS "$<$<CONFIG:Release>:-falign-loops=32>")
endif()

target_sources(flowui
    PRIVATE
        src/FlowUi/Private/Core/layout/clay/Clay.cpp
        src/FlowUi/Public/Core/application/AppService.cpp
        src/FlowUi/Public/Core/application/Run.cpp
        src/FlowUi/Private/Core/application/AppRuntimeTurn.cpp
        ${FLOWUI_SELECTED_EXECUTION_SOURCES}
        src/FlowUi/Private/Core/application/AppRuntime.cpp
        src/FlowUi/Public/Core/graphics/Color.cpp
        src/FlowUi/Public/Core/resources/Resources.cpp
        src/FlowUi/Public/Core/defaults/FontDefaults.cpp
        src/FlowUi/Public/Core/defaults/InputDefaults.cpp
        src/FlowUi/Public/Core/defaults/ShortcutDefaults.cpp
        src/FlowUi/Public/Core/defaults/TextureDefaults.cpp
        src/FlowUi/Public/Core/defaults/ThemeDefaults.cpp
        src/FlowUi/Private/Core/resources/discovery/ResourceDiscovery.cpp
        src/FlowUi/Private/Providers/resources/native/NativeResourceService.cpp
        src/FlowUi/Public/Core/managers/FontManager.cpp
        src/FlowUi/Private/Core/managers/fonts/FontCatalogController.cpp
        src/FlowUi/Public/Core/managers/ElementManager.cpp
		src/FlowUi/Public/Core/managers/ActionManager.cpp
        src/FlowUi/Private/Core/elementSystem/ElementStorageController.cpp
        src/FlowUi/Public/Core/managers/ImageManager.cpp
        src/FlowUi/Public/Core/managers/InputFieldManager.cpp
		src/FlowUi/Public/Core/managers/PopupManager.cpp
        src/FlowUi/Public/Core/managers/ShortcutManager.cpp
        src/FlowUi/Public/Core/managers/ThemeManager.cpp
        src/FlowUi/Private/Core/managers/themes/ThemeStorageController.cpp
        src/FlowUi/Public/Core/managers/UiManager.cpp
        src/FlowUi/Private/Core/managers/ui/UiManagerState.cpp
        src/FlowUi/Private/Core/elementSystem/FlowUiElementBridge.cpp
		src/FlowUi/Private/Core/text/TextLayoutValidation.cpp
		src/FlowUi/Private/Core/text/TextLineBreaker.cpp
		src/FlowUi/Private/Core/text/TextLayoutService.cpp
		src/FlowUi/Private/Core/text/TextStorage.cpp
        src/FlowUi/Private/Core/providerSelection/renderer/RendererBuildInfo.cpp
        src/FlowUi/Private/Core/renderPreparation/UiRenderCompiler.cpp
        src/FlowUi/Private/Core/renderPreparation/CommonViewportCompiler.cpp
        src/FlowUi/Private/Core/managers/viewports/ViewportManager.cpp
        src/FlowUi/Private/Core/managers/viewports/ViewportFrameInput.cpp
        src/FlowUi/Private/Core/managers/viewports/ViewportRegistry.cpp
        src/FlowUi/Private/Providers/storage/flowStorage/FlowStorageSystem.cpp
        src/FlowUi/Private/Core/managers/storage/ResourceKeyDiagnostics.cpp
        src/FlowUi/Private/Core/managers/storage/StorageRecordAccess.cpp
        src/FlowUi/Private/Core/input/InputQueue.cpp
        src/FlowUi/Private/Core/input/InputState.cpp
        src/FlowUi/Private/Core/input/InputService.cpp
        src/FlowUi/Private/Core/windows/WindowPlatformServices.cpp

)

if(FLOWUI_CONFIG_CUSTOM_RENDERER)
    get_property(FLOWUI_SELECTED_RENDERER_SOURCES GLOBAL PROPERTY FLOWUI_RENDERER_SOURCES)
    target_sources(flowui PRIVATE ${FLOWUI_SELECTED_RENDERER_SOURCES})
else()
    target_sources(flowui PRIVATE
        src/FlowUi/Private/Providers/renderer/vulkan/vulkanViewPort/ViewportStorageController.cpp
        src/FlowUi/Private/Providers/renderer/vulkan/vulkanViewPort/VulkanViewPortManager.cpp
        src/FlowUi/Private/Providers/renderer/vulkan/vulkanViewPort/VulkanRendererViewport.cpp
        src/FlowUi/Private/Providers/renderer/vulkan/vulkanViewPort/VulkanViewportResourceAccess.cpp
        src/FlowUi/Private/Providers/renderer/vulkan/vulkanViewPort/VulkanNativeViewportApi.cpp
        src/FlowUi/Private/Providers/renderer/vulkan/vulkanService/Vk_UiRenderer.cpp
        src/FlowUi/Private/Providers/renderer/vulkan/vulkanStorageBridge/VulkanResourceOps.cpp
        src/FlowUi/Private/Providers/renderer/vulkan/vulkanStorageBridge/Vma.cpp
        src/FlowUi/Private/Core/application/NativeAppAccess.cpp
        src/FlowUi/Private/Providers/renderer/vulkan/vulkanService/VulkanApplication.cpp
        src/FlowUi/Private/Providers/renderer/vulkan/vulkanService/VulkanRendererService.cpp
        src/FlowUi/Private/Providers/renderer/vulkan/vulkanService/VulkanRendererReadback.cpp
        src/FlowUi/Private/Providers/renderer/vulkan/vulkanService/VulkanRendererWork.cpp
        src/FlowUi/Private/Providers/renderer/vulkan/vulkanService/VulkanRendererWindow.cpp
        src/FlowUi/Private/Providers/renderer/vulkan/vulkanService/VulkanRendererDiagnostics.cpp
        src/FlowUi/Private/Providers/renderer/vulkan/vulkanService/VulkanGpuTiming.cpp
        src/FlowUi/Private/Providers/renderer/vulkan/vulkanService/VulkanGpuMemoryProbe.cpp
        src/FlowUi/Private/Providers/renderer/vulkan/vulkanService/VulkanFontAtlas.cpp
        src/FlowUi/Private/Providers/renderer/vulkan/vulkanPlatformBridge/VulkanPlatformBridge.cpp
        src/FlowUi/Private/Providers/renderer/vulkan/vulkanService/Vk_Context.cpp
        src/FlowUi/Private/Providers/renderer/vulkan/vulkanService/Vk_Frames.cpp
        src/FlowUi/Private/Providers/renderer/vulkan/vulkanService/Vk_Swapchain.cpp
    )
endif()
target_include_directories(flowui PRIVATE ${FLOWUI_SELECTED_EXECUTION_PRIVATE_INCLUDE_DIRECTORIES})
target_link_libraries(flowui PRIVATE ${FLOWUI_SELECTED_EXECUTION_TARGETS})
set(FLOWUI_PLATFORM_HEADER_INSTALL_ARGUMENTS)
if(FLOWUI_SELECTED_PLATFORM_PUBLIC_HEADERS)
    target_sources(flowui PUBLIC FILE_SET platform_provider_headers TYPE HEADERS
        BASE_DIRS "${FLOWUI_SELECTED_PLATFORM_HEADER_BASE}" FILES ${FLOWUI_SELECTED_PLATFORM_PUBLIC_HEADERS})
    list(APPEND FLOWUI_PLATFORM_HEADER_INSTALL_ARGUMENTS FILE_SET platform_provider_headers
        DESTINATION "${CMAKE_INSTALL_INCLUDEDIR}")
endif()
set(FLOWUI_EXECUTION_HEADER_INSTALL_ARGUMENTS)
if(FLOWUI_SELECTED_EXECUTION_PUBLIC_HEADERS)
    target_sources(flowui PUBLIC FILE_SET execution_provider_headers TYPE HEADERS
        BASE_DIRS "${FLOWUI_SELECTED_EXECUTION_PUBLIC_HEADER_BASE_DIR}"
        FILES ${FLOWUI_SELECTED_EXECUTION_PUBLIC_HEADERS})
    list(APPEND FLOWUI_EXECUTION_HEADER_INSTALL_ARGUMENTS FILE_SET execution_provider_headers
        DESTINATION "${CMAKE_INSTALL_INCLUDEDIR}")
endif()
set(FLOWUI_RENDERER_HEADER_INSTALL_ARGUMENTS)
get_property(FLOWUI_SELECTED_RENDERER_HEADERS GLOBAL PROPERTY FLOWUI_RENDERER_PUBLIC_HEADERS)
if(FLOWUI_SELECTED_RENDERER_HEADERS)
    get_property(FLOWUI_SELECTED_RENDERER_HEADER_BASE GLOBAL PROPERTY FLOWUI_RENDERER_HEADER_BASE_DIR)
    target_sources(flowui PUBLIC FILE_SET renderer_provider_headers TYPE HEADERS
        BASE_DIRS "${FLOWUI_SELECTED_RENDERER_HEADER_BASE}" FILES ${FLOWUI_SELECTED_RENDERER_HEADERS})
    list(APPEND FLOWUI_RENDERER_HEADER_INSTALL_ARGUMENTS FILE_SET renderer_provider_headers
        DESTINATION "${CMAKE_INSTALL_INCLUDEDIR}")
endif()
get_property(FLOWUI_SELECTED_RENDERER_TARGETS GLOBAL PROPERTY FLOWUI_RENDERER_TARGETS)
target_link_libraries(flowui PRIVATE ${FLOWUI_SELECTED_RENDERER_TARGETS})

include(cmake/FlowUiHeaders.cmake)
foreach(flowui_header IN LISTS FLOWUI_PUBLIC_HEADERS FLOWUI_PRIVATE_SUPPORT_HEADERS FLOWUI_RUNTIME_ONLY_HEADERS)
    target_sources(flowui PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/include/${flowui_header}")
endforeach()
target_sources(flowui PRIVATE include/FlowUi.hpp include/FSEL.hpp external/clay.h)

if(FLOW_UI_DEV_MODE)
	target_sources(flowui
		PRIVATE
			src/devSystems/devTooling/bake/DevBakePipeline.cpp
			src/devSystems/devTooling/bake/DevChangesReview.cpp
			src/devSystems/devTooling/bake/DevChangesRuntime.cpp
			src/devSystems/devTooling/catalogue/DevCatalogues.cpp
			src/devSystems/devTooling/overlay/DevOverlayService.cpp
			src/devSystems/devTooling/inspect/DevInspectInteractionController.cpp
			src/devSystems/devInterface/Permanents/Backend/DevInspectSelection.cpp
			src/devSystems/devInterface/Permanents/Elements/DevInspectOverlayMenu.cpp
			src/FlowUi/Private/Core/application/DevAppAccess.cpp
			src/devSystems/devTooling/override/DevOverrideApply.cpp
			src/devSystems/devTooling/override/DevOverrideCapture.cpp
			src/devSystems/devTooling/override/DevOverrideEngine.cpp
			src/devSystems/devTooling/override/DevOverrideTypes.cpp
			src/devSystems/devTooling/tree/DevTreeCapture.cpp
			src/devSystems/devTooling/schema/DevSchemaRegistry.cpp
			src/devSystems/devInterface/Permanents/Backend/DevInterface.cpp
			src/devSystems/devInterface/Permanents/Elements/DevContent.cpp
			src/devSystems/devInterface/Permanents/Elements/DevContentAreas.cpp
			src/devSystems/devInterface/Inspect/DevThemeEditorModel.cpp
			src/devSystems/devInterface/Inspect/Selector/DevThemeSelector.cpp
			src/devSystems/devInterface/Inspect/Inspector/DevThemeInspector.cpp
			src/devSystems/devInterface/Inspect/Workbench/DevThemeWorkbench.cpp
			src/devSystems/devInterface/Inspect/Selector/DevInspectSelector.cpp
			src/devSystems/devInterface/Inspect/Selector/DevInspectSelectorElements.cpp
			src/devSystems/devInterface/Inspect/Workbench/DevPreviewViewPortRendering.cpp
			src/devSystems/devInterface/Inspect/Workbench/DevInspectWorkbench.cpp
			src/devSystems/devInterface/Inspect/Workbench/DevClayWorkbench.cpp
			src/devSystems/devInterface/Inspect/Workbench/DevClayDataDump.cpp
			src/devSystems/devInterface/Inspect/Workbench/DevClayCodeGenerator.cpp
			src/devSystems/devInterface/Inspect/Inspector/DevInspectInspector.cpp
			src/devSystems/devInterface/Inspect/Inspector/DevClayInspector.cpp
			src/devSystems/devInterface/Inspect/Inspector/TypeEditorElements/DevTypeEditorElements.cpp
			src/devSystems/devInterface/Inspect/DevValueSummary.cpp
			src/devSystems/devInterface/Performance/Selector/DevPerformanceSelector.cpp
			src/devSystems/devInterface/Performance/Selector/DevPerformanceSelectorElements.cpp
			src/devSystems/devInterface/Performance/Workbench/DevTimelineLayout.cpp
			src/devSystems/devInterface/Performance/Workbench/DevTimelineViewport.cpp
			src/devSystems/devInterface/Memory/Workbench/DevMemoryHistoryViewport.cpp
			src/devSystems/devInterface/Performance/DevPerformanceSelection.cpp
			src/devSystems/devInterface/Permanents/Elements/DevSelectorSearch.cpp
			src/devSystems/devInterface/Performance/Workbench/DevPerformanceWorkbench.cpp
			src/devSystems/devInterface/Performance/Workbench/DevTimelineData.cpp
			src/devSystems/devInterface/Performance/Workbench/DevTimelineControls.cpp
			src/devSystems/devInterface/Performance/Workbench/DevWorkbenchHeader.cpp
			src/devSystems/devInterface/Performance/Workbench/DevContiguousTimelineStrip.cpp
			src/devSystems/devInterface/Performance/Workbench/DevDrillDownTimelineCard.cpp
			src/devSystems/devInterface/Performance/Inspector/DevPerformanceInspector.cpp
			src/devSystems/devInterface/Memory/Selector/DevMemorySelector.cpp
			src/devSystems/devInterface/Memory/Workbench/DevMemoryWorkbench.cpp
			src/devSystems/devInterface/Memory/Workbench/DevMemoryWorkbenchData.cpp
			src/devSystems/devInterface/Memory/Workbench/DevMemoryWorkbenchControls.cpp
			src/devSystems/devInterface/Memory/Inspector/DevMemoryInspector.cpp
			src/devSystems/devInterface/Memory/Analysis/DevMemoryCapacityTool.cpp
			src/devSystems/devInterface/Memory/Analysis/DevMemoryPlanner.cpp
			src/devSystems/devInterface/Memory/Analysis/DevMemorySession.cpp
			src/devSystems/devInterface/Memory/Analysis/DevMemoryContextControls.cpp
			src/devSystems/devInterface/Diagnostics/Selector/DevDiagnosticsSelector.cpp
			src/devSystems/devInterface/Diagnostics/DevDiagnosticsModel.cpp
			src/devSystems/devInterface/Diagnostics/DevDiagnosticsControls.cpp
			src/devSystems/devInterface/Diagnostics/Workbench/DevDiagnosticsWorkbench.cpp
			src/devSystems/devInterface/Diagnostics/Inspector/DevDiagnosticsInspector.cpp
			src/devSystems/devInterface/Changes/Selector/DevChangesSelector.cpp
			src/devSystems/devInterface/Changes/DevChangesModel.cpp
			src/devSystems/devInterface/Changes/DevChangesControls.cpp
			src/devSystems/devInterface/Changes/Workbench/DevChangesWorkbench.cpp
			src/devSystems/devInterface/Changes/Inspector/DevChangesInspector.cpp
			src/devSystems/devInterface/Catalogue/Selector/DevCatalogueSelector.cpp
			src/devSystems/devInterface/Catalogue/DevCatalogueModel.cpp
			src/devSystems/devInterface/Catalogue/Workbench/DevCatalogueWorkbench.cpp
			src/devSystems/devInterface/Catalogue/Inspector/DevCatalogueInspector.cpp
			src/devSystems/devInterface/Permanents/Elements/DevContentHeader.cpp
			src/devSystems/devInterface/Permanents/Elements/DevInterface.cpp
			src/devSystems/devInterface/Permanents/Elements/DevInterfaceFooter.cpp
			src/devSystems/devInterface/Permanents/Elements/DevInterfaceHeader.cpp
			src/devSystems/devMonitoringAndReporting/DevMonitoringAndReporting.cpp
			src/devSystems/devMonitoringAndReporting/errors/DevError.cpp
			src/devSystems/devMonitoringAndReporting/errors/DevErrorRecorder.cpp
			src/devSystems/devMonitoringAndReporting/errors/DevErrorStackProvider.cpp
			src/devSystems/devMonitoringAndReporting/memory/DevMemory.cpp
			src/devSystems/devMonitoringAndReporting/memory/DevEnvironmentMemoryProbe.cpp
			src/devSystems/devMonitoringAndReporting/memory/DevExternalMemoryScope.cpp
			src/devSystems/devMonitoringAndReporting/memory/DevMemoryRecorder.cpp
			src/devSystems/devMonitoringAndReporting/memory/DevMemoryProbe.cpp
			src/devSystems/devMonitoringAndReporting/reporting/DevMemoryReporting.cpp
			src/devSystems/devMonitoringAndReporting/reporting/DevErrorAdvice.cpp
			src/devSystems/devMonitoringAndReporting/reporting/DevErrorAdviceCatalogue.cpp
			src/devSystems/devMonitoringAndReporting/reporting/DevErrorReporting.cpp
			src/devSystems/devMonitoringAndReporting/reporting/DevDiagnosticsReporting.cpp
			src/devSystems/devMonitoringAndReporting/reporting/DevDiagnosticsExport.cpp
			src/devSystems/devMonitoringAndReporting/reporting/DevPerformanceCapture.cpp
			src/devSystems/devMonitoringAndReporting/reporting/DevPerformanceExport.cpp
			src/devSystems/devMonitoringAndReporting/reporting/DevTimingReporting.cpp
			src/devSystems/devMonitoringAndReporting/timing/DevTiming.cpp
			src/devSystems/devMonitoringAndReporting/timing/DevGpuTiming.cpp
			src/devSystems/devMonitoringAndReporting/timing/DevTimingRecorder.cpp
			src/devSystems/devMonitoringAndReporting/timing/DevTimingZone.cpp
			src/devSystems/devTooling/DevTooling.cpp
		PUBLIC
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/devSystems/devTooling/bake/DevBakedChanges.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/devSystems/devTooling/bake/DevBakePipeline.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/devSystems/devTooling/bake/DevBakeTypes.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/devSystems/devTooling/bake/DevBakeValidation.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/devSystems/devTooling/bake/DevBakedChangesMetadata.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/devSystems/devTooling/bake/DevChangesReview.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/devSystems/devTooling/bake/DevChangesRuntime.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/devSystems/devInterface/Changes/DevChangesModel.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/devSystems/devInterface/Changes/DevChangesControls.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/devSystems/devInterface/Changes/DevChangesUi.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/devSystems/devTooling/catalogue/DevCatalogLease.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/devSystems/devTooling/catalogue/DevCatalogTypes.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/devSystems/devTooling/catalogue/DevCatalogues.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/devSystems/devTooling/catalogue/DevElementPreviews.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/devSystems/devInterface/Permanents/Elements/DevFselThemeSpecimens.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/devSystems/devTooling/overlay/DevOverlayCommandBuffer.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/devSystems/devTooling/overlay/DevOverlayService.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/devSystems/devTooling/overlay/DevOverlayTypes.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/devSystems/devTooling/inspect/DevInspectInteractionController.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/devSystems/devInterface/Permanents/Backend/DevInspectSelection.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/devSystems/devInterface/Permanents/Elements/DevInspectOverlayMenu.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/devSystems/devTooling/override/DevOverrideApply.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/devSystems/devTooling/override/DevOverrideCapture.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/devSystems/devTooling/override/DevOverrideEngine.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/devSystems/devTooling/override/DevOverrideTypes.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/devSystems/devTooling/schema/DevClayTypeAdapters.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/devSystems/devTooling/schema/DevFlowUiTypeAdapters.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/devSystems/devTooling/schema/DevSchemaDescriptor.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/devSystems/devTooling/schema/DevSchemaRegistry.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/devSystems/devTooling/schema/DevSchemaTypes.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/devSystems/devTooling/tree/DevTreeCapture.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/devSystems/devTooling/tree/DevTreeTypes.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/FlowUi/Private/Core/layout/clay/ClayDevTreeBridge.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/devSystems/devSystems.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/devSystems/devInterface/Permanents/Backend/DevInterface.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/devSystems/devInterface/Permanents/Backend/DevInterfaceIcons.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/devSystems/devInterface/Permanents/Backend/DevInterfaceState.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/devSystems/devInterface/Permanents/Backend/DevTheme.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/devSystems/devInterface/Permanents/Elements/DevContent.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/devSystems/devInterface/Permanents/Elements/DevContentAreas.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/devSystems/devInterface/Inspect/DevInspectContentParameters.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/devSystems/devInterface/Inspect/DevThemeEditorData.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/devSystems/devInterface/Inspect/Selector/DevThemeSelector.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/devSystems/devInterface/Inspect/DevThemeEditorModel.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/devSystems/devInterface/Inspect/DevValueSummary.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/devSystems/devInterface/Inspect/Inspector/DevThemeInspector.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/devSystems/devInterface/Inspect/Workbench/DevThemeWorkbench.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/devSystems/devInterface/Inspect/Selector/DevInspectSelector.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/devSystems/devInterface/Inspect/Selector/DevInspectSelectorElements.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/devSystems/devInterface/Inspect/Workbench/DevInspectWorkbench.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/devSystems/devInterface/Inspect/Workbench/DevClayWorkbench.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/devSystems/devInterface/Inspect/Workbench/DevClayDataDump.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/devSystems/devInterface/Inspect/Workbench/DevClayCodeGenerator.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/devSystems/devInterface/Inspect/Inspector/DevInspectInspector.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/devSystems/devInterface/Inspect/Inspector/DevClayInspector.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/devSystems/devInterface/Inspect/Inspector/TypeEditorElements/DevTypeEditorElements.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/devSystems/devInterface/Performance/DevPerformanceContentParameters.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/devSystems/devInterface/Performance/Selector/DevPerformanceSelector.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/devSystems/devInterface/Performance/Selector/DevPerformanceSelectorElements.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/devSystems/devInterface/Performance/DevPerformanceSelection.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/devSystems/devInterface/Permanents/Elements/DevSelectorSearch.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/devSystems/devInterface/Permanents/Elements/DevSelectorStyle.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/devSystems/devInterface/Performance/Workbench/DevPerformanceWorkbench.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/devSystems/devInterface/Performance/Workbench/DevTimelineData.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/devSystems/devInterface/Performance/Workbench/DevTimelineControls.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/devSystems/devInterface/Performance/Workbench/DevTimelineLayout.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/devSystems/devInterface/Performance/Workbench/DevTimelineViewport.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/devSystems/devInterface/CommonViewportDrawList.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/devSystems/devInterface/Performance/Workbench/DevWorkbenchHeader.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/devSystems/devInterface/Performance/Workbench/DevContiguousTimelineStrip.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/devSystems/devInterface/Performance/Workbench/DevDrillDownTimelineCard.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/devSystems/devInterface/Performance/Inspector/DevPerformanceInspector.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/devSystems/devInterface/Performance/Inspector/DevPerformanceAnalysis.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/devSystems/devInterface/Performance/Inspector/DevPerformanceCapturePolicy.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/devSystems/devInterface/Memory/DevMemoryContentParameters.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/devSystems/devInterface/Memory/Selector/DevMemorySelector.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/devSystems/devInterface/Memory/Selector/DevMemorySelection.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/devSystems/devInterface/Memory/Workbench/DevMemoryWorkbench.hpp>
            $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/devSystems/devInterface/Memory/Workbench/DevMemoryWorkbenchData.hpp>
            $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/devSystems/devInterface/Memory/Workbench/DevMemoryWorkbenchControls.hpp>
            $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/devSystems/devInterface/Memory/Workbench/DevMemoryHistoryViewport.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/devSystems/devInterface/Memory/Inspector/DevMemoryInspector.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/devSystems/devInterface/Memory/Analysis/DevMemoryPlanner.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/devSystems/devInterface/Memory/Analysis/DevMemorySession.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/devSystems/devInterface/Memory/Analysis/DevMemoryUi.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/devSystems/devInterface/Memory/Analysis/DevMemoryContextControls.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/devSystems/devInterface/Diagnostics/DevDiagnosticsContentParameters.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/devSystems/devInterface/Diagnostics/DevDiagnosticsModel.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/devSystems/devInterface/Diagnostics/DevDiagnosticsControls.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/devSystems/devInterface/Diagnostics/DevDiagnosticsUi.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/devSystems/devInterface/Diagnostics/DevDiagnosticsIcons.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/devSystems/devInterface/Diagnostics/Selector/DevDiagnosticsSelector.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/devSystems/devInterface/Diagnostics/Workbench/DevDiagnosticsWorkbench.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/devSystems/devInterface/Diagnostics/Inspector/DevDiagnosticsInspector.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/devSystems/devInterface/Changes/DevChangesContentParameters.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/devSystems/devInterface/Changes/Selector/DevChangesSelector.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/devSystems/devInterface/Changes/Workbench/DevChangesWorkbench.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/devSystems/devInterface/Changes/Inspector/DevChangesInspector.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/devSystems/devInterface/Catalogue/DevCatalogueContentParameters.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/devSystems/devInterface/Catalogue/DevCatalogueModel.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/devSystems/devInterface/Catalogue/DevCatalogueFocus.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/devSystems/devInterface/Catalogue/Selector/DevCatalogueSelector.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/devSystems/devInterface/Catalogue/Workbench/DevCatalogueWorkbench.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/devSystems/devInterface/Catalogue/Inspector/DevCatalogueInspector.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/devSystems/devInterface/Permanents/Elements/DevContentHeader.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/devSystems/devInterface/Permanents/Elements/DevInterface.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/devSystems/devInterface/Permanents/Elements/DevInterfaceFooter.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/devSystems/devInterface/Permanents/Elements/DevInterfaceHeader.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/devSystems/devMonitoringAndReporting/DevMonitoringAndReporting.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/devSystems/devMonitoringAndReporting/errors/DevError.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/devSystems/devMonitoringAndReporting/errors/DevErrorRecorder.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/devSystems/devMonitoringAndReporting/errors/DevErrorStackProvider.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/devSystems/devMonitoringAndReporting/errors/DevErrorTypes.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/devSystems/devMonitoringAndReporting/memory/DevMemory.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/devSystems/devMonitoringAndReporting/memory/DevContainerMemory.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/devSystems/devMonitoringAndReporting/memory/DevEnvironmentMemoryProbe.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/devSystems/devMonitoringAndReporting/memory/DevExternalMemoryScope.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/devSystems/devMonitoringAndReporting/memory/DevMemoryTypes.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/devSystems/devMonitoringAndReporting/memory/DevMemoryRecorder.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/devSystems/devMonitoringAndReporting/memory/DevMemoryProbe.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/devSystems/devMonitoringAndReporting/memory/DevMemorySources.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/devSystems/devMonitoringAndReporting/reporting/DevMemoryReporting.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/devSystems/devMonitoringAndReporting/reporting/DevErrorAdvice.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/devSystems/devMonitoringAndReporting/reporting/DevErrorReporting.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/devSystems/devMonitoringAndReporting/reporting/DevDiagnosticsReporting.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/devSystems/devMonitoringAndReporting/reporting/DevDiagnosticsExport.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/devSystems/devMonitoringAndReporting/reporting/DevPerformanceCapture.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/devSystems/devMonitoringAndReporting/reporting/DevTimingReporting.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/devSystems/devMonitoringAndReporting/timing/DevTiming.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/devSystems/devMonitoringAndReporting/timing/DevGpuTiming.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/devSystems/devMonitoringAndReporting/timing/DevTimingTypes.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/devSystems/devMonitoringAndReporting/timing/DevTimingZone.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/devSystems/devTooling/DevTooling.hpp>
	)
	if(WIN32)
		target_link_libraries(flowui PRIVATE Psapi)
	endif()
endif()

if(FLOWUI_COMPILE_FSELI_ENABLED)
    target_sources(flowui
        PUBLIC
            $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/FSEL.hpp>
            $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/FSEL/Theme.hpp>
            $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/FSEL/Box.hpp>
            $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/FSEL/Button.hpp>
            $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/FSEL/Checkbox.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/FSEL/ComboBox.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/FSEL/DragValue.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/FSEL/Label.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/FSEL/NumberInput.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/FSEL/Numeric.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/FSEL/PopupSurface.hpp>
            $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/FSEL/ProgressBar.hpp>
            $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/FSEL/internal/BoundedValueMath.hpp>
            $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/FSEL/internal/BooleanControlInteraction.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/FSEL/internal/DragValueMath.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/FSEL/internal/NumericControl.hpp>
            $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/FSEL/internal/SelectableSurfaceBehavior.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/FSEL/internal/NumericText.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/FSEL/internal/ScrollIndicatorMath.hpp>
            $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/FSEL/RadioChoice.hpp>
            $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/FSEL/SelectableSurface.hpp>
            $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/FSEL/SelectableSurfaceStyle.hpp>
            $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/FSEL/Slider.hpp>
            $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/FSEL/internal/SliderMath.hpp>
            $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/FSEL/Spacer.hpp>
            $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/FSEL/SplitterHandle.hpp>
            $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/FSEL/Switch.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/FSEL/StandardIcons.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/FSEL/TextArea.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/FSEL/TextInput.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/FSEL/internal/TextFieldCommon.hpp>
    )
endif()

if(FLOWUI_INCLUDE_ICON_MANAGER)
    target_sources(flowui PRIVATE src/FlowUi/Public/Core/managers/IconManager.cpp src/FlowUi/Private/Core/managers/icons/IconCacheController.cpp src/FlowUi/Public/Core/defaults/FselIcons.cpp)
endif()

target_include_directories(flowui
    PUBLIC
        $<BUILD_INTERFACE:${FLOWUI_GENERATED_INCLUDE_DIR}>
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
        $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>
)

target_include_directories(flowui
    SYSTEM PUBLIC
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/external>
        $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}/external>
)

set(FLOWUI_RENDERER_COMPANION_TARGETS)
if(NOT FLOWUI_CONFIG_CUSTOM_RENDERER)
    target_link_libraries(flowui PRIVATE Vulkan::Vulkan)
    add_library(flowui_vulkan_interop INTERFACE)
    add_library(FlowUi::VulkanInterop ALIAS flowui_vulkan_interop)
    set_target_properties(flowui_vulkan_interop PROPERTIES EXPORT_NAME VulkanInterop)
    target_link_libraries(flowui_vulkan_interop INTERFACE FlowUi::FlowUi Vulkan::Vulkan)
    list(APPEND FLOWUI_RENDERER_COMPANION_TARGETS flowui_vulkan_interop)
endif()
target_link_libraries(flowui PRIVATE ${FLOWUI_PLATFORM_DEPENDENCY_TARGETS} ${FLOWUI_STORAGE_DEPENDENCY_TARGETS})

target_link_libraries(flowui PRIVATE flowui_text_provider flowui_font_cpu flowui_image_decode)
if(FLOWUI_INCLUDE_ICON_MANAGER)
    target_link_libraries(flowui PRIVATE flowui_icon_provider)
endif()
foreach(domain IN ITEMS TEXT_LAYOUT FONT_MSDF ICON_RASTER)
    if(FLOWUI_CONFIG_CUSTOM_${domain}_PROVIDER)
        get_property(provider_targets GLOBAL PROPERTY FLOWUI_${domain}_PROVIDER_TARGETS)
        target_link_libraries(flowui PRIVATE ${provider_targets})
        if(domain STREQUAL "FONT_MSDF" AND FLOWUI_BUILD_FONT_BAKER)
            target_link_libraries(flowui_font_baker PRIVATE ${provider_targets})
        endif()
    endif()
endforeach()

if(FLOWUI_ENABLE_RUNTIME_FONT_BAKING)
    target_compile_definitions(flowui PUBLIC FLOWUI_RUNTIME_FONT_BAKING=1)
endif()

target_compile_definitions(flowui
    PUBLIC
        FLOWUI_PUBLIC_VULKAN_INTEROP=${FLOWUI_PUBLIC_VULKAN_INTEROP_VALUE}
        FLOWUI_INCLUDE_ICON_MANAGER=${FLOWUI_INCLUDE_ICON_MANAGER_VALUE}
    PRIVATE
        FLOWUI_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}"
        FLOWUI_SHADER_OUTPUT_DIR="${FLOWUI_SHADER_OUTPUT_DIR}"
        FLOWUI_RESOURCE_BUILD_DIRECTORY="${FLOWUI_RESOURCE_DIRECTORY}"
        FLOWUI_RESOURCE_SUBDIRECTORY="${FLOWUI_RESOURCE_SUBDIRECTORY}"
        FLOWUI_INTERNAL_VIEWPORT_MANAGER=1
)

target_compile_features(flowui PUBLIC cxx_std_23)

if(AGENTIC_WORKFLOW)
    include(cmake/FlowUiAgentic.cmake)
endif()

include(cmake/FlowUiBaking.cmake)
flowui_configure_baking(flowui)

if(FLOWUI_BUILD_TESTS)
    enable_testing()
    add_subdirectory(tests/RuntimeVerification)
endif()

if(FLOWUI_INSTALL)
    include(CMakePackageConfigHelpers)

    if(NOT FLOWUI_CONFIG_CUSTOM_FONT_MSDF_PROVIDER)
    install(DIRECTORY "${FLOWUI_ARTERY_DIR}/"
        DESTINATION "${CMAKE_INSTALL_INCLUDEDIR}/external/artery-font-format"
        REGEX "/\\.git$" EXCLUDE
        REGEX "/\\.gitmodules$" EXCLUDE
        PATTERN "example.arfont" EXCLUDE
    )

    endif()
    get_property(FLOWUI_CONTENT_PROVIDER_MODULES GLOBAL PROPERTY FLOWUI_CONTENT_PROVIDER_MODULES)
    install(TARGETS flowui flowui_artery ${FLOWUI_CONTENT_PROVIDER_MODULES} ${FLOWUI_RENDERER_COMPANION_TARGETS}
        EXPORT FlowUiTargets
        ${FLOWUI_EXECUTION_HEADER_INSTALL_ARGUMENTS}
        ${FLOWUI_PLATFORM_HEADER_INSTALL_ARGUMENTS}
        ${FLOWUI_RENDERER_HEADER_INSTALL_ARGUMENTS}
        ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR}
        LIBRARY DESTINATION ${CMAKE_INSTALL_LIBDIR}
        RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR}
        INCLUDES DESTINATION ${CMAKE_INSTALL_INCLUDEDIR}
    )

    if(FLOWUI_OPTIONAL_FONT_BAKING_EXPORT)
        install(TARGETS flowui_font_baking EXPORT FlowUiFontBakingTargets
            ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR})
        install(EXPORT FlowUiFontBakingTargets FILE FlowUiFontBakingTargets.cmake
            NAMESPACE FlowUi:: DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/FlowUi)
    endif()

    if(FLOWUI_BUILD_FONT_BAKER)
        install(TARGETS flowui_font_baker
            RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR}
        )
    endif()

    if(FLOW_UI_ENABLE_BAKED_CHANGES)
        if(NOT CMAKE_CROSSCOMPILING)
            install(TARGETS flowui-dev-generate RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
        endif()
        install(FILES "${FLOWUI_BAKED_GENERATED_HPP}" DESTINATION "${CMAKE_INSTALL_INCLUDEDIR}/FlowUi/Private/Core/application/baking")
    endif()

    install(FILES include/FlowUi.hpp include/FSEL.hpp DESTINATION ${CMAKE_INSTALL_INCLUDEDIR})
    foreach(flowui_header IN LISTS FLOWUI_PUBLIC_HEADERS FLOWUI_PRIVATE_SUPPORT_HEADERS)
        get_filename_component(flowui_header_directory "${flowui_header}" DIRECTORY)
        install(FILES "${CMAKE_CURRENT_SOURCE_DIR}/include/${flowui_header}"
            DESTINATION "${CMAKE_INSTALL_INCLUDEDIR}/${flowui_header_directory}")
    endforeach()
    install(DIRECTORY include/FSEL include/devSystems DESTINATION ${CMAKE_INSTALL_INCLUDEDIR})
    flowui_install_resource_pack()
    install(FILES cmake/FlowUiStagePack.cmake DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/FlowUi)
    install(FILES cmake/FlowUiResources.cmake cmake/FlowUiCopyResources.cmake cmake/FlowUiCopyRuntime.cmake cmake/FlowUiPlatformProvider.cmake cmake/FlowUiStorageSystem.cmake cmake/FlowUiContentProviders.cmake cmake/FlowUiRenderer.cmake cmake/FlowUiExecution.cmake DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/FlowUi)
    install(FILES external/clay.h DESTINATION ${CMAKE_INSTALL_INCLUDEDIR}/external)
    install(FILES
        "${FLOWUI_GENERATED_INCLUDE_DIR}/FlowUi/Public/Core/configuration/BuildConfig.hpp"
        DESTINATION "${CMAKE_INSTALL_INCLUDEDIR}/FlowUi/Public/Core/configuration"
    )

    install(EXPORT FlowUiTargets
        FILE FlowUiTargets.cmake
        NAMESPACE FlowUi::
        DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/FlowUi
    )

    configure_package_config_file(
        ${CMAKE_CURRENT_SOURCE_DIR}/cmake/FlowUiConfig.cmake.in
        ${CMAKE_CURRENT_BINARY_DIR}/FlowUiConfig.cmake
        INSTALL_DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/FlowUi
        PATH_VARS FLOWUI_INSTALL_RESOURCE_DIRECTORY
    )

    write_basic_package_version_file(
        ${CMAKE_CURRENT_BINARY_DIR}/FlowUiConfigVersion.cmake
        VERSION ${PROJECT_VERSION}
        COMPATIBILITY SameMajorVersion
    )

    install(FILES
        ${CMAKE_CURRENT_BINARY_DIR}/FlowUiConfig.cmake
        ${CMAKE_CURRENT_BINARY_DIR}/FlowUiConfigVersion.cmake
        DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/FlowUi
    )
endif()

# Bundled shared objects remain loadable after the installed prefix is relocated.
if(UNIX AND BUILD_SHARED_LIBS)
    if(APPLE)
        set(flowui_relative_library_origin "@loader_path")
    else()
        set(flowui_relative_library_origin "$ORIGIN")
    endif()
    foreach(runtime_target flowui plutosvg plutovg msdf-atlas-gen msdfgen-core msdfgen-ext)
        if(TARGET ${runtime_target})
            get_target_property(runtime_imported ${runtime_target} IMPORTED)
            if(NOT runtime_imported)
                set_property(TARGET ${runtime_target} APPEND PROPERTY INSTALL_RPATH "${flowui_relative_library_origin}")
            endif()
        endif()
    endforeach()
    if(TARGET flowui_font_baker)
        file(RELATIVE_PATH flowui_tool_library_path "/${CMAKE_INSTALL_BINDIR}" "/${CMAKE_INSTALL_LIBDIR}")
        set_property(TARGET flowui_font_baker APPEND PROPERTY INSTALL_RPATH "${flowui_relative_library_origin}/${flowui_tool_library_path}")
    endif()
endif()
