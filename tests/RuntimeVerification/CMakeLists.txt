include(../CMake/RegisterCase.cmake)

function(flowui_register_runtime_check name)
    flowui_register_case(ID "${name}" COMMAND ${ARGN} LABELS runtime TIMEOUT 90)
endfunction()

if(FLOWUI_BROWSER)
    # Reuse the public consumer. It reads Inter before launch, draws twice and requests stop.
    get_target_property(browser_files FlowUi::FlowUi FLOWUI_RESOURCE_FILES)
    if(FLOWUI_CONFIG_RENDERER_VULKAN OR FLOWUI_HAS_GLFW_PROVIDER OR NOT browser_files STREQUAL "fonts/Inter.arfont")
        message(FATAL_ERROR "The browser bundle selected desktop dependencies or the wrong resource pack.")
    endif()
    add_executable(flowui_browser_consumer InstalledConsumer/main.cpp)
    target_link_libraries(flowui_browser_consumer PRIVATE FlowUi::FlowUi)
    flowui_package_resources(flowui_browser_consumer)
    find_package(Python3 COMPONENTS Interpreter QUIET)
    if(Python3_Interpreter_FOUND)
        flowui_register_runtime_check(flowui.runtime.browser "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/BrowserSmoke.py" "$<TARGET_FILE:flowui_browser_consumer>")
        set_tests_properties(flowui.runtime.browser PROPERTIES SKIP_RETURN_CODE 77)
    endif()
    return()
endif()

add_executable(flowui_runtime_api_contract ../cases/runtime/ApiContract.cpp)
target_link_libraries(flowui_runtime_api_contract PRIVATE FlowUi::FlowUi)
add_library(flowui_runtime_flow_umbrella_contract OBJECT ../cases/runtime/ApiContract.cpp)
target_compile_definitions(flowui_runtime_flow_umbrella_contract PRIVATE FLOWUI_VERIFY_FLOW_UMBRELLA)
target_link_libraries(flowui_runtime_flow_umbrella_contract PRIVATE FlowUi::FlowUi)
foreach(contract IN ITEMS flowui_runtime_api_contract flowui_runtime_flow_umbrella_contract)
    target_include_directories(${contract} PRIVATE ${FLOWUI_PROVIDER_EXECUTION_PRIVATE_INCLUDE_DIRECTORIES})
endforeach()
add_dependencies(flowui_runtime_api_contract flowui_runtime_flow_umbrella_contract)
flowui_register_runtime_check(flowui.runtime.api_contract flowui_runtime_api_contract)

if(FLOWUI_CONFIG_RENDERER_VULKAN AND FLOWUI_HAS_GLFW_PROVIDER)
    add_executable(flowui_runtime_native_tests ../cases/runtime/NativeRuntime.cpp)
    target_link_libraries(flowui_runtime_native_tests PRIVATE FlowUi::FlowUi Vulkan::Vulkan ${FLOWUI_GLFW_TARGET})
    flowui_package_resources(flowui_runtime_native_tests)
    flowui_register_runtime_check(flowui.runtime.native_lifecycle flowui_runtime_native_tests)
    set_tests_properties(flowui.runtime.native_lifecycle PROPERTIES SKIP_RETURN_CODE 77 RUN_SERIAL TRUE)

    get_target_property(runtime_library_type FlowUi::FlowUi TYPE)
    if(runtime_library_type STREQUAL "STATIC_LIBRARY" AND NOT FLOWUI_CONFIG_PROVIDER_STORAGE_CUSTOM)
        add_executable(flowui_texture_capacity_tests
            ../cases/storage/TextureCapacityTests.cpp ../cases/storage/HeadlessVulkanFixture.cpp)
        target_include_directories(flowui_texture_capacity_tests PRIVATE
            .. ${FLOWUI_PROVIDER_EXECUTION_PRIVATE_INCLUDE_DIRECTORIES})
        target_link_libraries(flowui_texture_capacity_tests PRIVATE FlowUi::FlowUi Vulkan::Vulkan ${FLOWUI_GLFW_TARGET})
        if(FLOWUI_REQUIRE_VULKAN_TEST_DEVICE)
            target_compile_definitions(flowui_texture_capacity_tests PRIVATE FLOWUI_TEST_REQUIRE_VULKAN_DEVICE=1)
        endif()
        flowui_register_runtime_check(flowui.runtime.texture_capacity flowui_texture_capacity_tests)
        set_tests_properties(flowui.runtime.texture_capacity PROPERTIES SKIP_RETURN_CODE 77)
    endif()

    if(CMAKE_SYSTEM_NAME STREQUAL "Linux" AND runtime_library_type STREQUAL "STATIC_LIBRARY"
       AND CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
        add_executable(flowui_runtime_native_fault_tests ../cases/runtime/NativeRuntime.cpp)
        target_compile_definitions(flowui_runtime_native_fault_tests PRIVATE FLOWUI_RUNTIME_NATIVE_FAULTS=1)
        target_link_libraries(flowui_runtime_native_fault_tests PRIVATE FlowUi::FlowUi Vulkan::Vulkan ${FLOWUI_GLFW_TARGET})
        target_link_options(flowui_runtime_native_fault_tests PRIVATE
            "LINKER:--wrap=glfwCreateWindow"
            "LINKER:--wrap=vkQueueSubmit"
            "LINKER:--wrap=vkQueuePresentKHR"
            "LINKER:--wrap=vkDeviceWaitIdle")
        flowui_package_resources(flowui_runtime_native_fault_tests)
        flowui_register_runtime_check(flowui.runtime.native_faults flowui_runtime_native_fault_tests)
        set_tests_properties(flowui.runtime.native_faults PROPERTIES SKIP_RETURN_CODE 77 RUN_SERIAL TRUE)
    endif()
endif()

if(FLOWUI_AGENTIC_WORKFLOW)
    find_package(Python3 REQUIRED COMPONENTS Interpreter)
    flowui_register_case(ID flowui.agentic.knowledge
        COMMAND "${Python3_EXECUTABLE}" "${PROJECT_SOURCE_DIR}/tools/flowui-agent/update_knowledge.py" --check
        LABELS agentic TIMEOUT 90)
    set_tests_properties(flowui.agentic.knowledge PROPERTIES WORKING_DIRECTORY "${PROJECT_SOURCE_DIR}")
endif()

add_subdirectory(Resources)
add_subdirectory(../cases/dev dev)
include(../CMake/Suite.cmake)
