# One private, configuration-specific pack per FlowUi build. The inventory is build metadata,
# separate from the staged byte tree. The same names drive both copies and provenance.
if(IS_ABSOLUTE "${FLOWUI_RESOURCE_SUBDIRECTORY}" OR
   FLOWUI_RESOURCE_SUBDIRECTORY MATCHES "^$|(^|/)[.][.]?(/|$)|[:;\\\\\r\n]|/$")
    message(FATAL_ERROR "FLOWUI_RESOURCE_SUBDIRECTORY must be a relative directory name")
endif()

if(FLOWUI_CONFIG_PROVIDER_RENDERER_CUSTOM)
    set(shader_directory "${FLOWUI_PROVIDER_RENDERER_SHADER_DIRECTORY}")
    set(shader_inputs "${FLOWUI_PROVIDER_RENDERER_SHADER_OUTPUTS}")
    set(shader_producer "${FLOWUI_PROVIDER_RENDERER_SHADER_TARGET}")
    if(shader_directory AND NOT shader_inputs)
        if(NOT IS_DIRECTORY "${shader_directory}")
            message(FATAL_ERROR "Missing SHADER_DIRECTORY: ${shader_directory}")
        endif()
        file(GLOB_RECURSE shader_inputs LIST_DIRECTORIES false CONFIGURE_DEPENDS "${shader_directory}/*")
    endif()
else()
    set(shader_directory "${FLOWUI_SHADER_OUTPUT_DIR}")
    set(shader_inputs "${FLOWUI_SHADER_SPIRV_FILES}")
    set(shader_producer "")
endif()

set(pack_base "${CMAKE_CURRENT_BINARY_DIR}/flowui_resources/$<CONFIG>")
set(FLOWUI_RESOURCE_DIRECTORY "${pack_base}/${FLOWUI_RESOURCE_SUBDIRECTORY}")
set(FLOWUI_RESOURCE_INVENTORY "${pack_base}/inventory.txt")
set(FLOWUI_RESOURCE_FILES "fonts/Inter.arfont")
foreach(shader IN LISTS shader_inputs)
    file(RELATIVE_PATH name "${shader_directory}" "${shader}")
    if(IS_ABSOLUTE "${name}" OR name MATCHES "^$|(^|/)[.][.]?(/|$)|[\":;<>\\\\\r\n]|\\$<")
        message(FATAL_ERROR "Invalid shader name or output outside SHADER_DIRECTORY: ${shader}")
    endif()
    if("shaders/${name}" IN_LIST FLOWUI_RESOURCE_FILES)
        message(FATAL_ERROR "Duplicate shader destination: ${name}")
    endif()
    list(APPEND FLOWUI_RESOURCE_FILES "shaders/${name}")
endforeach()
list(SORT FLOWUI_RESOURCE_FILES)
list(JOIN FLOWUI_RESOURCE_FILES "\n" inventory)
file(GENERATE OUTPUT "${FLOWUI_RESOURCE_INVENTORY}" CONTENT "${inventory}\n")
if(FLOWUI_AGENTIC_WORKFLOW)
    list(JOIN FLOWUI_RESOURCE_FILES "\",\n    \"" entries)
    file(CONFIGURE OUTPUT "${FLOWUI_GENERATED_INCLUDE_DIR}/FlowUi/Private/ResourceInventory.hpp"
        CONTENT [=[#pragma once
namespace FlowUi::detail {
inline constexpr const char* packagedResources[] = {
    "@entries@"
};
}
]=] @ONLY)
endif()

add_custom_target(flowui_shaders DEPENDS ${shader_inputs})
if(shader_producer)
    add_dependencies(flowui_shaders "${shader_producer}")
endif()
set(stage_script "${CMAKE_CURRENT_LIST_DIR}/FlowUiStagePack.cmake")
set(staged_files "${FLOWUI_RESOURCE_FILES}")
list(TRANSFORM staged_files PREPEND "${FLOWUI_RESOURCE_DIRECTORY}/")
add_custom_command(
    OUTPUT "${pack_base}/stage.stamp"
    BYPRODUCTS ${staged_files} "${FLOWUI_RESOURCE_DIRECTORY}.flowui-files"
    COMMAND "${CMAKE_COMMAND}"
        "-DSOURCE_DIRECTORY=${CMAKE_CURRENT_SOURCE_DIR}/assets"
        "-DFLOWUI_STAGE_SHADER_DIRECTORY=${shader_directory}"
        "-DDESTINATION_DIRECTORY=${FLOWUI_RESOURCE_DIRECTORY}"
        "-DINVENTORY_FILE=${FLOWUI_RESOURCE_INVENTORY}"
        -P "${stage_script}"
    COMMAND "${CMAKE_COMMAND}" -E touch "${pack_base}/stage.stamp"
    DEPENDS flowui_shaders ${shader_inputs} "${CMAKE_CURRENT_SOURCE_DIR}/assets/fonts/Inter.arfont"
            "${FLOWUI_RESOURCE_INVENTORY}" "${stage_script}"
    VERBATIM)
add_custom_target(flowui_resources ALL DEPENDS "${pack_base}/stage.stamp")

# Preserve the inventory and reconcile only files owned by an earlier SDK installation.
function(_flowui_install_resource_pack)
    string(CONFIGURE [=[
        block(SCOPE_FOR VARIABLES PROPAGATE CMAKE_INSTALL_MANIFEST_FILES)
            set(location "@FLOWUI_INSTALL_RESOURCE_DIRECTORY@")
            if(NOT IS_ABSOLUTE "${location}")
                set(location "${CMAKE_INSTALL_PREFIX}/${location}")
            endif()
            set(SOURCE_DIRECTORY "@FLOWUI_RESOURCE_DIRECTORY@")
            set(DESTINATION_DIRECTORY "$ENV{DESTDIR}${location}")
            set(INVENTORY_FILE "@FLOWUI_RESOURCE_INVENTORY@")
            set(STATE_FILE "${DESTINATION_DIRECTORY}.flowui-files")
            set(RESERVE_DESTINATION OFF)
            set(FLOWUI_STAGE_SHADER_DIRECTORY "")
            include("@stage_script@")
            file(STRINGS "${INVENTORY_FILE}" installed_files ENCODING UTF-8)
            foreach(name IN LISTS installed_files)
                list(APPEND CMAKE_INSTALL_MANIFEST_FILES "${location}/${name}")
            endforeach()
            list(APPEND CMAKE_INSTALL_MANIFEST_FILES "${location}.flowui-files")
        endblock()
    ]=] install_pack @ONLY)
    install(CODE "${install_pack}")
endfunction()
