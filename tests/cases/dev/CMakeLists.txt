if(FLOWUI_BAKED_CHANGES AND NOT CMAKE_CROSSCOMPILING AND NOT MSVC AND CMAKE_GENERATOR MATCHES "Ninja")
    find_package(Python3 REQUIRED COMPONENTS Interpreter)
    flowui_register_case(ID flowui.cmake.manifest
        COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/manifest.py"
            --generator "$<TARGET_FILE:flowui-dev-generate>" --compiler "${CMAKE_CXX_COMPILER}"
            --source "${PROJECT_SOURCE_DIR}" --build "${PROJECT_BINARY_DIR}"
        LABELS cmake baked TIMEOUT 120)
endif()

if(NOT FLOWUI_DEV_MODE)
    return()
endif()

add_executable(flowui_dev_contracts Main.cpp)
target_include_directories(flowui_dev_contracts PRIVATE "${FLOWUI_TEST_ROOT}")
target_link_libraries(flowui_dev_contracts PRIVATE FlowUi::FlowUi)
foreach(module IN ITEMS Reporting Capacity Theme Timeline Performance Changes Diagnostics Catalogue)
    string(TOLOWER "${module}" id)
    target_sources(flowui_dev_contracts PRIVATE "${module}.cpp")
    flowui_register_case(ID flowui.dev.${id} TARGET flowui_dev_contracts ARGS "${id}"
        LABELS dev contracts TIMEOUT 60)
endforeach()

if(NOT FLOWUI_AGENTIC_WORKFLOW)
    return()
endif()

find_package(Python3 REQUIRED COMPONENTS Interpreter)
set(agentic "${CMAKE_CURRENT_SOURCE_DIR}/../agentic")
foreach(module IN ITEMS Image Interaction Verification Transport Schema)
    string(TOLOWER "${module}" id)
    target_sources(flowui_dev_contracts PRIVATE "${agentic}/${module}.cpp")
    flowui_register_case(ID flowui.agentic.${id} TARGET flowui_dev_contracts ARGS "${id}"
        LABELS dev agentic contracts TIMEOUT 60)
endforeach()

flowui_register_case(ID flowui.agentic.visual COMMAND "${Python3_EXECUTABLE}" "${agentic}/visual.py"
    LABELS dev agentic contracts TIMEOUT 30)

if(FLOWUI_CONFIG_RENDERER_VULKAN AND FLOWUI_HAS_GLFW_PROVIDER)
    add_executable(flowui_editor_agentic "${agentic}/EditorHost.cpp")
    target_include_directories(flowui_editor_agentic PRIVATE "${FLOWUI_TEST_ROOT}")
    target_compile_definitions(flowui_editor_agentic PRIVATE FLOWUI_AGENTIC_APP_REVISION="${FLOWUI_AGENTIC_REVISION}")
    target_link_libraries(flowui_editor_agentic PRIVATE FlowUi::FlowUi Vulkan::Vulkan ${FLOWUI_GLFW_TARGET})
    flowui_package_resources(flowui_editor_agentic)
    if(NOT FLOWUI_VERIFICATION_OUTPUT_DIRECTORY)
        set(FLOWUI_VERIFICATION_OUTPUT_DIRECTORY "${PROJECT_SOURCE_DIR}/.flowui/agentic/verification/tests/agentic")
    endif()
    if(FLOWUI_TEST_VISUAL_BASELINE)
        set(reference --baseline "${FLOWUI_TEST_VISUAL_BASELINE}")
    endif()
    foreach(name IN ITEMS live_cli verification_live)
        flowui_register_case(ID flowui.agentic.${name}
            COMMAND "${Python3_EXECUTABLE}" "${agentic}/live.py" "$<TARGET_FILE:flowui-agent>"
                "$<TARGET_FILE:flowui_editor_agentic>" "${name}" --output-directory "${FLOWUI_VERIFICATION_OUTPUT_DIRECTORY}" ${reference}
            LABELS dev agentic desktop p0 TIMEOUT 180 SERIAL SKIP77)
    endforeach()
endif()
