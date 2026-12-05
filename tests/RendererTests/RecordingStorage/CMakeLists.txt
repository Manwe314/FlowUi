cmake_minimum_required(VERSION 3.25)
project(FlowUiRecordingStorageConformance LANGUAGES CXX)

get_filename_component(FLOWUI_SOURCE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../../.." ABSOLUTE)
find_package(Threads REQUIRED)
set(FLOWUI_RECORDING_DEV_MODE 1 CACHE STRING "Compile storage development observations")
set(FLOWUI_RECORDING_DIRECT_MAPPING 1 CACHE STRING "Expose optional persistent mapped writes")
file(MAKE_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/include/FlowUi/Public/Core/configuration")
configure_file(BuildConfig.hpp.in "${CMAKE_CURRENT_BINARY_DIR}/include/FlowUi/Public/Core/configuration/BuildConfig.hpp" @ONLY)
add_executable(flowui_recording_storage_tests
    RecordingStorageTests.cpp
    "${FLOWUI_SOURCE_DIR}/src/FlowUi/Private/Providers/storage/flowStorage/FlowStorageSystem.cpp")
target_compile_features(flowui_recording_storage_tests PRIVATE cxx_std_23)
target_include_directories(flowui_recording_storage_tests PRIVATE
    "${CMAKE_CURRENT_BINARY_DIR}/include"
    "${FLOWUI_SOURCE_DIR}/include"
    "${FLOWUI_SOURCE_DIR}/external"
    "${FLOWUI_SOURCE_DIR}/tests"
    "${FLOWUI_SOURCE_DIR}/tests/RendererTests")
target_link_libraries(flowui_recording_storage_tests PRIVATE Threads::Threads)
enable_testing()
add_test(NAME flowui.renderer.actual_recording_storage COMMAND flowui_recording_storage_tests)
set_tests_properties(flowui.renderer.actual_recording_storage PROPERTIES TIMEOUT 30)

add_executable(flowui_recording_platform_tests
    RecordingPlatformTests.cpp
    ../../DevSystemsTests/ErrorReportingStub.cpp)
target_compile_features(flowui_recording_platform_tests PRIVATE cxx_std_23)
target_include_directories(flowui_recording_platform_tests PRIVATE
    "${CMAKE_CURRENT_BINARY_DIR}/include" "${FLOWUI_SOURCE_DIR}/include"
    "${FLOWUI_SOURCE_DIR}/external" "${FLOWUI_SOURCE_DIR}/tests"
    "${FLOWUI_SOURCE_DIR}/tests/RendererTests")
target_link_libraries(flowui_recording_platform_tests PRIVATE Threads::Threads)
add_test(NAME flowui.renderer.recording_platform COMMAND flowui_recording_platform_tests)
set_tests_properties(flowui.renderer.recording_platform PROPERTIES TIMEOUT 30)

find_package(Python3 REQUIRED COMPONENTS Interpreter)
add_test(NAME flowui.renderer.storage_teardown_fatal
    COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/VerifyStorageFatal.py"
        --binary "$<TARGET_FILE:flowui_recording_storage_tests>")
set_tests_properties(flowui.renderer.storage_teardown_fatal PROPERTIES TIMEOUT 30)
