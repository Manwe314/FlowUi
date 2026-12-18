cmake_minimum_required(VERSION 3.25)
include("${CMAKE_CURRENT_LIST_DIR}/FlowUiFields.cmake")

set(reference [=[# FlowUi CMake settings

<!-- Generated from cmake/FlowUiFields.cmake with cmake -P cmake/FlowUiSettingsReference.cmake. -->

See the [integration guide](CMakeIntegration.md) for complete projects. Include
[`FlowUi.cmake`](cmake/FlowUi.cmake) and call these optional functions in the
directory that adds FlowUi, before `add_subdirectory`. A normal variable takes priority
over a cache entry, then a function argument, then the default. Each keyword maps to
`FLOWUI_<KEYWORD>`. For example, `-DFLOWUI_FSELI=OFF` overrides `flowui_configure(FSELI ON)`.

Use explicit `ON` or `OFF` for booleans. A `native` default is on outside the browser.
A `standalone-native` default is on only when configuring FlowUi itself for a native build.
Developer mode requires FSELI. Omit a setting to follow its default on each configure.

]=])

foreach(group IN ITEMS common advanced)
    if(group STREQUAL "common")
        string(APPEND reference "## `flowui_configure`\n\n")
    else()
        string(APPEND reference "## `flowui_configure_advanced`\n\n")
    endif()
    string(APPEND reference "| Keyword | Values | Default | Effect |\n|---|---|---|---|\n")
    foreach(key IN LISTS _flowui_${group})
        string(REPLACE "," ", " type "${_flowui_type_${key}}")
        string(APPEND reference "| `${key}` | ${type} | `${_flowui_default_${key}}` | ${_flowui_help_${key}} |\n")
    endforeach()
    string(APPEND reference "\n")
endforeach()

string(APPEND reference [=[## `flowui_configure_providers`

Each domain starts a block. Use `FLOWUI_PROVIDER_<DOMAIN>_<FIELD>` to set or
override any field individually. Each replacement needs `HEADER` and `TYPE`.
All domains accept `SOURCES`, `TARGETS` and `PACKAGES`. The table lists further
fields. The browser bundle owns execution, platform and rendering.

| Domain | Native | Browser | Also required | Also accepted |
|---|---|---|---|---|
]=])
foreach(domain IN LISTS _flowui_provider_domains)
    set(required "${_flowui_required_${domain}}")
    set(optional "${_flowui_provider_fields_${domain}}")
    list(REMOVE_ITEM optional ${required} SOURCES TARGETS PACKAGES)
    list(REMOVE_ITEM required HEADER TYPE)
    foreach(column IN ITEMS required optional)
        if(${column})
            list(JOIN ${column} "`, `" ${column})
            set(${column} "`${${column}}`")
        else()
            set(${column} "—")
        endif()
    endforeach()
    string(APPEND reference "| `${domain}` | ${_flowui_native_${domain}} | ${_flowui_browser_${domain}} | ${required} | ${optional} |\n")
endforeach()
string(APPEND reference [=[

Register the public options header for both execution and platform. A shared
renderer file set may supply the platform options header. Generated shaders need
all three shader fields. Relative source and public paths use the directory
adding FlowUi, or the FlowUi root for a standalone build. A list override
replaces the full field. Quote semicolon-separated lists on the command line.

| Field | Values | Meaning |
|---|---|---|
]=])
foreach(key IN LISTS _flowui_provider_fields)
    string(REPLACE "," ", " type "${_flowui_type_${key}}")
    string(APPEND reference "| `${key}` | ${type} | ${_flowui_help_${key}} |\n")
endforeach()
string(APPEND reference [=[

## Migration

Use a fresh build directory. Replace old cache entries and normal variables
with the following inputs. FlowUi ignores a parent's generic `AGENTIC_WORKFLOW`
and warns about the new name.

| Retired input | Replacement |
|---|---|
]=])
foreach(old IN LISTS _flowui_retired)
    string(APPEND reference "| `${old}` | `${_flowui_replacement_${old}}` |\n")
endforeach()

set(output "${CMAKE_CURRENT_LIST_DIR}/../docs/api/cmake-settings.md")
if(check)
    file(READ "${output}" current)
    if(NOT current STREQUAL reference)
        message(FATAL_ERROR "Refresh the settings reference with cmake -P cmake/FlowUiSettingsReference.cmake")
    endif()
else()
    file(WRITE "${output}" "${reference}")
endif()
