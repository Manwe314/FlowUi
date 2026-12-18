# The runtime and renderer suites use the same SDK-independent host and renderer.
get_filename_component(recording_header_base "${CMAKE_CURRENT_LIST_DIR}/.." ABSOLUTE)
set(recording_source "${CMAKE_CURRENT_LIST_DIR}")
set(recording_manifest_type RecordingRendererManifest)
if(FLOWUI_TEST_CPU_NATIVE_VIEWPORT)
    set(recording_manifest_type CpuNativeRendererManifest)
    flowui_configure(VIEWPORT_INTEROP ON)
    set(recording_native_header "${recording_source}/CpuNativeViewport.hpp")
else()
    flowui_configure(VIEWPORT_INTEROP OFF)
endif()

flowui_configure_providers(
    PLATFORM
        HEADER recording/RecordingPlatformProvider.hpp
        TYPE ::FlowUi::test::recording_resources::RecordingPlatformProviderService
        OPTIONS_HEADER recording/RecordingPlatformOptions.hpp
        OPTIONS_TYPE ::FlowUi::test::recording_resources::RecordingPlatformOptions
        OPTIONS_REVISION 1 REVISION 1 POLICY 4
        PUBLIC_HEADER_BASE_DIR "${recording_header_base}"
        PUBLIC_HEADERS
            "${recording_source}/RecordingPlatformProvider.hpp"
            "${recording_source}/RecordingPlatformOptions.hpp"
    RENDERER
        HEADER recording/RecordingRendererTypes.hpp
        TYPE "::FlowUi::test::recording_resources::${recording_manifest_type}"
        SERVICE_HEADER recording/RecordingRendererService.hpp
        RESOURCE_OPS_HEADER RecordingResourceOps.hpp
        FORWARD_HEADER recording/RecordingRendererFwd.hpp
        PLATFORM_BRIDGE_HEADER recording/RecordingPlatformBridge.hpp
        REVISION 1 POLICY 0
        SOURCES "${recording_source}/RecordingRendererService.cpp"
                "${recording_source}/RecordingRendererViewport.cpp"
        PUBLIC_HEADER_BASE_DIR "${recording_header_base}"
        PUBLIC_HEADERS
            "${recording_source}/RecordingGraphicsTypes.hpp"
            "${recording_source}/RecordingLifecycleTrace.hpp"
            "${recording_source}/RecordingPlatformBridge.hpp"
            "${recording_source}/RecordingRendererFwd.hpp"
            "${recording_source}/RecordingRendererService.hpp"
            "${recording_source}/RecordingRendererTypes.hpp"
            "${recording_source}/RecordingViewportController.hpp"
            "${recording_source}/RecordingViewportTypes.hpp"
            "${recording_header_base}/RecordingResourceOps.hpp"
            ${recording_native_header})

set(CMAKE_DISABLE_FIND_PACKAGE_Vulkan TRUE)
set(CMAKE_DISABLE_FIND_PACKAGE_glfw3 TRUE)
set(CMAKE_DISABLE_FIND_PACKAGE_glslang TRUE)
