if(DEFINED PREREQUISITE)
    execute_process(COMMAND "${CMAKE_COMMAND}" --build "${BUILD_DIRECTORY}" --target "${PREREQUISITE}"
        RESULT_VARIABLE compile_status OUTPUT_VARIABLE output ERROR_VARIABLE errors)
    if(NOT compile_status STREQUAL "0")
        message(FATAL_ERROR "Mismatch probe did not reach linkage:\n${output}\n${errors}")
    endif()
endif()
execute_process(COMMAND "${CMAKE_COMMAND}" --build "${BUILD_DIRECTORY}" --target "${PROBE}"
    RESULT_VARIABLE status OUTPUT_VARIABLE output ERROR_VARIABLE errors)
if(status STREQUAL "0" OR NOT "${output}\n${errors}" MATCHES "${EXPECTED}")
    message(FATAL_ERROR "Mismatch probe did not fail as expected:\n${output}\n${errors}")
endif()

message(STATUS "[checkpoint] mismatch")
