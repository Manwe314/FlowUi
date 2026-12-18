cmake_minimum_required(VERSION 3.25)
project(FlowUiContentProviderConsumer LANGUAGES C CXX)

set(CMAKE_POSITION_INDEPENDENT_CODE ON)
include(../../CMake/RegisterCase.cmake)
get_filename_component(flowui_source "${FLOWUI_TEST_ROOT}/.." ABSOLUTE)
include("${flowui_source}/cmake/FlowUi.cmake")
include("${FLOWUI_TEST_ROOT}/RendererTests/recording/Providers.cmake")
flowui_configure(BAKED_CHANGES OFF FSELI OFF ICON_MANAGER ON)
flowui_configure_advanced(BUILD_TESTS OFF BUILD_FONT_BAKER OFF INSTALL OFF)
add_library(custom_content INTERFACE)
target_include_directories(custom_content INTERFACE "${CMAKE_CURRENT_LIST_DIR}")
flowui_configure_providers(
    TEXT_LAYOUT HEADER DeterministicTextLayoutProvider.hpp
        TYPE ::FlowUi::test::DeterministicTextLayoutProvider TARGETS custom_content
    FONT_MSDF HEADER DistinctFontMsdfProvider.hpp
        TYPE ::FlowUi::test::DistinctFontMsdfProvider TARGETS custom_content
    ICON_RASTER HEADER DistinctIconRasterProvider.hpp
        TYPE ::FlowUi::test::DistinctIconRasterProvider TARGETS custom_content)
add_subdirectory("${flowui_source}" flowui)

add_executable(flowui_custom_providers_consumer main.cpp Fixtures.cpp)
target_include_directories(flowui_custom_providers_consumer PRIVATE "${FLOWUI_TEST_ROOT}")
target_link_libraries(flowui_custom_providers_consumer PRIVATE FlowUi::FlowUi)
flowui_package_resources(flowui_custom_providers_consumer)
enable_testing()
flowui_register_case(ID flowui.providers.custom_app TARGET flowui_custom_providers_consumer
    LABELS recording providers p0 REQUIRES recording TIMEOUT 60)
