function(flowui_register_runtime_check name)
    add_test(NAME ${name} COMMAND ${ARGN})
    set_tests_properties(${name} PROPERTIES LABELS runtime-cutover TIMEOUT 90)
endfunction()

add_executable(flowui_runtime_api_contract ApiContract.cpp)
target_link_libraries(flowui_runtime_api_contract PRIVATE FlowUi::FlowUi)
add_library(flowui_runtime_flow_umbrella_contract OBJECT ApiContract.cpp)
target_compile_definitions(flowui_runtime_flow_umbrella_contract PRIVATE FLOWUI_VERIFY_FLOW_UMBRELLA)
target_link_libraries(flowui_runtime_flow_umbrella_contract PRIVATE FlowUi::FlowUi)
foreach(contract IN ITEMS flowui_runtime_api_contract flowui_runtime_flow_umbrella_contract)
    target_include_directories(${contract} PRIVATE ${FLOWUI_SELECTED_EXECUTION_PRIVATE_INCLUDE_DIRECTORIES})
endforeach()
add_dependencies(flowui_runtime_api_contract flowui_runtime_flow_umbrella_contract)
flowui_register_runtime_check(flowui.runtime.api_contract flowui_runtime_api_contract)

if(FLOWUI_RENDERER_VULKAN_VALUE AND FLOWUI_HAS_GLFW_PROVIDER)
    add_executable(flowui_runtime_native_tests NativeRuntime.cpp)
    target_link_libraries(flowui_runtime_native_tests PRIVATE FlowUi::FlowUi Vulkan::Vulkan ${FLOWUI_GLFW_TARGET})
    flowui_package_resources(flowui_runtime_native_tests)
    flowui_register_runtime_check(flowui.runtime.native_lifecycle flowui_runtime_native_tests)
    set_tests_properties(flowui.runtime.native_lifecycle PROPERTIES SKIP_RETURN_CODE 77 RUN_SERIAL TRUE)

    get_target_property(runtime_library_type FlowUi::FlowUi TYPE)
    if(CMAKE_SYSTEM_NAME STREQUAL "Linux" AND runtime_library_type STREQUAL "STATIC_LIBRARY"
       AND CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
        add_executable(flowui_runtime_native_fault_tests NativeRuntime.cpp)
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

if(FLOWUI_COMPILE_FSELI_ENABLED AND FLOWUI_RENDERER_VULKAN_VALUE AND FLOWUI_HAS_GLFW_PROVIDER)
    add_executable(flowui_fsel_demo ../demo/main.cpp)
    target_compile_features(flowui_fsel_demo PRIVATE cxx_std_23)
    target_link_libraries(flowui_fsel_demo PRIVATE FlowUi::FlowUi Vulkan::Vulkan ${FLOWUI_GLFW_TARGET})
    flowui_package_resources(flowui_fsel_demo ASSETS "${PROJECT_SOURCE_DIR}/assets")
    target_compile_definitions(flowui_fsel_demo PRIVATE FLOWUI_FSEL_ASSETS="${PROJECT_SOURCE_DIR}/assets")
    flowui_register_runtime_check(flowui.fsel.demo_smoke flowui_fsel_demo --smoke)
    set_tests_properties(flowui.fsel.demo_smoke PROPERTIES RUN_SERIAL TRUE)
    if(AGENTIC_WORKFLOW)
        target_compile_definitions(flowui_fsel_demo PRIVATE
            FLOWUI_AGENTIC_APP_COMPILER="${CMAKE_CXX_COMPILER_ID}-${CMAKE_CXX_COMPILER_VERSION}"
            FLOWUI_AGENTIC_APP_BUILD_TYPE="${CMAKE_BUILD_TYPE}"
            FLOWUI_AGENTIC_APP_BUILD_FLAGS="${FLOWUI_AGENTIC_FLAGS}"
            FLOWUI_AGENTIC_APP_REVISION="${FLOWUI_AGENTIC_REVISION}")
    endif()
endif()

if(AGENTIC_WORKFLOW)
    find_package(Python3 REQUIRED COMPONENTS Interpreter)
    flowui_register_runtime_check(flowui.agentic.knowledge
        "${Python3_EXECUTABLE}" "${PROJECT_SOURCE_DIR}/tools/flowui-agent/update_knowledge.py" --check)
    set_tests_properties(flowui.agentic.knowledge PROPERTIES WORKING_DIRECTORY "${PROJECT_SOURCE_DIR}")
    if(TARGET flowui_fsel_demo)
        flowui_register_runtime_check(flowui.agentic.live_cli "${Python3_EXECUTABLE}"
            "${PROJECT_SOURCE_DIR}/tests/AgenticWorkflowTests/AgenticLiveCliTests.py"
            $<TARGET_FILE:flowui-agent> $<TARGET_FILE:flowui_fsel_demo>
            "${PROJECT_SOURCE_DIR}/tests/demo/agentic-click.json")
        set(FLOWUI_VERIFICATION_OUTPUT_DIRECTORY
            "${PROJECT_SOURCE_DIR}/.flowui/agentic/verification/${CMAKE_BUILD_TYPE}-clay-${FLOW_UI_DEV_CAPTURE_CLAY}"
            CACHE PATH "Directory for this profile's live verification evidence")
        flowui_register_runtime_check(flowui.agentic.verification_live "${Python3_EXECUTABLE}"
            "${PROJECT_SOURCE_DIR}/tests/AgenticWorkflowTests/AgenticVerificationLiveTests.py"
            $<TARGET_FILE:flowui-agent> $<TARGET_FILE:flowui_fsel_demo>
            --output-directory "${FLOWUI_VERIFICATION_OUTPUT_DIRECTORY}/agentic-verification-live")
        set_tests_properties(flowui.agentic.live_cli flowui.agentic.verification_live PROPERTIES
            SKIP_RETURN_CODE 77 RUN_SERIAL TRUE)
        set_tests_properties(flowui.agentic.verification_live PROPERTIES TIMEOUT 180)
    endif()
endif()

add_subdirectory(Resources)
