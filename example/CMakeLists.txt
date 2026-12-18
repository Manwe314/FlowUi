cmake_minimum_required(VERSION 3.25)
project(FlowUiMultiWindowExample LANGUAGES CXX)

if(NOT TARGET FlowUi::FlowUi)
    add_subdirectory("${CMAKE_CURRENT_LIST_DIR}/.." "${CMAKE_CURRENT_BINARY_DIR}/flowui")
endif()

add_executable(flowui_multi_window_example main.cpp)
target_link_libraries(flowui_multi_window_example PRIVATE FlowUi::FlowUi)
flowui_package_resources(flowui_multi_window_example)

