cmake_minimum_required(VERSION 3.25)
project(FlowUiRecordingRuntime LANGUAGES C CXX)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)

get_filename_component(flowui_source "${CMAKE_CURRENT_LIST_DIR}/../../.." ABSOLUTE)
set(recording_header_base "${flowui_source}/tests/RendererTests")
set(recording_source "${recording_header_base}/recording")
include("${flowui_source}/cmake/FlowUiRenderer.cmake")
include("${flowui_source}/cmake/FlowUiPlatformProvider.cmake")
flowui_register_platform_dependencies(
    PUBLIC_HEADER_BASE_DIR "${recording_header_base}"
    PUBLIC_HEADERS
        "${recording_source}/RecordingPlatformProvider.hpp"
        "${recording_source}/RecordingPlatformOptions.hpp")

flowui_register_renderer_provider(
    SOURCES "${recording_source}/RecordingRendererService.cpp"
            "${recording_source}/RecordingRendererViewport.cpp"
    PUBLIC_HEADER_BASE_DIR "${recording_header_base}"
    PUBLIC_HEADERS
        "${recording_source}/RecordingGraphicsTypes.hpp"
        "${recording_source}/RecordingLifecycleTrace.hpp"
        "${recording_source}/RecordingPlatformBridge.hpp"
        "${recording_source}/RecordingRendererFwd.hpp"
        "${recording_source}/RecordingRendererService.hpp"
        "${recording_source}/RecordingRendererTypes.hpp"
        "${recording_source}/RecordingViewportController.hpp"
        "${recording_source}/RecordingViewportTypes.hpp"
        "${recording_header_base}/RecordingResourceOps.hpp")
set(FLOWUI_RENDERER_MANIFEST_HEADER "recording/RecordingRendererTypes.hpp" CACHE STRING "" FORCE)
set(FLOWUI_RENDERER_MANIFEST_TYPE "::FlowUi::test::recording_resources::RecordingRendererManifest" CACHE STRING "" FORCE)
set(FLOWUI_RENDERER_SERVICE_HEADER "recording/RecordingRendererService.hpp" CACHE STRING "" FORCE)
set(FLOWUI_RENDERER_RESOURCE_OPS_HEADER "RecordingResourceOps.hpp" CACHE STRING "" FORCE)
set(FLOWUI_RENDERER_FORWARD_HEADER "recording/RecordingRendererFwd.hpp" CACHE STRING "" FORCE)
set(FLOWUI_RENDERER_PLATFORM_BRIDGE_HEADER "recording/RecordingPlatformBridge.hpp" CACHE STRING "" FORCE)
set(FLOWUI_PLATFORM_PROVIDER_HEADER "recording/RecordingPlatformProvider.hpp" CACHE STRING "" FORCE)
set(FLOWUI_PLATFORM_PROVIDER_TYPE "::FlowUi::test::recording_resources::RecordingPlatformProviderService" CACHE STRING "" FORCE)
set(FLOWUI_PLATFORM_OPTIONS_HEADER "recording/RecordingPlatformOptions.hpp" CACHE STRING "" FORCE)
set(FLOWUI_PLATFORM_OPTIONS_TYPE "::FlowUi::test::recording_resources::RecordingPlatformOptions" CACHE STRING "" FORCE)
set(FLOWUI_PLATFORM_OPTIONS_REVISION 1 CACHE STRING "" FORCE)
set(FLOWUI_PLATFORM_REVISION 1 CACHE STRING "" FORCE)
set(FLOWUI_PLATFORM_POLICY 4 CACHE STRING "" FORCE)
set(FLOWUI_RENDERER_REVISION 1 CACHE STRING "" FORCE)
set(FLOWUI_RENDERER_POLICY 0 CACHE STRING "" FORCE)
set(FLOWUI_VIEWPORT_INTEROP OFF CACHE BOOL "" FORCE)
set(FLOW_UI_DEV_MODE OFF CACHE BOOL "" FORCE)
set(AGENTIC_WORKFLOW OFF CACHE BOOL "" FORCE)
set(FLOWUI_BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(FLOWUI_BUILD_FONT_BAKER OFF CACHE BOOL "" FORCE)
set(CMAKE_DISABLE_FIND_PACKAGE_Vulkan TRUE CACHE BOOL "" FORCE)
set(CMAKE_DISABLE_FIND_PACKAGE_glfw3 TRUE CACHE BOOL "" FORCE)
set(CMAKE_DISABLE_FIND_PACKAGE_glslang TRUE CACHE BOOL "" FORCE)
add_subdirectory("${flowui_source}" flowui)

foreach(forbidden_header IN ITEMS
        vulkan/vulkan.h vulkan/vulkan_core.h vulkan/vulkan.hpp GLFW/glfw3.h GLFW/glfw3native.h vk_mem_alloc.h)
    get_filename_component(forbidden_directory "${forbidden_header}" DIRECTORY)
    file(MAKE_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/forbidden-sdk/${forbidden_directory}")
    file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/forbidden-sdk/${forbidden_header}"
        "#error Recording renderer and host must not include native SDK headers\n")
endforeach()
target_include_directories(flowui BEFORE PUBLIC "$<BUILD_INTERFACE:${CMAKE_CURRENT_BINARY_DIR}/forbidden-sdk>")

add_executable(flowui_runtime_recording_tests ../RecordingRuntime.cpp)
set_target_properties(flowui_runtime_recording_tests PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/bin")
target_link_libraries(flowui_runtime_recording_tests PRIVATE FlowUi::FlowUi)
target_compile_features(flowui_runtime_recording_tests PRIVATE cxx_std_23)
flowui_package_resources(flowui_runtime_recording_tests)

option(RESOURCE_TEST_DEFER_PREPARATION "Exercise pending resource layouts on manual owner turns" OFF)
if(RESOURCE_TEST_DEFER_PREPARATION)
    foreach(target IN ITEMS flowui flowui_runtime_recording_tests)
        target_include_directories(${target} PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/../Resources")
        target_compile_definitions(${target} PRIVATE
            FLOWUI_RESOURCE_SERVICE_HEADER="DeferredService.hpp"
            FLOWUI_RESOURCE_SERVICE_TYPE=::FlowUi::test::DeferredService)
    endforeach()
endif()

enable_testing()
foreach(scenario IN ITEMS launch windows frame wake teardown)
    add_test(NAME flowui.runtime.recording.${scenario} COMMAND flowui_runtime_recording_tests ${scenario})
    set_tests_properties(flowui.runtime.recording.${scenario} PROPERTIES LABELS runtime-cutover TIMEOUT 60)
endforeach()

add_subdirectory(../Resources Resources)
