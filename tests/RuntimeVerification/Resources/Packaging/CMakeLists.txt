find_package(Python3 COMPONENTS Interpreter QUIET)
if(NOT Python3_Interpreter_FOUND)
    message(WARNING "The resource packaging tests require a Python interpreter.")
    return()
endif()
foreach(case_id IN ITEMS N01 N02 N03 N04 N05 N06 N07 N08 N09 N10 N11 N12 N13 N14 Q04)
    if((case_id STREQUAL "N12" AND NOT WIN32) OR
       (case_id STREQUAL "N13" AND NOT UNIX) OR
       (case_id STREQUAL "N14" AND NOT APPLE))
        continue()
    endif()
    add_test(NAME flowui.resources.${case_id}
        COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/Packaging.py"
            "${case_id}" "${CMAKE_COMMAND}" "${CMAKE_CXX_COMPILER}"
            "${PROJECT_SOURCE_DIR}/cmake" "${CMAKE_CURRENT_BINARY_DIR}" "${PROJECT_BINARY_DIR}/include")
    set_tests_properties(flowui.resources.${case_id} PROPERTIES LABELS resource-manager TIMEOUT 90)
endforeach()
