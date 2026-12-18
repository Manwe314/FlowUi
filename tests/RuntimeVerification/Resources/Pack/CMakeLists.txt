find_package(Python3 COMPONENTS Interpreter QUIET)
if(NOT Python3_Interpreter_FOUND)
    message(WARNING "The resource pack tests require a Python interpreter.")
    return()
endif()
get_target_property(pack_directory FlowUi::FlowUi FLOWUI_RESOURCE_DIRECTORY)
foreach(case_id IN ITEMS K01 K02 K03 K04 K05 K06 K07 K08 K09)
    if(case_id STREQUAL "K01" AND NOT FLOWUI_CONFIG_RENDERER_VULKAN)
        continue()
    endif()
    flowui_register_case(ID flowui.resources.${case_id}
        COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/Pack.py"
            "${case_id}" "${CMAKE_COMMAND}" "${CMAKE_CURRENT_BINARY_DIR}" "${pack_directory}"
        LABELS resources package TIMEOUT 90)
endforeach()
