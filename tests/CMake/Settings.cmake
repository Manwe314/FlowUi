cmake_minimum_required(VERSION 3.25)
include("${CMAKE_CURRENT_LIST_DIR}/../../cmake/FlowUi.cmake")
set(PROJECT_IS_TOP_LEVEL OFF)
set(CMAKE_INSTALL_DATADIR share)
set(CMAKE_INSTALL_BINDIR bin)
if(WIN32)
    set(expected_install "bin/my pack")
else()
    set(expected_install "share/my pack")
endif()

# Each expected fatal diagnostic runs in its own script process. No compiler,
# vendor packages or files in the caller's cache are needed.
function(check_rejection case diagnostic command)
    if(DEFINED probe)
        if(probe STREQUAL case)
            cmake_language(CALL "${command}" ${ARGN})
            _flowui_resolve()
        endif()
        return()
    endif()
    execute_process(COMMAND "${CMAKE_COMMAND}" "-Dprobe=${case}" -P "${CMAKE_CURRENT_LIST_FILE}"
        RESULT_VARIABLE status OUTPUT_VARIABLE output ERROR_VARIABLE errors)
    string(REGEX REPLACE "[ \n\t\r]+" " " errors "${errors}")
    if(status EQUAL 0 OR NOT errors MATCHES "${diagnostic}")
        message(FATAL_ERROR "${case} expected '${diagnostic}' but received '${output} ${errors}'")
    endif()
endfunction()

function(repeat_domain)
    flowui_configure_providers(TEXT_LAYOUT HEADER Layout.hpp)
    flowui_configure_providers(TEXT_LAYOUT TYPE ::Layout)
endfunction()

function(empty_request)
    flowui_configure(DEV_MODE "")
endfunction()

function(browser_conflict)
    flowui_configure(BROWSER ON)
    flowui_configure_providers(RENDERER HEADER Other.hpp)
endfunction()

function(browser_package)
    flowui_configure(BROWSER ON)
    if(probe STREQUAL "shared")
        set(BUILD_SHARED_LIBS ON PARENT_SCOPE)
    else()
        flowui_configure_advanced(INSTALL ON)
    endif()
endfunction()

function(icon_conflict)
    flowui_configure(ICON_MANAGER OFF)
    flowui_configure_providers(ICON_RASTER HEADER Raster.hpp TYPE ::Raster)
endfunction()

check_rejection(unknown "Unknown flowui_configure" flowui_configure UNKNOWN ON)
check_rejection(empty "Empty FLOWUI_DEV_MODE" empty_request)
check_rejection(missing "Missing value for FLOWUI_DEV_MODE" flowui_configure DEV_MODE ICON_MANAGER ON)
check_rejection(duplicate "Duplicate FLOWUI_DEV_MODE" flowui_configure DEV_MODE ON DEV_MODE OFF)
check_rejection(boolean "invalid boolean" flowui_configure DEV_MODE OF)
check_rejection(level "invalid value" flowui_configure_advanced DEV_MEMORY_LEVEL 5)
check_rejection(dev "requires FLOWUI_FSELI=ON" flowui_configure DEV_MODE ON FSELI OFF)
check_rejection(capture "requires FLOWUI_DEV_MODE=ON" flowui_configure_advanced DEV_CAPTURE_CLAY ON)
check_rejection(agentic "requires FLOWUI_DEV_MODE=ON" flowui_configure_advanced AGENTIC_WORKFLOW ON)
check_rejection(interop "requires FLOWUI_VIEWPORT_INTEROP=OFF" flowui_configure BROWSER ON VIEWPORT_INTEROP ON)
check_rejection(install "requires FLOWUI_INSTALL=OFF" browser_package)
check_rejection(shared "requires BUILD_SHARED_LIBS=OFF" browser_package)
check_rejection(browser "owns RENDERER" browser_conflict)
check_rejection(icons "cannot select ICON_RASTER" icon_conflict)
check_rejection(legacy "COMPILE_FSELI -> FLOWUI_FSELI" set COMPILE_FSELI OFF)
check_rejection(fact "is internal to FlowUi" set FLOWUI_CONFIG_DEV_MODE ON)
check_rejection(domain "Duplicate FlowUi provider" repeat_domain)
check_rejection(field "Duplicate FLOWUI_PROVIDER_TEXT_LAYOUT_TYPE"
    flowui_configure_providers TEXT_LAYOUT TYPE ::First TYPE ::Second)
check_rejection(incomplete "requires FLOWUI_PROVIDER_TRANSLATORS_TYPE"
    flowui_configure_providers TRANSLATORS HEADER Pack.hpp)
check_rejection(font_type "requires FLOWUI_PROVIDER_FONT_MSDF_TYPE"
    flowui_configure_providers FONT_MSDF HEADER Font.hpp)
check_rejection(icon_header "requires FLOWUI_PROVIDER_ICON_RASTER_HEADER"
    flowui_configure_providers ICON_RASTER TYPE ::Raster)
check_rejection(header "safe relative include token" flowui_configure_providers FONT_MSDF HEADER ../Font.hpp TYPE ::Font)
check_rejection(target "requires target" flowui_configure_providers ICON_RASTER HEADER Icons.hpp TYPE ::Icons TARGETS Missing)
check_rejection(package "relocatable package names" flowui_configure_providers TEXT_LAYOUT PACKAGES ../LocalPackage)
check_rejection(mode "Blocking,CallbackDriven" flowui_configure_providers EXECUTION MODE Callback)
check_rejection(revision "positive integer revision" flowui_configure_providers PLATFORM OPTIONS_REVISION 0)
check_rejection(mask "operation mask" flowui_configure_providers STORAGE HEADER Store.hpp TYPE ::Store REVISION 1 POLICY 4294967296)
check_rejection(fields "Unknown FlowUi provider field" set FLOWUI_PROVIDER_STORAGE_UNKNOWN 1)
check_rejection(base "under PUBLIC_HEADER_BASE_DIR" flowui_configure_providers
    EXECUTION HEADER Driver.hpp TYPE ::Driver MODE Blocking SOURCES Driver.cpp
    OPTIONS_HEADER Options.hpp OPTIONS_TYPE ::Options OPTIONS_REVISION 1 PUBLIC_HEADERS ../Options.hpp)
if(DEFINED probe)
    return()
endif()

find_package(Python3 REQUIRED COMPONENTS Interpreter)
execute_process(COMMAND "${Python3_EXECUTABLE}" -B "${CMAKE_CURRENT_LIST_DIR}/../probes/config/matrix.py"
    "${CMAKE_COMMAND}" COMMAND_ERROR_IS_FATAL ANY)

flowui_configure()
flowui_configure_advanced()
flowui_configure_providers()
flowui_configure(DEV_MODE ON)
flowui_configure(ICON_MANAGER OFF)
flowui_configure_advanced(DEV_TIMING_LEVEL 0 RESOURCE_SUBDIRECTORY "my pack")
flowui_configure_providers(
    TEXT_LAYOUT HEADER Layout.hpp TYPE ::Layout SOURCES "a.cpp;b.cpp" "with space.cpp"
    STORAGE HEADER Store.hpp TYPE ::Store REVISION 1 POLICY 0)
set(FLOWUI_DEV_MODE no CACHE STRING "")
set(FLOWUI_ICON_MANAGER OFF CACHE BOOL "")
set(FLOWUI_ICON_MANAGER yes)
set(FLOWUI_PROVIDER_TEXT_LAYOUT_TYPE ::Override CACHE STRING "")
set(AGENTIC_WORKFLOW ON)
_flowui_resolve()
if(FLOWUI_DEV_MODE OR FLOWUI_DEV_CAPTURE_CLAY OR FLOWUI_AGENTIC_WORKFLOW OR NOT FLOWUI_ICON_MANAGER OR
   NOT FLOWUI_DEV_TIMING_LEVEL STREQUAL "0" OR NOT FLOWUI_PROVIDER_STORAGE_POLICY STREQUAL "0" OR
   NOT FLOWUI_PROVIDER_TEXT_LAYOUT_TYPE STREQUAL "::Override" OR NOT FLOWUI_FSELI OR
   NOT FLOWUI_INSTALL_RESOURCE_DIRECTORY STREQUAL expected_install OR FLOWUI_BUILD_FONT_BAKER OR
   FLOWUI_INSTALL OR FLOWUI_BUILD_TESTS OR NOT FLOWUI_BAKED_CHANGES OR NOT FLOWUI_VIEWPORT_INTEROP)
    message(FATAL_ERROR "Unexpected merged settings or embedded defaults.")
endif()
if(DEFINED CACHE{FLOWUI_FSELI} OR DEFINED CACHE{FLOWUI_DEV_TIMING_LEVEL} OR
   DEFINED CACHE{FLOWUI_PROVIDER_TEXT_LAYOUT_SOURCES} OR NOT "$CACHE{FLOWUI_ICON_MANAGER}" STREQUAL "OFF")
    message(FATAL_ERROR "Resolving FlowUi modified the parent cache.")
endif()
set(base "${CMAKE_CURRENT_SOURCE_DIR}")
if(NOT FLOWUI_PROVIDER_TEXT_LAYOUT_SOURCES STREQUAL "${base}/a.cpp;${base}/b.cpp;${base}/with space.cpp")
    message(FATAL_ERROR "Provider source paths lost list boundaries or spaces.")
endif()
