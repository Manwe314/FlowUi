cmake_minimum_required(VERSION 3.25)

# Use the installed package in isolation. Both controls must fail before importing
# dependency targets, which would themselves be illegal in script mode.
function(check_target system width diagnostic)
    set(CMAKE_SYSTEM_NAME "${system}")
    set(CMAKE_SIZEOF_VOID_P "${width}")
    find_package(FlowUi CONFIG QUIET PATHS "${PACKAGE_DIRECTORY}" NO_DEFAULT_PATH)
    if(FlowUi_FOUND OR NOT "${FlowUi_NOT_FOUND_MESSAGE} ${FlowUi_CONSIDERED_VERSIONS}" MATCHES "${diagnostic}")
        message(FATAL_ERROR "Expected ${diagnostic} for ${system} with pointer size ${width}, got ${FlowUi_NOT_FOUND_MESSAGE} ${FlowUi_CONSIDERED_VERSIONS}")
    endif()
endfunction()

check_target("${SYSTEM}-other" "${WIDTH}" "FlowUi target mismatch")
math(EXPR bits "${WIDTH} * 8")
if(WIDTH EQUAL 8)
    check_target("${SYSTEM}" 4 "${bits}bit")
else()
    check_target("${SYSTEM}" 8 "${bits}bit")
endif()

message(STATUS "[checkpoint] C06")
