# The parent selects the compiler before project(). Resolve this bundle before
# validating the providers, generating BuildConfig.hpp or searching for SDKs.
if(NOT CMAKE_SYSTEM_NAME STREQUAL "Emscripten" OR NOT CMAKE_SIZEOF_VOID_P EQUAL 4)
    message(FATAL_ERROR
        "FLOWUI_BROWSER requires wasm32 Emscripten. Configure a new build directory with "
        "emcmake cmake -S . -B build-web -G Ninja -DFLOWUI_BROWSER=ON")
endif()

set(FLOWUI_PROVIDER_EXECUTION_HEADER "FlowUi/Private/Providers/application/browser/BrowserExecutionManifest.hpp")
set(FLOWUI_PROVIDER_EXECUTION_TYPE "::FlowUi::detail::BrowserExecutionManifest")
set(FLOWUI_PROVIDER_EXECUTION_OPTIONS_HEADER "FlowUi/Public/Providers/application/browser/BrowserExecutionOptions.hpp")
set(FLOWUI_PROVIDER_EXECUTION_OPTIONS_TYPE "::FlowUi::BrowserExecutionOptions")
set(FLOWUI_PROVIDER_EXECUTION_MODE CallbackDriven)
set(FLOWUI_PROVIDER_EXECUTION_OPTIONS_REVISION 1)
set(FLOWUI_PROVIDER_EXECUTION_SOURCES src/FlowUi/Private/Providers/application/browser/BrowserOrchestrator.cpp)
set(FLOWUI_PROVIDER_EXECUTION_PUBLIC_HEADER_BASE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/include")
set(FLOWUI_PROVIDER_EXECUTION_PUBLIC_HEADERS "${CMAKE_CURRENT_SOURCE_DIR}/include/${FLOWUI_PROVIDER_EXECUTION_OPTIONS_HEADER}")

set(FLOWUI_PROVIDER_PLATFORM_HEADER "FlowUi/Private/Providers/platform/browser/BrowserPlatformProviderService.hpp")
set(FLOWUI_PROVIDER_PLATFORM_TYPE "::FlowUi::detail::platform::BrowserPlatformProviderService")
set(FLOWUI_PROVIDER_PLATFORM_OPTIONS_HEADER "FlowUi/Public/Providers/platform/browser/BrowserPlatformOptions.hpp")
set(FLOWUI_PROVIDER_PLATFORM_OPTIONS_TYPE "::FlowUi::BrowserPlatformOptions")
set(FLOWUI_PROVIDER_PLATFORM_OPTIONS_REVISION 1)
set(FLOWUI_PROVIDER_PLATFORM_REVISION 3)
set(FLOWUI_PROVIDER_PLATFORM_POLICY 3)
set(FLOWUI_PROVIDER_PLATFORM_SOURCES src/FlowUi/Private/Providers/platform/browser/BrowserPlatformProviderService.cpp)
set(FLOWUI_PROVIDER_PLATFORM_PUBLIC_HEADER_BASE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/include")
set(FLOWUI_PROVIDER_PLATFORM_PUBLIC_HEADERS "${CMAKE_CURRENT_SOURCE_DIR}/include/${FLOWUI_PROVIDER_PLATFORM_OPTIONS_HEADER}")

set(webgl_headers "FlowUi/Private/Providers/renderer/webgl")
set(FLOWUI_PROVIDER_RENDERER_HEADER "${webgl_headers}/WebGlRendererTypes.hpp")
set(FLOWUI_PROVIDER_RENDERER_TYPE "::FlowUi::detail::webgl::WebGlRendererManifest")
set(FLOWUI_PROVIDER_RENDERER_SERVICE_HEADER "${webgl_headers}/WebGlRendererService.hpp")
set(FLOWUI_PROVIDER_RENDERER_RESOURCE_OPS_HEADER "${webgl_headers}/WebGlResourceOps.hpp")
set(FLOWUI_PROVIDER_RENDERER_FORWARD_HEADER "${webgl_headers}/WebGlRendererFwd.hpp")
set(FLOWUI_PROVIDER_RENDERER_PLATFORM_BRIDGE_HEADER "${webgl_headers}/WebGlPlatformBridge.hpp")
set(FLOWUI_PROVIDER_RENDERER_REVISION 1)
set(FLOWUI_PROVIDER_RENDERER_POLICY 2047)
set(FLOWUI_PROVIDER_RENDERER_SOURCES
    src/FlowUi/Private/Providers/renderer/webgl/WebGlCanvas.cpp
    src/FlowUi/Private/Providers/renderer/webgl/WebGlReadback.cpp
    src/FlowUi/Private/Providers/renderer/webgl/WebGlRendererService.cpp
    src/FlowUi/Private/Providers/renderer/webgl/WebGlRendererViewport.cpp)

if(DEFINED _flowui_resource_service_header OR DEFINED _flowui_resource_service_type)
    message(FATAL_ERROR "FLOWUI_BROWSER selects browser resource lookup. Remove the internal resource override.")
endif()
set(_flowui_resource_service_header "FlowUi/Private/Providers/resources/browser/BrowserResourceService.hpp")
set(_flowui_resource_service_type "::FlowUi::detail::BrowserResourceService")

function(_flowui_configure_browser target)
    if(EMSCRIPTEN_VERSION VERSION_EQUAL "4.0.23")
        # This SDK crashes in the LLVM inliner on the storage implementation.
        set_property(SOURCE src/FlowUi/Private/Providers/storage/flowStorage/FlowStorageSystem.cpp
            APPEND PROPERTY COMPILE_OPTIONS -fno-inline-functions)
    endif()
    target_compile_options(${target} PUBLIC "$<$<COMPILE_LANGUAGE:CXX>:-fwasm-exceptions>")
    target_link_options(${target} INTERFACE -fwasm-exceptions
        -sMIN_WEBGL_VERSION=2 -sMAX_WEBGL_VERSION=2 -sALLOW_MEMORY_GROWTH=1 -sSTACK_SIZE=8388608)

    get_property(modules GLOBAL PROPERTY FLOWUI_CONTENT_PROVIDER_MODULES)
    foreach(module IN LISTS modules)
        get_target_property(kind ${module} TYPE)
        if(NOT kind STREQUAL "INTERFACE_LIBRARY")
            target_compile_options(${module} PRIVATE "$<$<COMPILE_LANGUAGE:CXX>:-fwasm-exceptions>")
        endif()
    endforeach()
    if(_flowui_stock_icons)
        foreach(module IN ITEMS plutosvg plutovg)
            if(TARGET ${module})
                get_target_property(imported ${module} IMPORTED)
                if(NOT imported)
                    target_compile_options(${module} PRIVATE -sSUPPORT_LONGJMP=wasm)
                endif()
            endif()
        endforeach()
    endif()
    message(STATUS "FlowUi browser: wasm32, ${FLOWUI_PROVIDER_EXECUTION_MODE}, DOM canvas, WebGL 2")
endfunction()

# Use the same resource inventory as native consumers. Embedding the pack makes
# the virtual files available before main(), even when the app owns its page.
function(_flowui_package_browser_resources target source inventory assets)
    add_custom_target(${target}_flowui_resources)
    add_dependencies(${target}_flowui_resources flowui_resources)
    add_dependencies(${target} ${target}_flowui_resources)
    get_target_property(files FlowUi::FlowUi FLOWUI_RESOURCE_FILES)
    set_property(TARGET ${target} APPEND PROPERTY LINK_DEPENDS "${inventory}")
    foreach(name IN LISTS files)
        set(file "${source}/${name}")
        set_property(TARGET ${target} APPEND PROPERTY LINK_DEPENDS "${file}")
        target_link_options(${target} PRIVATE "SHELL:--embed-file \"${file}@/flowui/${name}\"")
    endforeach()
    if(assets)
        file(GLOB_RECURSE asset_files CONFIGURE_DEPENDS "${assets}/*")
        # A removed input disappears from LINK_DEPENDS. Track membership too so
        # the previous page cannot keep serving deleted files.
        set(asset_inventory "${CMAKE_CURRENT_BINARY_DIR}/CMakeFiles/${target}.flowui-assets")
        file(CONFIGURE OUTPUT "${asset_inventory}" CONTENT "@asset_files@" @ONLY)
        set_property(TARGET ${target} APPEND PROPERTY LINK_DEPENDS "${asset_inventory}" ${asset_files})
        if(asset_files)
            target_link_options(${target} PRIVATE "SHELL:--embed-file \"${assets}@/assets\"")
        endif()
    endif()

    # A caller with an explicit suffix owns the host page and loader.
    get_property(custom_suffix TARGET ${target} PROPERTY SUFFIX SET)
    if(NOT custom_suffix)
        set(shell "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/FlowUiBrowser.html")
        set_target_properties(${target} PROPERTIES SUFFIX ".html")
        set_property(TARGET ${target} APPEND PROPERTY LINK_DEPENDS "${shell}")
        # Keep binary bytes out of the HTML parser when embedding the wasm module.
        target_link_options(${target} PRIVATE -sSINGLE_FILE=1 -sSINGLE_FILE_BINARY_ENCODE=0
            "SHELL:--shell-file \"${shell}\"")
    endif()
endfunction()
