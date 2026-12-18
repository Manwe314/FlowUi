cmake_minimum_required(VERSION 3.25)
if(NOT CMAKE_GENERATOR STREQUAL "Ninja")
    message(FATAL_ERROR "Use -G Ninja for single-config builds and command capture")
endif()
include(cmake/Profiles.cmake)
project(FlowUiBenchmarks LANGUAGES C CXX)

option(BENCH_TESTS "Build benchmark runner tests" ON)
set(BENCH_FLOWUI_SOURCE "${CMAKE_CURRENT_LIST_DIR}/.." CACHE PATH "FlowUi source tree")
set(CMAKE_POSITION_INDEPENDENT_CODE ON)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

include("${BENCH_FLOWUI_SOURCE}/cmake/FlowUi.cmake")
flowui_configure(BROWSER ${benchBrowser} DEV_MODE ${benchProfile} BAKED_CHANGES OFF
    FSELI ${benchFsel} ICON_MANAGER ${benchIcons} RUNTIME_FONT_BAKING ${benchRuntimeBaking})
flowui_configure_advanced(BUILD_TESTS OFF INSTALL OFF BUILD_FONT_BAKER OFF
    AGENTIC_WORKFLOW ${benchProfile} DEV_CAPTURE_CLAY ${benchClay}
    DEV_TIMING_LEVEL ${benchTiming} DEV_ERROR_LEVEL 2)
if(benchRecording OR benchMicro)
    set(providerFile "${BENCH_FLOWUI_SOURCE}/tests/RendererTests/recording/Providers.cmake")
    if(NOT EXISTS "${providerFile}")
        message(FATAL_ERROR "The recording benchmark requires ${providerFile}")
    endif()
    include("${providerFile}")
endif()
add_subdirectory("${BENCH_FLOWUI_SOURCE}" flowui-build EXCLUDE_FROM_ALL)

add_library(bench_options INTERFACE)
target_compile_features(bench_options INTERFACE cxx_std_23)
target_include_directories(bench_options INTERFACE
    "${CMAKE_CURRENT_SOURCE_DIR}" "${CMAKE_CURRENT_SOURCE_DIR}/include"
    "${CMAKE_CURRENT_BINARY_DIR}/generated")
target_compile_definitions(bench_options INTERFACE
    BENCH_RECORDING=${benchRecording} BENCH_PROFILE=${benchProfile}
    BENCH_BROWSER=${benchBrowser} BENCH_MICRO=${benchMicro}
    BENCH_MANIFEST_HASH="${manifestHash}" BENCH_PROFILES_HASH="${profilesHash}")

set(benchTarget "flowui_bench_${BENCH_HOST}")
if(benchBrowser)
    include(cmake/BrowserPilot.cmake)
    add_executable(${benchTarget} src/hosts/Browser.cpp Workloads/Tiles.cpp src/Runner.cpp)
elseif(benchMicro)
    add_executable(${benchTarget} src/hosts/Micro.cpp)
else()
    find_package(Threads REQUIRED)
    add_library(bench_core STATIC src/Runner.cpp src/Plan.cpp src/Registry.cpp src/ResultWriter.cpp)
    set_target_properties(bench_core PROPERTIES CXX_EXTENSIONS OFF)
    target_link_libraries(bench_core PUBLIC bench_options Threads::Threads)
    add_executable(${benchTarget} src/Main.cpp src/hosts/FlowHost.cpp Workloads/Tiles.cpp)
    target_link_libraries(${benchTarget} PRIVATE bench_core)
endif()
if(NOT benchMicro)
    target_sources(${benchTarget} PRIVATE Workloads/Scene.cpp)
    include(cmake/Scenes.cmake)
endif()
set_target_properties(${benchTarget} PROPERTIES CXX_EXTENSIONS OFF
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/bin")
target_link_libraries(${benchTarget} PRIVATE bench_options FlowUi::FlowUi)
if(NOT benchRecording AND NOT benchBrowser AND NOT benchMicro)
    # Private source-built observers use the same provider headers as the library.
    target_link_libraries(${benchTarget} PRIVATE FlowUi::VulkanInterop)
    get_directory_property(glfwTarget DIRECTORY "${BENCH_FLOWUI_SOURCE}"
        DEFINITION FLOWUI_GLFW_TARGET)
    if(NOT glfwTarget)
        message(FATAL_ERROR "The desktop host requires the stock GLFW platform provider")
    elseif(NOT TARGET "${glfwTarget}")
        find_package(glfw3 REQUIRED)
    endif()
    target_link_libraries(${benchTarget} PRIVATE ${glfwTarget})
endif()
if(benchRecording OR BENCH_HOST STREQUAL "native")
    add_executable(flowui_bench_lifetime Workloads/Lifetime.cpp Workloads/Tiles.cpp)
    target_link_libraries(flowui_bench_lifetime PRIVATE bench_options FlowUi::FlowUi)
    if(NOT benchRecording)
        target_link_libraries(flowui_bench_lifetime PRIVATE FlowUi::VulkanInterop ${glfwTarget})
    endif()
    set_target_properties(flowui_bench_lifetime PROPERTIES CXX_EXTENSIONS OFF
        RUNTIME_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/bin")
    add_dependencies(${benchTarget} flowui_bench_lifetime)
    add_executable(flowui_bench_input Workloads/Input.cpp)
    target_link_libraries(flowui_bench_input PRIVATE bench_options FlowUi::FlowUi)
    if(NOT benchRecording)
        target_link_libraries(flowui_bench_input PRIVATE FlowUi::VulkanInterop ${glfwTarget})
    endif()
    set_target_properties(flowui_bench_input PROPERTIES CXX_EXTENSIONS OFF
        RUNTIME_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/bin")
    # Both programs consume the same staged resource pack in this build tree.
    add_dependencies(${benchTarget} flowui_bench_input)
endif()
if(benchProfile)
    add_dependencies(${benchTarget} flowui-agent)
    file(GENERATE OUTPUT "agent-$<CONFIG>.txt" CONTENT "$<TARGET_FILE:flowui-agent>\n")
endif()
flowui_package_resources(${benchTarget})
file(GENERATE OUTPUT "runner-$<CONFIG>.txt" CONTENT "$<TARGET_FILE:${benchTarget}>\n")
include(cmake/BuildFacts.cmake)

if(BENCH_TESTS AND benchBrowser)
    enable_testing()
    find_package(Python3 3.10 QUIET COMPONENTS Interpreter)
    if(Python3_Interpreter_FOUND)
        add_test(NAME bench.browser COMMAND "${Python3_EXECUTABLE}" -B
            "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_browser.py" "$<TARGET_FILE:${benchTarget}>")
        set_tests_properties(bench.browser PROPERTIES TIMEOUT 90 SKIP_RETURN_CODE 77
            ENVIRONMENT "TMPDIR=${CMAKE_CURRENT_BINARY_DIR}")
    endif()
elseif(BENCH_TESTS AND benchMicro)
    enable_testing()
    add_test(NAME bench.registry COMMAND ${benchTarget} --list)
    add_test(NAME bench.micro COMMAND ${benchTarget} --smoke)
elseif(BENCH_TESTS AND NOT benchBrowser)
    enable_testing()
    add_executable(flowui_bench_tests tests/RunnerTests.cpp)
    target_link_libraries(flowui_bench_tests PRIVATE bench_core)
    set_target_properties(flowui_bench_tests PROPERTIES CXX_EXTENSIONS OFF)
    add_test(NAME bench.runner COMMAND flowui_bench_tests)
    add_test(NAME bench.registry COMMAND ${benchTarget} --list)
    if(benchRecording)
        add_executable(flowui_bench_tiles_tests tests/TilesTests.cpp Workloads/Tiles.cpp)
        target_link_libraries(flowui_bench_tiles_tests PRIVATE bench_core FlowUi::FlowUi)
        set_target_properties(flowui_bench_tiles_tests PROPERTIES CXX_EXTENSIONS OFF)
        add_test(NAME bench.tiles COMMAND flowui_bench_tiles_tests)
    endif()
    find_package(Python3 3.10 QUIET COMPONENTS Interpreter)
    if(Python3_Interpreter_FOUND)
        add_test(NAME bench.plan COMMAND "${Python3_EXECUTABLE}" -B
            "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_plan.py")
        set_tests_properties(bench.plan PROPERTIES ENVIRONMENT "TMPDIR=${CMAKE_CURRENT_BINARY_DIR}")
        add_test(NAME bench.analysis COMMAND "${Python3_EXECUTABLE}" -B
            "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_analysis.py")
        if(TARGET flowui_bench_input)
            add_test(NAME bench.inputs COMMAND "${Python3_EXECUTABLE}" -B
                "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_inputs.py" "$<TARGET_FILE:${benchTarget}>")
            set_tests_properties(bench.inputs PROPERTIES TIMEOUT 90
                ENVIRONMENT "TMPDIR=${CMAKE_CURRENT_BINARY_DIR}")
        endif()
        add_test(NAME bench.diagnostics COMMAND "${Python3_EXECUTABLE}" -B
            "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_diagnostics.py")
        add_test(NAME bench.campaign COMMAND "${Python3_EXECUTABLE}" -B
            "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_campaign.py")
        set_tests_properties(bench.campaign PROPERTIES ENVIRONMENT "TMPDIR=${CMAKE_CURRENT_BINARY_DIR}")
        set_tests_properties(bench.analysis PROPERTIES ENVIRONMENT
            "TMPDIR=${CMAKE_CURRENT_BINARY_DIR};MPLCONFIGDIR=${CMAKE_CURRENT_BINARY_DIR}/matplotlib")
        if(benchRecording)
            foreach(case IN ITEMS windows.concurrent windows.churn windows.restore
                    lifecycle.start interaction.shortcuts interaction.popup)
                add_test(NAME "bench.${case}" COMMAND flowui_bench_lifetime "${case}" 4 recording smoke)
            endforeach()
            add_test(NAME bench.lifecycle.reopen COMMAND flowui_bench_lifetime lifecycle.start 0 recording smoke reopen)
            add_test(NAME bench.recording COMMAND "${Python3_EXECUTABLE}" -B
                "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_recording.py" "$<TARGET_FILE:${benchTarget}>")
            add_test(NAME bench.scenes COMMAND "${Python3_EXECUTABLE}" -B
                "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_scenes.py" "$<TARGET_FILE:${benchTarget}>")
            set_tests_properties(bench.recording bench.scenes PROPERTIES TIMEOUT 90
                ENVIRONMENT "TMPDIR=${CMAKE_CURRENT_BINARY_DIR}")
        endif()
    endif()
endif()
