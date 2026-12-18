add_executable(flowui_values Values.cpp Input.cpp Layout.cpp)
target_compile_features(flowui_values PRIVATE cxx_std_23)
target_link_libraries(flowui_values PRIVATE FlowUi::FlowUi)
target_include_directories(flowui_values PRIVATE "${FLOWUI_TEST_ROOT}"
    ${FLOWUI_PROVIDER_EXECUTION_PRIVATE_INCLUDE_DIRECTORIES})
target_compile_definitions(flowui_values PRIVATE FLOWUI_VALUE_CORPUS="${FLOWUI_TEST_ROOT}/corpus")
set(value_cases actions defaults errors identity input storage corpus)
get_target_property(has_standard_elements FlowUi::FlowUi FLOWUI_CONFIG_FSELI)
if(has_standard_elements)
    list(APPEND value_cases numeric)
endif()
if(TARGET FlowUi::AgenticFormat)
    target_link_libraries(flowui_values PRIVATE FlowUi::AgenticFormat)
    list(APPEND value_cases schema)
endif()
foreach(scenario IN LISTS value_cases)
    flowui_register_case(ID flowui.values.${scenario} TARGET flowui_values
        ARGS ${scenario} LABELS values portable p0 TIMEOUT 30)
endforeach()

if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang" AND NOT MSVC AND NOT CMAKE_CROSSCOMPILING)
    find_package(Python3 COMPONENTS Interpreter REQUIRED)
    flowui_register_case(ID flowui.values.element_diagnostics
        COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/elements.py"
            --compiler "${CMAKE_CXX_COMPILER}" --source-root "${FLOWUI_TEST_ROOT}/.."
            --generated-include "$<TARGET_PROPERTY:flowui,BINARY_DIR>/include"
        LABELS values portable compile TIMEOUT 180)
endif()

option(FLOWUI_TEST_FUZZ "Build bounded host byte contracts with Clang libFuzzer" OFF)
if(FLOWUI_TEST_FUZZ)
    include("${FLOWUI_TEST_ROOT}/CMake/Fuzz.cmake")
    flowui_fuzz_contract(values Fuzz FlowUi::FlowUi)
    if(TARGET FlowUi::AgenticFormat)
        target_link_libraries(flowui_fuzz_values PRIVATE FlowUi::AgenticFormat)
    endif()
endif()
