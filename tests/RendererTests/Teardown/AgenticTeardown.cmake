if(AGENTIC_WORKFLOW)
    add_executable(flowui_recording_agentic_teardown_tests
        "${FLOWUI_SOURCE_DIRECTORY}/tests/RendererTests/Teardown/AgenticTeardownTests.cpp")
    target_compile_features(flowui_recording_agentic_teardown_tests PRIVATE cxx_std_23)
    target_include_directories(flowui_recording_agentic_teardown_tests PRIVATE
        "${recording_header_base}" "${FLOWUI_SOURCE_DIRECTORY}/tests")
    target_compile_definitions(flowui_recording_agentic_teardown_tests PRIVATE
        FLOWUI_RECORDING_SOURCE_DIRECTORY="${FLOWUI_SOURCE_DIRECTORY}")
    target_link_libraries(flowui_recording_agentic_teardown_tests PRIVATE FlowUi::FlowUi)
    flowui_package_resources(flowui_recording_agentic_teardown_tests)
    add_test(NAME flowui.renderer.agentic_teardown COMMAND flowui_recording_agentic_teardown_tests)
    set_tests_properties(flowui.renderer.agentic_teardown PROPERTIES TIMEOUT 60 LABELS "flowui;renderer;teardown;agentic")
endif()

if(FLOW_UI_DEV_MODE)
    add_executable(flowui_recording_replay_quiescence_tests
        "${FLOWUI_SOURCE_DIRECTORY}/tests/RendererTests/Teardown/ReplayQuiescenceTests.cpp")
    target_compile_features(flowui_recording_replay_quiescence_tests PRIVATE cxx_std_23)
    target_include_directories(flowui_recording_replay_quiescence_tests PRIVATE
        "${recording_header_base}" "${FLOWUI_SOURCE_DIRECTORY}/tests")
    target_compile_definitions(flowui_recording_replay_quiescence_tests PRIVATE
        FLOWUI_RECORDING_SOURCE_DIRECTORY="${FLOWUI_SOURCE_DIRECTORY}")
    target_link_libraries(flowui_recording_replay_quiescence_tests PRIVATE FlowUi::FlowUi)
    flowui_package_resources(flowui_recording_replay_quiescence_tests)
    add_test(NAME flowui.renderer.replay_quiescence COMMAND flowui_recording_replay_quiescence_tests)
    set_tests_properties(flowui.renderer.replay_quiescence PROPERTIES TIMEOUT 30 LABELS "flowui;renderer;teardown;development")
endif()
