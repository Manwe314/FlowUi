cmake_minimum_required(VERSION 3.25)
project(FlowUiBenchmarkConsumer LANGUAGES CXX)

find_package(FlowUi CONFIG REQUIRED)
get_target_property(native FlowUi::FlowUi FLOWUI_CONFIG_RENDERER_VULKAN)
get_target_property(customHost FlowUi::FlowUi FLOWUI_CONFIG_PROVIDER_EXECUTION_CUSTOM)
if(NOT native OR customHost)
    message(FATAL_ERROR "The installed consumer probe needs the blocking native Vulkan SDK")
endif()

add_executable(flowui_bench_sdk Main.cpp)
target_compile_features(flowui_bench_sdk PRIVATE cxx_std_23)
set_target_properties(flowui_bench_sdk PROPERTIES CXX_EXTENSIONS OFF
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/bin")
target_link_libraries(flowui_bench_sdk PRIVATE FlowUi::FlowUi)
flowui_package_resources(flowui_bench_sdk)

# CTest observes process lifetime from outside the application. This is a package
# smoke measurement and carries no claim about individual frame times.
enable_testing()
add_test(NAME bench.sdk COMMAND flowui_bench_sdk)
set_tests_properties(bench.sdk PROPERTIES TIMEOUT 90 RUN_SERIAL TRUE)
