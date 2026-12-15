cmake_minimum_required(VERSION 3.25)
project(FlowUiPackFixture NONE)

if(CONSUMER)
    find_package(FlowUi CONFIG REQUIRED)
    foreach(key IN ITEMS DIRECTORY INVENTORY FILES SUBDIRECTORY)
        get_target_property(value FlowUi::FlowUi FLOWUI_RESOURCE_${key})
        file(WRITE "${CMAKE_BINARY_DIR}/${key}.txt" "${value}")
    endforeach()
    return()
endif()

include("${modules}/FlowUiRenderer.cmake")
set(FLOWUI_CONFIG_CUSTOM_RENDERER 1)
set(FLOWUI_RESOURCE_SUBDIRECTORY "fixture pack")
set(FLOWUI_INSTALL_RESOURCE_DIRECTORY "share/${FLOWUI_RESOURCE_SUBDIRECTORY}")
set(FLOWUI_GENERATED_INCLUDE_DIR "${CMAKE_BINARY_DIR}/include")
set(AGENTIC_WORKFLOW ON)
if(mode STREQUAL "Source")
    flowui_register_renderer_provider(SHADER_DIRECTORY "module source")
elseif(mode STREQUAL "Generated")
    set(output "${CMAKE_BINARY_DIR}/generated/nested/module")
    add_custom_command(OUTPUT "${output}"
        COMMAND "${CMAKE_COMMAND}" -E make_directory "${CMAKE_BINARY_DIR}/generated/nested"
        COMMAND "${CMAKE_COMMAND}" -E copy "${CMAKE_SOURCE_DIR}/module source/first" "${output}"
        DEPENDS "${CMAKE_SOURCE_DIR}/module source/first" VERBATIM)
    add_custom_target(generate_modules DEPENDS "${output}")
    flowui_register_renderer_provider(SHADER_DIRECTORY "${CMAKE_BINARY_DIR}/generated"
        SHADER_TARGET generate_modules SHADER_OUTPUTS "${output}")
elseif(mode STREQUAL "Invalid")
    add_custom_target(producer DEPENDS "module source/first")
    flowui_register_renderer_provider(${invalid_arguments})
endif()

include("${modules}/FlowUiResourcePack.cmake")
foreach(application IN ITEMS first_app second_app)
    add_custom_target(${application} DEPENDS flowui_resources)
endforeach()
flowui_install_resource_pack()

# Use the production configuration template and a metadata-only interface target.
add_library(FlowUi INTERFACE)
install(TARGETS FlowUi EXPORT FlowUiTargets)
install(EXPORT FlowUiTargets NAMESPACE FlowUi:: DESTINATION cmake)
set(FLOWUI_CONFIG_DEFAULT_FONT_BAKING 0)
set(FLOWUI_ENABLE_RUNTIME_FONT_BAKING 0)
include(CMakePackageConfigHelpers)
configure_package_config_file("${modules}/FlowUiConfig.cmake.in" "${CMAKE_BINARY_DIR}/FlowUiConfig.cmake"
    INSTALL_DESTINATION cmake PATH_VARS FLOWUI_INSTALL_RESOURCE_DIRECTORY)
install(FILES "${CMAKE_BINARY_DIR}/FlowUiConfig.cmake" "${modules}/FlowUiResources.cmake" DESTINATION cmake)
