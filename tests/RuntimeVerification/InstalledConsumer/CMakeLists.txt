cmake_minimum_required(VERSION 3.25)
project(FlowUiInstalledRuntime LANGUAGES CXX)

find_package(FlowUi CONFIG REQUIRED)
get_target_property(installed_library_type FlowUi::FlowUi TYPE)
if(DEFINED FLOWUI_TEST_EXPECTED_LIBRARY AND NOT installed_library_type STREQUAL FLOWUI_TEST_EXPECTED_LIBRARY)
    message(FATAL_ERROR "Expected ${FLOWUI_TEST_EXPECTED_LIBRARY}, found ${installed_library_type}")
endif()
add_executable(flowui_runtime_installed_consumer main.cpp)
set_target_properties(flowui_runtime_installed_consumer PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/bin")
target_link_libraries(flowui_runtime_installed_consumer PRIVATE FlowUi::FlowUi)
target_compile_features(flowui_runtime_installed_consumer PRIVATE cxx_std_23)
flowui_package_resources(flowui_runtime_installed_consumer)

enable_testing()
add_test(NAME flowui.runtime.installed COMMAND flowui_runtime_installed_consumer)
set_tests_properties(flowui.runtime.installed PROPERTIES LABELS installed TIMEOUT 60)

get_target_property(installed_includes FlowUi::FlowUi INTERFACE_INCLUDE_DIRECTORIES)
set(config_header "FlowUi/Public/Core/BootStrap/configuration/BuildConfig.hpp")
find_path(installed_header_root NAMES "${config_header}" PATHS ${installed_includes}
    NO_DEFAULT_PATH REQUIRED)
foreach(forbidden_header IN ITEMS
        FlowUi/Public/Core/application/App.hpp
        FlowUi/Public/Core/application/AppElementWindows.hpp
        FlowUi/Private/Core/application/AppConstructionBridge.hpp
        FlowUi/Private/Core/Runtime/AppRuntime.hpp
        FlowUi/Private/Core/BootStrap/OwnedLaunch.hpp
        FlowUi/Private/Core/BootStrap/RunSessionAccess.hpp
        FlowUi/Private/Core/Runtime/access/NativeAppAccess.hpp
        FlowUi/Private/Core/Runtime/access/DevAppAccess.hpp
        FlowUi/Private/Core/Runtime/access/RuntimeTestAccess.hpp
        FlowUi/Private/Contracts/resources/ResourceServiceConcept.hpp
        FlowUi/Private/Core/BootStrap/providerSelection/resources/ResourceServiceSelection.hpp
        FlowUi/Private/Providers/resources/native/NativeResourceService.hpp
        FlowUi/Private/Core/Service/resources/discovery/ResourceDiscovery.hpp
        FlowUi/Private/Core/Service/resources/discovery/ExecutableDirectory.hpp
        FlowUi/Private/ResourceInventory.hpp
        FlowUi/Private/Contracts/application/BootstrapContract.hpp
        FlowUi/Private/Contracts/application/RuntimeTurnTypes.hpp
        FlowUi/Private/Contracts/application/OrchestratorConcept.hpp
        FlowUi/Private/Contracts/application/ExecutionManifestConcept.hpp
        FlowUi/Private/Providers/application/native/NativeExecutionManifest.hpp
        FlowUi/Private/Core/BootStrap/providerSelection/application/OrchestratorSelection.hpp
        FlowUi/Private/Providers/application/native/NativeOrchestrator.hpp)
    if(EXISTS "${installed_header_root}/${forbidden_header}")
        message(FATAL_ERROR "Unexpected installed runtime header: ${forbidden_header}")
    endif()
endforeach()

foreach(helper IN ITEMS FlowUiResources FlowUiCopyResources FlowUiStagePack FlowUiCopyRuntime)
    if(NOT EXISTS "${FlowUi_DIR}/${helper}.cmake")
        message(FATAL_ERROR "Missing installed resource helper: ${helper}.cmake")
    endif()
endforeach()

foreach(module IN ITEMS FlowUi FlowUiFields FlowUiResolve FlowUiContentProviders FlowUiExecution
                        FlowUiPlatformProvider FlowUiRenderer FlowUiStorageSystem)
    if(EXISTS "${FlowUi_DIR}/${module}.cmake")
        message(FATAL_ERROR "The installed SDK contains a source-build module: ${module}.cmake")
    endif()
endforeach()

# The target and the generated header must describe exactly the same configuration.
file(READ "${installed_header_root}/${config_header}" installed_configuration)
foreach(fact IN ITEMS BROWSER DEV_MODE FSELI ICON_MANAGER RUNTIME_FONT_BAKING BAKED_CHANGES
                      VIEWPORT_INTEROP AGENTIC_WORKFLOW DEV_CAPTURE_CLAY RENDERER_VULKAN
                      DEFAULT_FONT_BAKING DEV_TIMING_LEVEL DEV_MEMORY_LEVEL DEV_ERROR_LEVEL
                      STD_EXPECTED STD_MOVE_ONLY_FUNCTION)
    get_target_property(value FlowUi::FlowUi FLOWUI_CONFIG_${fact})
    if(NOT value MATCHES "^[0-9]+$" OR
       NOT installed_configuration MATCHES "#define FLOWUI_CONFIG_${fact} ${value}[\r\n]")
        message(FATAL_ERROR "Inconsistent installed FLOWUI_CONFIG_${fact} property and header.")
    endif()
endforeach()
get_target_property(public_definitions FlowUi::FlowUi INTERFACE_COMPILE_DEFINITIONS)
if(public_definitions MATCHES "FLOWUI_CONFIG_")
    message(FATAL_ERROR "The imported target must leave feature definitions to BuildConfig.hpp.")
endif()

add_test(NAME flowui.resources.C06 COMMAND "${CMAKE_COMMAND}"
    "-DPACKAGE_DIRECTORY=${FlowUi_DIR}" "-DSYSTEM=${CMAKE_SYSTEM_NAME}"
    "-DWIDTH=${CMAKE_SIZEOF_VOID_P}" -P "${CMAKE_CURRENT_LIST_DIR}/TargetMismatch.cmake")
set_tests_properties(flowui.resources.C06 PROPERTIES LABELS resource-manager TIMEOUT 30)

# Neither CMake requests nor resolved facts are valid compiler overrides.
function(check_compiler_override name definition)
    add_library(runtime_mismatched_${name} OBJECT EXCLUDE_FROM_ALL MismatchProbe.cpp)
    target_link_libraries(runtime_mismatched_${name} PRIVATE FlowUi::FlowUi)
    target_compile_definitions(runtime_mismatched_${name} PRIVATE ${definition})
    add_test(NAME flowui.runtime.installed.${name}_mismatch COMMAND "${CMAKE_COMMAND}"
        "-DBUILD_DIRECTORY=${CMAKE_CURRENT_BINARY_DIR}" -DPROBE=runtime_mismatched_${name}
        "-DEXPECTED=FlowUi configuration is fixed at build time"
        -P "${CMAKE_CURRENT_LIST_DIR}/ExpectMismatch.cmake")
    set_tests_properties(flowui.runtime.installed.${name}_mismatch
        PROPERTIES LABELS installed TIMEOUT 60 RUN_SERIAL TRUE)
endfunction()

check_compiler_override(header FLOWUI_CONFIG_ABI_ID=0)
check_compiler_override(input FLOWUI_DEV_MODE=1)

# Isolate a differing header/package identity without changing the installed package files.
string(REGEX REPLACE
    "#define FLOWUI_CONFIG_ABI_SYMBOL [^\n]+"
    "#define FLOWUI_CONFIG_ABI_SYMBOL flowui_runtime_missing_abi"
    stale_configuration "${installed_configuration}")
if(stale_configuration STREQUAL installed_configuration)
    message(FATAL_ERROR "Installed ABI symbol could not be located for the mismatch probe.")
endif()
set(shadow_root "${CMAKE_CURRENT_BINARY_DIR}/mismatched-identity")
file(WRITE "${shadow_root}/${config_header}" "${stale_configuration}")
add_library(runtime_mismatched_abi_object OBJECT EXCLUDE_FROM_ALL MismatchProbe.cpp)
target_include_directories(runtime_mismatched_abi_object BEFORE PRIVATE "${shadow_root}")
target_link_libraries(runtime_mismatched_abi_object PRIVATE FlowUi::FlowUi)
add_executable(runtime_mismatched_abi EXCLUDE_FROM_ALL $<TARGET_OBJECTS:runtime_mismatched_abi_object>)
target_link_libraries(runtime_mismatched_abi PRIVATE FlowUi::FlowUi)

add_test(NAME flowui.runtime.installed.abi_mismatch COMMAND "${CMAKE_COMMAND}"
    "-DBUILD_DIRECTORY=${CMAKE_CURRENT_BINARY_DIR}" -DPROBE=runtime_mismatched_abi
    -DPREREQUISITE=runtime_mismatched_abi_object -DEXPECTED=flowui_runtime_missing_abi
    -P "${CMAKE_CURRENT_LIST_DIR}/ExpectMismatch.cmake")
set_tests_properties(flowui.runtime.installed.abi_mismatch
    PROPERTIES LABELS installed TIMEOUT 60 RUN_SERIAL TRUE)

include(../../CMake/RegisterCase.cmake)
add_subdirectory(../../apps apps)
