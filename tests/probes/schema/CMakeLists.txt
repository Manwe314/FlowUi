cmake_minimum_required(VERSION 3.25)
project(FlowUiSchemaFuzz LANGUAGES C CXX)

include(../../CMake/RegisterCase.cmake)
get_filename_component(flowui_source "${FLOWUI_TEST_ROOT}/.." ABSOLUTE)
include("${flowui_source}/cmake/FlowUi.cmake")
include("${FLOWUI_TEST_ROOT}/RendererTests/recording/Providers.cmake")
flowui_configure(DEV_MODE ON BAKED_CHANGES OFF)
flowui_configure_advanced(AGENTIC_WORKFLOW ON BUILD_TESTS OFF BUILD_FONT_BAKER OFF INSTALL OFF)
add_subdirectory("${flowui_source}" flowui EXCLUDE_FROM_ALL)

enable_testing()
include(../../CMake/Fuzz.cmake)
flowui_fuzz_contract(schema SchemaFuzz FlowUi::AgenticFormat)
