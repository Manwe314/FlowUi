function(flowui_fuzz_contract family source library)
    if(NOT CMAKE_CXX_COMPILER_ID MATCHES "Clang" OR CMAKE_CROSSCOMPILING)
        message(FATAL_ERROR "Fuzz cases require a native Clang toolchain")
    endif()
    find_package(Python3 REQUIRED COMPONENTS Interpreter)
    set(target flowui_fuzz_${family})
    add_executable(${target} "${FLOWUI_TEST_ROOT}/cases/values/${source}.cpp")
    target_compile_features(${target} PRIVATE cxx_std_23)
    target_link_libraries(${target} PRIVATE ${library})
    target_compile_options(${target} PRIVATE -fsanitize=fuzzer)
    target_link_options(${target} PRIVATE -fsanitize=fuzzer)
    flowui_register_case(ID flowui.fuzz.${family}
        COMMAND "${Python3_EXECUTABLE}" -B "${FLOWUI_TEST_ROOT}/ci/fuzz.py"
            "$<TARGET_FILE:${target}>" "${FLOWUI_TEST_ROOT}/corpus" "${family}"
        LABELS fuzz ${family} TIMEOUT 300)
endfunction()
