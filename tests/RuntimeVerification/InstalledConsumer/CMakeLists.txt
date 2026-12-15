cmake_minimum_required(VERSION 3.25)
project(FlowUiInstalledRuntime LANGUAGES CXX)

find_package(FlowUi CONFIG REQUIRED)
add_executable(flowui_runtime_installed_consumer main.cpp)
set_target_properties(flowui_runtime_installed_consumer PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/bin")
target_link_libraries(flowui_runtime_installed_consumer PRIVATE FlowUi::FlowUi)
target_compile_features(flowui_runtime_installed_consumer PRIVATE cxx_std_23)
flowui_package_resources(flowui_runtime_installed_consumer)

enable_testing()
add_test(NAME flowui.runtime.installed COMMAND flowui_runtime_installed_consumer)
set_tests_properties(flowui.runtime.installed PROPERTIES LABELS runtime-cutover TIMEOUT 60)

get_target_property(installed_includes FlowUi::FlowUi INTERFACE_INCLUDE_DIRECTORIES)
set(config_header "FlowUi/Public/Core/configuration/BuildConfig.hpp")
find_path(installed_header_root NAMES "${config_header}" PATHS ${installed_includes}
    NO_DEFAULT_PATH REQUIRED)
foreach(forbidden_header IN ITEMS
        FlowUi/Public/Core/application/App.hpp
        FlowUi/Public/Core/application/AppElementWindows.hpp
        FlowUi/Private/Core/application/AppConstructionBridge.hpp
        FlowUi/Private/Core/application/AppRuntime.hpp
        FlowUi/Private/Core/application/OwnedLaunch.hpp
        FlowUi/Private/Core/application/RunSessionAccess.hpp
        FlowUi/Private/Core/application/NativeAppAccess.hpp
        FlowUi/Private/Core/application/DevAppAccess.hpp
        FlowUi/Private/Core/application/RuntimeTestAccess.hpp
        FlowUi/Private/Contracts/resources/ResourceServiceConcept.hpp
        FlowUi/Private/Core/providerSelection/resources/ResourceServiceSelection.hpp
        FlowUi/Private/Providers/resources/native/NativeResourceService.hpp
        FlowUi/Private/Core/resources/discovery/ResourceDiscovery.hpp
        FlowUi/Private/Core/resources/discovery/ExecutableDirectory.hpp
        FlowUi/Private/ResourceInventory.hpp
        FlowUi/Private/Contracts/application/BootstrapContract.hpp
        FlowUi/Private/Contracts/application/RuntimeTurnTypes.hpp
        FlowUi/Private/Contracts/application/OrchestratorConcept.hpp
        FlowUi/Private/Contracts/application/ExecutionManifestConcept.hpp
        FlowUi/Private/Providers/application/native/NativeExecutionManifest.hpp
        FlowUi/Private/Core/providerSelection/application/OrchestratorSelection.hpp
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

add_test(NAME flowui.resources.C06 COMMAND "${CMAKE_COMMAND}"
    "-DPACKAGE_DIRECTORY=${FlowUi_DIR}" "-DSYSTEM=${CMAKE_SYSTEM_NAME}"
    "-DWIDTH=${CMAKE_SIZEOF_VOID_P}" -P "${CMAKE_CURRENT_LIST_DIR}/TargetMismatch.cmake")
set_tests_properties(flowui.resources.C06 PROPERTIES LABELS resource-manager TIMEOUT 30)

# Compile a direct consumer override against the generated header's explicit preprocessor guard.
add_library(runtime_mismatched_header OBJECT EXCLUDE_FROM_ALL MismatchProbe.cpp)
target_link_libraries(runtime_mismatched_header PRIVATE FlowUi::FlowUi)
target_compile_definitions(runtime_mismatched_header PRIVATE FLOWUI_RENDERER_ABI_ID=0)

# Isolate a differing header/package identity without changing the installed package files.
file(READ "${installed_header_root}/${config_header}" installed_configuration)
string(REGEX REPLACE
    "#define FLOWUI_RENDERER_ABI_SYMBOL [^\n]+"
    "#define FLOWUI_RENDERER_ABI_SYMBOL flowui_runtime_missing_abi"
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

add_test(NAME flowui.runtime.installed.header_mismatch COMMAND "${CMAKE_COMMAND}"
    "-DBUILD_DIRECTORY=${CMAKE_CURRENT_BINARY_DIR}" -DPROBE=runtime_mismatched_header
    "-DEXPECTED=Renderer ABI identity belongs to the configured FlowUi package"
    -P "${CMAKE_CURRENT_LIST_DIR}/ExpectMismatch.cmake")
add_test(NAME flowui.runtime.installed.abi_mismatch COMMAND "${CMAKE_COMMAND}"
    "-DBUILD_DIRECTORY=${CMAKE_CURRENT_BINARY_DIR}" -DPROBE=runtime_mismatched_abi
    -DPREREQUISITE=runtime_mismatched_abi_object -DEXPECTED=flowui_runtime_missing_abi
    -P "${CMAKE_CURRENT_LIST_DIR}/ExpectMismatch.cmake")
set_tests_properties(flowui.runtime.installed.header_mismatch flowui.runtime.installed.abi_mismatch
    PROPERTIES LABELS runtime-cutover TIMEOUT 60 RUN_SERIAL TRUE)
