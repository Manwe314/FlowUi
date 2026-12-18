function(_flowui_configure_baking target)
    if(NOT FLOWUI_BAKED_CHANGES)
        return()
    endif()

    set(FLOWUI_MANIFEST_FILE "${CMAKE_SOURCE_DIR}/.flowui/changes/active.flowchanges")
    set(FLOWUI_BAKED_GENERATED_DIR "${CMAKE_CURRENT_BINARY_DIR}/flowui_generated")
    set(FLOWUI_BAKED_INCLUDE_DIR "${FLOWUI_BAKED_GENERATED_DIR}/include")
    set(FLOWUI_BAKED_CPP "${FLOWUI_BAKED_GENERATED_DIR}/src/FlowUi/Private/Core/BootStrap/baking/BakedChanges.cpp")
    set(FLOWUI_BAKED_HPP "${FLOWUI_BAKED_INCLUDE_DIR}/FlowUi/Private/Core/BootStrap/baking/BakedChanges.hpp")

    # Track both creation and removal, even when the changes directory is absent.
    # A deliberate save still targets the real manifest in the application.
    file(GLOB manifest_input CONFIGURE_DEPENDS "${FLOWUI_MANIFEST_FILE}")
    if(NOT manifest_input)
        set(manifest_input "${FLOWUI_BAKED_GENERATED_DIR}/empty.flowchanges")
        file(CONFIGURE OUTPUT "${manifest_input}" CONTENT [=[
{
  "manifestVersion": 1,
  "schemaFingerprint": "0x0000000000000000",
  "buildFingerprint": "",
  "createdTimestamp": "",
  "bakedChanges": []
}
]=] @ONLY)
    endif()

    set(FLOWUI_BAKED_CODEGEN_TARGET "${target}_baked_changes_codegen")
    add_custom_command(
        OUTPUT "${FLOWUI_BAKED_GENERATED_DIR}/generation.stamp"
        BYPRODUCTS "${FLOWUI_BAKED_CPP}" "${FLOWUI_BAKED_HPP}"
        COMMAND ${CMAKE_COMMAND} -E make_directory "${FLOWUI_BAKED_GENERATED_DIR}"
        COMMAND $<TARGET_FILE:flowui-dev-generate>
            --manifest "${manifest_input}"
            --output-dir "${FLOWUI_BAKED_GENERATED_DIR}"
        COMMAND ${CMAKE_COMMAND} -E touch "${FLOWUI_BAKED_GENERATED_DIR}/generation.stamp"
        DEPENDS "${manifest_input}" flowui-dev-generate
            "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/../include/FlowUi/Public/Core/Service/identificationTypes/MemoryCapacityTargets.hpp"
            "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/../include/FlowUi/Private/Core/Runtime/memory/capacity/MemoryCapacityTargets.hpp"
            "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/../include/FlowUi/Private/Core/Runtime/memory/capacity/MemoryCapacityManifest.hpp"
            "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/../include/devSystems/devTooling/bake/DevBakeValidation.hpp"
            "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/../include/devSystems/devTooling/bake/DevBakedChangesMetadata.hpp"
        COMMENT "Generating FlowUi baked C++ changes"
        VERBATIM
    )
    add_custom_target(${FLOWUI_BAKED_CODEGEN_TARGET}
        DEPENDS "${FLOWUI_BAKED_GENERATED_DIR}/generation.stamp"
    )

    set_source_files_properties(
        "${FLOWUI_BAKED_CPP}" "${FLOWUI_BAKED_HPP}"
        PROPERTIES GENERATED TRUE
    )
    add_dependencies(${target} ${FLOWUI_BAKED_CODEGEN_TARGET})
    target_sources(${target} PRIVATE "${FLOWUI_BAKED_CPP}")

    target_include_directories(${target} BEFORE PUBLIC
        $<BUILD_INTERFACE:${FLOWUI_BAKED_INCLUDE_DIR}>
    )
    # Absolute source-header includes handle the common add_subdirectory case;
    # this also supplies project-root includes used by those headers.
    target_include_directories(${target} PRIVATE "${CMAKE_SOURCE_DIR}")
    target_compile_definitions(${target} PRIVATE
        FLOWUI_BAKE_MANIFEST_PATH="${FLOWUI_MANIFEST_FILE}"
    )

    set(FLOWUI_BAKED_GENERATED_HPP "${FLOWUI_BAKED_HPP}" PARENT_SCOPE)
endfunction()
