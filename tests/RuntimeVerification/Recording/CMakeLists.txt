cmake_minimum_required(VERSION 3.25)
project(FlowUiRecordingRuntime LANGUAGES C CXX)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)

get_filename_component(flowui_source "${CMAKE_CURRENT_LIST_DIR}/../../.." ABSOLUTE)
include("${flowui_source}/cmake/FlowUi.cmake")
option(FLOWUI_TEST_CPU_NATIVE_VIEWPORT "Verify native viewport RGBA bytes without a GPU" OFF)
include("${flowui_source}/tests/RendererTests/recording/Providers.cmake")

option(RESOURCE_TEST_DEFER_PREPARATION "Exercise pending resource layouts on manual owner turns" OFF)
if(RESOURCE_TEST_DEFER_PREPARATION)
    set(_flowui_resource_service_header "DeferredService.hpp")
    set(_flowui_resource_service_type "::FlowUi::test::DeferredService")
endif()
add_subdirectory("${flowui_source}" flowui)

foreach(forbidden_header IN ITEMS
        vulkan/vulkan.h vulkan/vulkan_core.h vulkan/vulkan.hpp GLFW/glfw3.h GLFW/glfw3native.h vk_mem_alloc.h)
    get_filename_component(forbidden_directory "${forbidden_header}" DIRECTORY)
    file(MAKE_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/forbidden-sdk/${forbidden_directory}")
    file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/forbidden-sdk/${forbidden_header}"
        "#error Recording renderer and host must not include native SDK headers\n")
endforeach()
target_include_directories(flowui BEFORE PUBLIC "$<BUILD_INTERFACE:${CMAKE_CURRENT_BINARY_DIR}/forbidden-sdk>")

include(../../CMake/RegisterCase.cmake)
enable_testing()
add_subdirectory(../../cases/storage storage)
# TSan owns global allocation interception. Exercise the real concurrent
# publication and retirement paths separately from cold-launch fault injection.
if(CMAKE_CXX_FLAGS MATCHES "-fsanitize=thread")
    return()
endif()
add_executable(flowui_runtime_recording_tests ../../cases/runtime/RecordingRuntime.cpp)
set_target_properties(flowui_runtime_recording_tests PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/bin")
target_link_libraries(flowui_runtime_recording_tests PRIVATE FlowUi::FlowUi)
target_compile_features(flowui_runtime_recording_tests PRIVATE cxx_std_23)
flowui_package_resources(flowui_runtime_recording_tests)

add_executable(flowui_allocation_probe ../../cases/runtime/Allocation.cpp)
target_link_libraries(flowui_allocation_probe PRIVATE FlowUi::FlowUi)
flowui_package_resources(flowui_allocation_probe)
flowui_register_case(ID flowui.runtime.recording.allocation TARGET flowui_allocation_probe
    ARGS allocation LABELS runtime recording allocation REQUIRES recording TIMEOUT 60)

if(RESOURCE_TEST_DEFER_PREPARATION)
    target_include_directories(flowui PRIVATE "${FLOWUI_TEST_ROOT}/cases/resources")
    target_include_directories(flowui_runtime_recording_tests PRIVATE "${FLOWUI_TEST_ROOT}/cases/resources")
    target_include_directories(flowui_allocation_probe PRIVATE "${FLOWUI_TEST_ROOT}/cases/resources")
endif()

set(recording_scenarios launch renderer_options windows frame clipboard wake suspension pointer recovery teardown)
if(FLOWUI_TEST_CPU_NATIVE_VIEWPORT)
    target_compile_definitions(flowui PUBLIC FLOWUI_TEST_CPU_NATIVE_VIEWPORT=1)
    list(APPEND recording_scenarios viewport_pixels)
endif()
get_target_property(has_standard_elements FlowUi::FlowUi FLOWUI_CONFIG_FSELI)
if(has_standard_elements)
    list(APPEND recording_scenarios fsel_pointer)
endif()
foreach(scenario IN LISTS recording_scenarios)
    flowui_register_case(ID flowui.runtime.recording.${scenario} TARGET flowui_runtime_recording_tests
        ARGS ${scenario} LABELS runtime recording p0 REQUIRES recording TIMEOUT 60)
endforeach()
add_subdirectory(../Resources Resources)
include(../../CMake/Suite.cmake)

flowui_contract(renderer resources render/Resources)
