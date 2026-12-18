cmake_minimum_required(VERSION 3.25)

project(FlowUi VERSION 0.1.0 LANGUAGES CXX)

include(GNUInstallDirs)
include(cmake/FlowUi.cmake)
_flowui_resolve()
if(FLOWUI_BROWSER)
    include(cmake/FlowUiBrowser.cmake)
elseif(CMAKE_SYSTEM_NAME STREQUAL "Emscripten" AND NOT FLOWUI_PROVIDER_RENDERER_HEADER)
    message(FATAL_ERROR "Use -DFLOWUI_BROWSER=ON for the built-in Emscripten providers.")
endif()
include(cmake/FlowUiSelection.cmake)
include(cmake/FlowUiResources.cmake)
include(cmake/FlowUiContentProviders.cmake)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# Compile with the target toolchain and dialect. Cross builds never run the probe.
include(CheckCXXSourceCompiles)
function(_flowui_probe_result_backend)
    set(CMAKE_TRY_COMPILE_TARGET_TYPE STATIC_LIBRARY)
    check_cxx_source_compiles([=[
        #include <expected>
        #if !defined(__cpp_lib_expected) || __cpp_lib_expected < 202202L
        #error "Use the FlowUi fallback"
        #endif
        std::expected<void, int> value;
    ]=] FLOWUI_HAS_STD_EXPECTED)
    check_cxx_source_compiles([=[
        #include <functional>
        #include <memory>
        std::move_only_function<int()> callback = [value = std::make_unique<int>(1)] {
            return *value;
        };
    ]=] FLOWUI_HAS_MOVE_ONLY_FUNCTION)
    if(FLOWUI_HAS_MOVE_ONLY_FUNCTION)
        set(FLOWUI_STD_MOVE_ONLY_FUNCTION 1 PARENT_SCOPE)
    else()
        set(FLOWUI_STD_MOVE_ONLY_FUNCTION 0 PARENT_SCOPE)
    endif()
    if(FLOWUI_HAS_STD_EXPECTED)
        set(FLOWUI_STD_EXPECTED 1 PARENT_SCOPE)
    else()
        set(FLOWUI_STD_EXPECTED 0 PARENT_SCOPE)
    endif()
endfunction()
_flowui_probe_result_backend()

# Link-time identity for construction across installed generated-header/library boundaries.
string(CONCAT _flowui_abi_input
    "resource-layout1;${CMAKE_SYSTEM_NAME};${CMAKE_SIZEOF_VOID_P};"
    "managed-run2;move-only-callback2;${FLOWUI_STD_MOVE_ONLY_FUNCTION};element-service1;execution1;renderer6;viewport5;platform3;"
    "native-viewport2;storage-bridge3;storage-contract6;storage12;resource-key1;packet4;common3;dev-observation1;policy1;"
    "${FLOWUI_STD_EXPECTED};${FLOWUI_CONFIG_RESOURCE_SERVICE_HEADER};${FLOWUI_CONFIG_RESOURCE_SERVICE_TYPE}")
set(_flowui_facts ${_flowui_features} RENDERER_VULKAN DEFAULT_FONT_BAKING STD_EXPECTED STD_MOVE_ONLY_FUNCTION
    DEV_MEMORY_LEVEL DEV_TIMING_LEVEL DEV_ERROR_LEVEL)
foreach(_flowui_fact IN ITEMS STD_EXPECTED STD_MOVE_ONLY_FUNCTION DEV_MEMORY_LEVEL DEV_TIMING_LEVEL DEV_ERROR_LEVEL)
    set(FLOWUI_CONFIG_${_flowui_fact} "${FLOWUI_${_flowui_fact}}")
endforeach()
foreach(_flowui_fact IN LISTS _flowui_facts)
    string(APPEND _flowui_abi_input ";${_flowui_fact}=${FLOWUI_CONFIG_${_flowui_fact}}")
endforeach()
foreach(_flowui_domain IN LISTS _flowui_provider_domains)
    list(APPEND _flowui_facts PROVIDER_${_flowui_domain}_CUSTOM)
    foreach(_flowui_field IN LISTS _flowui_provider_fields_${_flowui_domain})
        if(_flowui_field MATCHES "(HEADER|TYPE|REVISION|POLICY|MODE)$")
            string(APPEND _flowui_abi_input ";${_flowui_domain}_${_flowui_field}=${FLOWUI_PROVIDER_${_flowui_domain}_${_flowui_field}}")
        endif()
    endforeach()
endforeach()
string(SHA256 _flowui_abi_hash "${_flowui_abi_input}")
string(SUBSTRING "${_flowui_abi_hash}" 0 16 FLOWUI_CONFIG_ABI_ID)
set(FLOWUI_CONFIG_ABI_SYMBOL "flowui_renderer_abi_${FLOWUI_CONFIG_ABI_ID}")
list(APPEND _flowui_facts ABI_ID ABI_SYMBOL)

set(FLOWUI_GENERATED_INCLUDE_DIR "${CMAKE_CURRENT_BINARY_DIR}/include")
configure_file(
    ${CMAKE_CURRENT_SOURCE_DIR}/cmake/FlowUiBuildConfig.hpp.in
    ${FLOWUI_GENERATED_INCLUDE_DIR}/FlowUi/Public/Core/BootStrap/configuration/BuildConfig.hpp
    @ONLY
)

# Dependencies are owned by the selected renderer family.
if(FLOWUI_CONFIG_RENDERER_VULKAN)
find_package(Vulkan REQUIRED)

set(FLOWUI_SHADER_SOURCE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/shaders")
set(FLOWUI_SHADER_OUTPUT_DIR "${CMAKE_CURRENT_BINARY_DIR}/shaders")
set(FLOWUI_SHADER_SOURCES
    "${FLOWUI_SHADER_SOURCE_DIR}/flowui_ui_solid.vert"
    "${FLOWUI_SHADER_SOURCE_DIR}/flowui_ui_msdf.vert"
    "${FLOWUI_SHADER_SOURCE_DIR}/flowui_ui_textured.vert"
    "${FLOWUI_SHADER_SOURCE_DIR}/flowui_ui_solid.frag"
    "${FLOWUI_SHADER_SOURCE_DIR}/flowui_ui_msdf.frag"
    "${FLOWUI_SHADER_SOURCE_DIR}/flowui_ui_textured.frag"
)

if(CMAKE_CROSSCOMPILING)
    find_program(FLOWUI_HOST_GLSLC NAMES glslc HINTS "$ENV{VULKAN_SDK}/Bin" "$ENV{VULKAN_SDK}/bin" NO_CMAKE_FIND_ROOT_PATH NO_CACHE)
    find_program(FLOWUI_HOST_GLSLANG NAMES glslangValidator HINTS "$ENV{VULKAN_SDK}/Bin" "$ENV{VULKAN_SDK}/bin" NO_CMAKE_FIND_ROOT_PATH NO_CACHE)
    set(Vulkan_GLSLC_EXECUTABLE "${FLOWUI_HOST_GLSLC}")
    set(Vulkan_GLSLANG_VALIDATOR_EXECUTABLE "${FLOWUI_HOST_GLSLANG}")
endif()
if(Vulkan_GLSLC_EXECUTABLE)
    set(FLOWUI_SHADER_COMPILER "${Vulkan_GLSLC_EXECUTABLE}")
    set(FLOWUI_SHADER_COMPILE_ARGS -O)
elseif(Vulkan_GLSLANG_VALIDATOR_EXECUTABLE)
    set(FLOWUI_SHADER_COMPILER "${Vulkan_GLSLANG_VALIDATOR_EXECUTABLE}")
    set(FLOWUI_SHADER_COMPILE_ARGS -V)
    message(WARNING "Vulkan glslc was not found; using glslangValidator to compile FlowUi shaders.")
else()
    message(FATAL_ERROR "No shader compiler found. Install Vulkan glslc (preferred) or glslangValidator.")
endif()

set(FLOWUI_SHADER_SPIRV_FILES)
foreach(FLOWUI_SHADER_SOURCE IN LISTS FLOWUI_SHADER_SOURCES)
    get_filename_component(FLOWUI_SHADER_FILE_NAME "${FLOWUI_SHADER_SOURCE}" NAME)
    set(FLOWUI_SHADER_SPIRV "${FLOWUI_SHADER_OUTPUT_DIR}/${FLOWUI_SHADER_FILE_NAME}.spv")

    add_custom_command(
        OUTPUT "${FLOWUI_SHADER_SPIRV}"
        COMMAND ${CMAKE_COMMAND} -E make_directory "${FLOWUI_SHADER_OUTPUT_DIR}"
        COMMAND "${FLOWUI_SHADER_COMPILER}" ${FLOWUI_SHADER_COMPILE_ARGS} "${FLOWUI_SHADER_SOURCE}" -o "${FLOWUI_SHADER_SPIRV}"
        DEPENDS "${FLOWUI_SHADER_SOURCE}" "${FLOWUI_SHADER_SOURCE_DIR}/flowui_ui_coverage.glsl"
        COMMENT "Compiling FlowUi shader ${FLOWUI_SHADER_FILE_NAME}"
        VERBATIM
    )

    list(APPEND FLOWUI_SHADER_SPIRV_FILES "${FLOWUI_SHADER_SPIRV}")
endforeach()

endif()

include(cmake/FlowUiResourcePack.cmake)

set(FLOWUI_MSDF_ATLAS_GEN_DIR "${CMAKE_CURRENT_SOURCE_DIR}/external/msdf-atlas-gen")

set(_flowui_font_dependencies "")
if(NOT FLOWUI_CONFIG_PROVIDER_FONT_MSDF_CUSTOM)
    set(_flowui_artery_dir "")
    foreach(_flowui_subdir IN ITEMS artery-font-format external/artery-font-format subprojects/artery-font-format)
        if(EXISTS "${FLOWUI_MSDF_ATLAS_GEN_DIR}/${_flowui_subdir}/artery-font/std-artery-font.h")
            set(_flowui_artery_dir "${FLOWUI_MSDF_ATLAS_GEN_DIR}/${_flowui_subdir}")
            break()
        endif()
    endforeach()
    if(NOT _flowui_artery_dir)
        message(FATAL_ERROR "Could not find artery-font-format inside external/msdf-atlas-gen (did you init submodules with --recursive?)")
    endif()

    add_library(flowui_artery INTERFACE)
    add_library(FlowUi::artery ALIAS flowui_artery)
    set_target_properties(flowui_artery PROPERTIES EXPORT_NAME artery)
    target_include_directories(flowui_artery SYSTEM INTERFACE
        $<BUILD_INTERFACE:${_flowui_artery_dir}>
        $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}/external/artery-font-format>)
    list(APPEND _flowui_font_dependencies flowui_artery)
endif()

include(cmake/FlowUiDependencies.cmake)

if(FLOWUI_BUILD_FONT_BAKER)
    add_executable(flowui_font_baker tools/flowui_font_baker/main.cpp)
    target_link_libraries(flowui_font_baker PRIVATE flowui_font_cpu)
    target_include_directories(flowui_font_baker PRIVATE "${FLOWUI_GENERATED_INCLUDE_DIR}" "${CMAKE_CURRENT_SOURCE_DIR}/include")
    target_compile_features(flowui_font_baker PRIVATE cxx_std_23)
    target_compile_options(flowui_font_baker PRIVATE $<$<CXX_COMPILER_ID:MSVC>:/utf-8>)
    if(MSVC)
        target_sources(flowui_font_baker PRIVATE tools/utf8.manifest)
    endif()
endif()

if(FLOWUI_BAKED_CHANGES)
    if(CMAKE_CROSSCOMPILING)
        if(FLOWUI_HOST_DEV_GENERATOR)
            add_executable(flowui-dev-generate IMPORTED GLOBAL)
            set_property(TARGET flowui-dev-generate PROPERTY IMPORTED_LOCATION "${FLOWUI_HOST_DEV_GENERATOR}")
        else()
            include(ExternalProject)
            find_program(FLOWUI_HOST_CXX_COMPILER NAMES c++ clang++ g++ cl REQUIRED NO_CMAKE_FIND_ROOT_PATH NO_CACHE)
            set(host_generator_directory "${CMAKE_CURRENT_BINARY_DIR}/host-tools/dev-generate")
            set(host_executable_suffix "")
            if(CMAKE_HOST_WIN32)
                set(host_executable_suffix ".exe")
            endif()
            set(host_generator "${host_generator_directory}/flowui-dev-generate${host_executable_suffix}")
            ExternalProject_Add(flowui_host_generator
                SOURCE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/tools/flowui-dev-generate"
                BINARY_DIR "${host_generator_directory}"
                CMAKE_GENERATOR Ninja
                CMAKE_ARGS "-DCMAKE_CXX_COMPILER=${FLOWUI_HOST_CXX_COMPILER}" -DCMAKE_BUILD_TYPE=Release -DCMAKE_TOOLCHAIN_FILE=
                INSTALL_COMMAND ""
                BUILD_ALWAYS TRUE
                BUILD_BYPRODUCTS "${host_generator}")
            add_executable(flowui-dev-generate IMPORTED GLOBAL)
            set_property(TARGET flowui-dev-generate PROPERTY IMPORTED_LOCATION "${host_generator}")
            add_dependencies(flowui-dev-generate flowui_host_generator)
        endif()
    else()
        add_subdirectory(tools/flowui-dev-generate)
    endif()
endif()

add_library(flowui_image_decode STATIC src/FlowUi/Private/Core/Service/resources/images/RgbaImageDecode.cpp)
set_target_properties(flowui_image_decode PROPERTIES POSITION_INDEPENDENT_CODE ON)
target_include_directories(flowui_image_decode PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/external")
set_property(GLOBAL APPEND PROPERTY FLOWUI_CONTENT_PROVIDER_MODULES flowui_image_decode)

_flowui_add_content_module(flowui_text_provider TEXT_LAYOUT
    "${CMAKE_CURRENT_SOURCE_DIR}/src/FlowUi/Private/Providers/textLayout/basic/BasicTextLayoutProvider.cpp")
add_library(flowui_font_validation STATIC src/FlowUi/Private/Contracts/resources/fontMSDF/FontCpuAssetValidation.cpp)
set_target_properties(flowui_font_validation PROPERTIES POSITION_INDEPENDENT_CODE ON)
target_compile_features(flowui_font_validation PUBLIC cxx_std_23)
target_include_directories(flowui_font_validation PRIVATE "${FLOWUI_GENERATED_INCLUDE_DIR}" "${CMAKE_CURRENT_SOURCE_DIR}/include")
set_property(GLOBAL APPEND PROPERTY FLOWUI_CONTENT_PROVIDER_MODULES flowui_font_validation)

_flowui_add_content_module(flowui_font_cpu FONT_MSDF
    "${CMAKE_CURRENT_SOURCE_DIR}/src/FlowUi/Private/Providers/resources/fontMSDF/msdfAtlas/ArteryFontCodec.cpp")
get_target_property(flowui_font_module_type flowui_font_cpu TYPE)
if(flowui_font_module_type STREQUAL "INTERFACE_LIBRARY")
    target_link_libraries(flowui_font_cpu INTERFACE flowui_font_validation)
else()
    target_link_libraries(flowui_font_cpu PRIVATE flowui_font_validation)
endif()
if(NOT FLOWUI_CONFIG_PROVIDER_FONT_MSDF_CUSTOM)
    target_link_libraries(flowui_font_cpu PRIVATE FlowUi::artery flowui_image_decode)
    if(FLOWUI_CONFIG_DEFAULT_FONT_BAKING)
        # Generation is one shared implementation. Runtime consumers without the
        # baking policy need only the codec, even when the standalone tool is built.
        add_library(flowui_font_baking STATIC src/FlowUi/Private/Providers/resources/fontMSDF/msdfAtlas/MsdfAtlasFontBaker.cpp)
        set_target_properties(flowui_font_baking PROPERTIES POSITION_INDEPENDENT_CODE ON EXPORT_NAME font_baking)
        target_include_directories(flowui_font_baking PRIVATE "${FLOWUI_GENERATED_INCLUDE_DIR}" "${CMAKE_CURRENT_SOURCE_DIR}/include" "${CMAKE_CURRENT_SOURCE_DIR}/external")
        target_compile_features(flowui_font_baking PUBLIC cxx_std_23)
        target_link_libraries(flowui_font_baking PRIVATE msdf-atlas-gen::msdf-atlas-gen flowui_font_validation)
        target_link_libraries(flowui_font_cpu PRIVATE $<BUILD_INTERFACE:flowui_font_baking>)
        if(FLOWUI_RUNTIME_FONT_BAKING)
            target_link_libraries(flowui_font_cpu PRIVATE $<INSTALL_INTERFACE:FlowUi::font_baking>)
            set_property(GLOBAL APPEND PROPERTY FLOWUI_CONTENT_PROVIDER_MODULES flowui_font_baking)
        else()
            set(FLOWUI_OPTIONAL_FONT_BAKING_EXPORT ON)
        endif()
    else()
        target_sources(flowui_font_cpu PRIVATE src/FlowUi/Private/Providers/resources/fontMSDF/msdfAtlas/MsdfAtlasFontBaker.cpp)
    endif()
endif()
if(FLOWUI_ICON_MANAGER)
    _flowui_add_content_module(flowui_icon_provider ICON_RASTER
        "${CMAKE_CURRENT_SOURCE_DIR}/src/FlowUi/Private/Providers/resources/iconRaster/plutoSvg/PlutoSvgIconRasterProvider.cpp")
    if(_flowui_stock_icons)
        target_link_libraries(flowui_icon_provider PRIVATE plutosvg::plutosvg)
    endif()
endif()

add_library(flowui)
add_library(FlowUi::FlowUi ALIAS flowui)
foreach(_flowui_fact IN LISTS _flowui_facts)
    set_property(TARGET flowui PROPERTY FLOWUI_CONFIG_${_flowui_fact} "${FLOWUI_CONFIG_${_flowui_fact}}")
    set_property(TARGET flowui APPEND PROPERTY EXPORT_PROPERTIES FLOWUI_CONFIG_${_flowui_fact})
endforeach()
get_target_property(flowui_library_type flowui TYPE)
if(flowui_library_type STREQUAL "SHARED_LIBRARY")
    target_compile_definitions(flowui PUBLIC FLOWUI_SHARED_LIBRARY=1)
endif()
set_target_properties(flowui PROPERTIES
    WINDOWS_EXPORT_ALL_SYMBOLS ON
    POSITION_INDEPENDENT_CODE ON
    FLOWUI_RESOURCE_KEY_FORMAT_VERSION 1
    FLOWUI_RESOURCE_DIRECTORY "${FLOWUI_RESOURCE_DIRECTORY}"
    FLOWUI_RESOURCE_SUBDIRECTORY "${FLOWUI_RESOURCE_SUBDIRECTORY}"
    FLOWUI_RESOURCE_INVENTORY "${FLOWUI_RESOURCE_INVENTORY}"
    FLOWUI_RESOURCE_FILES "${FLOWUI_RESOURCE_FILES}")
target_compile_options(flowui PUBLIC
    $<$<CXX_COMPILER_ID:MSVC>:/Zc:preprocessor>
    $<$<CXX_COMPILER_ID:MSVC>:/bigobj>
    $<$<CXX_COMPILER_ID:MSVC>:/utf-8>)
target_link_libraries(flowui PRIVATE ${CMAKE_DL_LIBS})
add_dependencies(flowui flowui_resources)
set_target_properties(flowui PROPERTIES EXPORT_NAME FlowUi)
add_dependencies(flowui flowui_shaders)

if(FLOWUI_BROWSER)
    _flowui_configure_browser(flowui)
else()
    target_sources(flowui PRIVATE src/FlowUi/Private/Providers/resources/native/NativeResourceService.cpp)
endif()

# Keep the hot Clay_EndLayout bucket scan aligned when the linked launcher changes size.
if(PROJECT_IS_TOP_LEVEL AND CMAKE_CXX_COMPILER_ID STREQUAL "GNU" AND CMAKE_SYSTEM_PROCESSOR MATCHES "^(x86_64|AMD64|amd64)$")
    set_property(SOURCE src/FlowUi/Private/Core/UserInterface/layout/clay/Clay.cpp APPEND PROPERTY
        COMPILE_OPTIONS "$<$<CONFIG:Release>:-falign-loops=32>")
endif()

target_sources(flowui
    PRIVATE
        src/FlowUi/Private/Core/UserInterface/layout/clay/Clay.cpp
        src/FlowUi/Public/Core/Service/AppService.cpp
        src/FlowUi/Public/Core/BootStrap/Run.cpp
        src/FlowUi/Private/Core/Runtime/AppRuntimeTurn.cpp
        src/FlowUi/Private/Core/Runtime/AppRuntime.cpp
        src/FlowUi/Public/Core/Service/graphics/Color.cpp
        src/FlowUi/Public/Core/Service/resources/Resources.cpp
        src/FlowUi/Public/Core/Service/defaults/FontDefaults.cpp
        src/FlowUi/Public/Core/Service/defaults/InputDefaults.cpp
        src/FlowUi/Public/Core/Service/defaults/ShortcutDefaults.cpp
        src/FlowUi/Public/Core/Service/defaults/TextureDefaults.cpp
        src/FlowUi/Public/Core/Service/defaults/ThemeDefaults.cpp
        src/FlowUi/Private/Core/Service/resources/discovery/ResourceDiscovery.cpp
        src/FlowUi/Public/Core/Service/managers/FontManager.cpp
        src/FlowUi/Private/Core/Service/managers/fonts/FontCatalogController.cpp
        src/FlowUi/Public/Core/Service/managers/ElementManager.cpp
		src/FlowUi/Public/Core/Service/managers/ActionManager.cpp
        src/FlowUi/Private/Core/Service/managers/elements/ElementStorageController.cpp
        src/FlowUi/Public/Core/Service/managers/ImageManager.cpp
        src/FlowUi/Public/Core/UserInterface/inputFields/InputFieldManager.cpp
		src/FlowUi/Public/Core/UserInterface/popups/PopupManager.cpp
        src/FlowUi/Public/Core/Service/managers/ShortcutManager.cpp
        src/FlowUi/Public/Core/Service/managers/ThemeManager.cpp
        src/FlowUi/Private/Core/Service/managers/themes/ThemeStorageController.cpp
        src/FlowUi/Public/Core/UserInterface/UiManager.cpp
        src/FlowUi/Private/Core/UserInterface/UiManagerState.cpp
        src/FlowUi/Private/Core/UserInterface/PointerInteraction.cpp
        src/FlowUi/Private/Core/UserInterface/elementSystem/FlowUiElementBridge.cpp
		src/FlowUi/Private/Core/UserInterface/text/TextLayoutValidation.cpp
		src/FlowUi/Private/Core/UserInterface/text/TextLineBreaker.cpp
		src/FlowUi/Private/Core/UserInterface/text/TextLayoutService.cpp
		src/FlowUi/Private/Core/UserInterface/text/TextStorage.cpp
        src/FlowUi/Private/Core/BootStrap/RendererBuildInfo.cpp
        src/FlowUi/Private/Core/Runtime/renderPreparation/UiRenderCompiler.cpp
        src/FlowUi/Private/Core/Runtime/renderPreparation/CommonViewportCompiler.cpp
        src/FlowUi/Private/Core/Service/managers/viewports/ViewportManager.cpp
        src/FlowUi/Private/Core/Service/managers/viewports/ViewportFrameInput.cpp
        src/FlowUi/Private/Core/Service/managers/viewports/ViewportRegistry.cpp
        src/FlowUi/Private/Providers/storage/flowStorage/FlowStorageSystem.cpp
        src/FlowUi/Private/Core/Service/managers/storage/ResourceKeyDiagnostics.cpp
        src/FlowUi/Private/Core/Service/managers/storage/StorageRecordAccess.cpp
        src/FlowUi/Private/Core/Runtime/input/InputQueue.cpp
        src/FlowUi/Private/Core/Runtime/input/InputState.cpp
        src/FlowUi/Private/Core/Runtime/input/InputService.cpp
        src/FlowUi/Private/Core/Runtime/windows/WindowPlatformServices.cpp

)

foreach(_flowui_domain IN ITEMS EXECUTION PLATFORM RENDERER TRANSLATORS STORAGE)
    target_sources(flowui PRIVATE ${FLOWUI_PROVIDER_${_flowui_domain}_SOURCES})
endforeach()
if(FLOWUI_CONFIG_RENDERER_VULKAN)
    target_sources(flowui PRIVATE
        src/FlowUi/Private/Providers/renderer/vulkan/vulkanViewPort/ViewportStorageController.cpp
        src/FlowUi/Private/Providers/renderer/vulkan/vulkanViewPort/VulkanViewPortManager.cpp
        src/FlowUi/Private/Providers/renderer/vulkan/vulkanViewPort/VulkanRendererViewport.cpp
        src/FlowUi/Private/Providers/renderer/vulkan/vulkanViewPort/VulkanViewportResourceAccess.cpp
        src/FlowUi/Private/Providers/renderer/vulkan/vulkanViewPort/VulkanNativeViewportApi.cpp
        src/FlowUi/Private/Providers/renderer/vulkan/vulkanService/Vk_UiRenderer.cpp
        src/FlowUi/Private/Providers/renderer/vulkan/vulkanStorageBridge/VulkanResourceOps.cpp
        src/FlowUi/Private/Providers/renderer/vulkan/vulkanStorageBridge/Vma.cpp
        src/FlowUi/Private/Core/Runtime/access/NativeAppAccess.cpp
        src/FlowUi/Private/Providers/renderer/vulkan/vulkanService/VulkanApplication.cpp
        src/FlowUi/Private/Providers/renderer/vulkan/vulkanService/VulkanRendererService.cpp
        src/FlowUi/Private/Providers/renderer/vulkan/vulkanService/VulkanRendererReadback.cpp
        src/FlowUi/Private/Providers/renderer/vulkan/vulkanService/VulkanRendererWork.cpp
        src/FlowUi/Private/Providers/renderer/vulkan/vulkanService/VulkanRendererWindow.cpp
        src/FlowUi/Private/Providers/renderer/vulkan/vulkanService/VulkanRendererDiagnostics.cpp
        src/FlowUi/Private/Providers/renderer/vulkan/vulkanService/VulkanGpuTiming.cpp
        src/FlowUi/Private/Providers/renderer/vulkan/vulkanService/VulkanGpuMemoryProbe.cpp
        src/FlowUi/Private/Providers/renderer/vulkan/vulkanService/VulkanFontAtlas.cpp
        src/FlowUi/Private/Providers/renderer/vulkan/vulkanPlatformBridge/VulkanPlatformBridge.cpp
        src/FlowUi/Private/Providers/renderer/vulkan/vulkanService/Vk_Context.cpp
        src/FlowUi/Private/Providers/renderer/vulkan/vulkanService/Vk_Frames.cpp
        src/FlowUi/Private/Providers/renderer/vulkan/vulkanService/Vk_Swapchain.cpp
    )
endif()
target_include_directories(flowui PRIVATE ${FLOWUI_PROVIDER_EXECUTION_PRIVATE_INCLUDE_DIRECTORIES})
set(_flowui_provider_header_install "")
foreach(_flowui_domain IN ITEMS PLATFORM EXECUTION RENDERER)
    if(FLOWUI_PROVIDER_${_flowui_domain}_PUBLIC_HEADERS)
        string(TOLOWER "${_flowui_domain}_provider_headers" _flowui_file_set)
        target_sources(flowui PUBLIC FILE_SET ${_flowui_file_set} TYPE HEADERS
            BASE_DIRS "${FLOWUI_PROVIDER_${_flowui_domain}_PUBLIC_HEADER_BASE_DIR}"
            FILES ${FLOWUI_PROVIDER_${_flowui_domain}_PUBLIC_HEADERS})
        list(APPEND _flowui_provider_header_install FILE_SET ${_flowui_file_set} DESTINATION "${CMAKE_INSTALL_INCLUDEDIR}")
    endif()
endforeach()

include(cmake/FlowUiHeaders.cmake)
foreach(flowui_header IN LISTS FLOWUI_PUBLIC_HEADERS FLOWUI_PRIVATE_SUPPORT_HEADERS FLOWUI_RUNTIME_ONLY_HEADERS)
    target_sources(flowui PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/include/${flowui_header}")
endforeach()
target_sources(flowui PRIVATE include/FlowUi.hpp include/FSEL.hpp external/clay.h)

if(FLOWUI_DEV_MODE)
	target_sources(flowui
		PRIVATE
			src/devSystems/devTooling/bake/DevBakePipeline.cpp
			src/devSystems/devTooling/bake/DevChangesReview.cpp
			src/devSystems/devTooling/bake/DevChangesRuntime.cpp
			src/devSystems/devTooling/catalogue/DevCatalogues.cpp
			src/devSystems/devTooling/overlay/DevOverlayService.cpp
			src/devSystems/devTooling/inspect/DevInspectInteractionController.cpp
			src/devSystems/devInterface/Permanents/Backend/DevInspectSelection.cpp
			src/devSystems/devInterface/Permanents/Elements/DevInspectOverlayMenu.cpp
			src/FlowUi/Private/Core/Runtime/access/DevAppAccess.cpp
			src/devSystems/devTooling/override/DevOverrideApply.cpp
			src/devSystems/devTooling/override/DevOverrideCapture.cpp
			src/devSystems/devTooling/override/DevOverrideEngine.cpp
			src/devSystems/devTooling/override/DevOverrideTypes.cpp
			src/devSystems/devTooling/tree/DevTreeCapture.cpp
			src/devSystems/devTooling/schema/DevSchemaRegistry.cpp
			src/devSystems/devInterface/Permanents/Backend/DevInterface.cpp
			src/devSystems/devInterface/Permanents/Elements/DevContent.cpp
			src/devSystems/devInterface/Permanents/Elements/DevContentAreas.cpp
			src/devSystems/devInterface/Inspect/DevThemeEditorModel.cpp
			src/devSystems/devInterface/Inspect/Selector/DevThemeSelector.cpp
			src/devSystems/devInterface/Inspect/Inspector/DevThemeInspector.cpp
			src/devSystems/devInterface/Inspect/Workbench/DevThemeWorkbench.cpp
			src/devSystems/devInterface/Inspect/Selector/DevInspectSelector.cpp
			src/devSystems/devInterface/Inspect/Selector/DevInspectSelectorElements.cpp
			src/devSystems/devInterface/Inspect/Workbench/DevPreviewViewPortRendering.cpp
			src/devSystems/devInterface/Inspect/Workbench/DevInspectWorkbench.cpp
			src/devSystems/devInterface/Inspect/Workbench/DevClayWorkbench.cpp
			src/devSystems/devInterface/Inspect/Workbench/DevClayDataDump.cpp
			src/devSystems/devInterface/Inspect/Workbench/DevClayCodeGenerator.cpp
			src/devSystems/devInterface/Inspect/Inspector/DevInspectInspector.cpp
			src/devSystems/devInterface/Inspect/Inspector/DevClayInspector.cpp
			src/devSystems/devInterface/Inspect/Inspector/TypeEditorElements/DevTypeEditorElements.cpp
			src/devSystems/devInterface/Inspect/DevValueSummary.cpp
			src/devSystems/devInterface/Performance/Selector/DevPerformanceSelector.cpp
			src/devSystems/devInterface/Performance/Selector/DevPerformanceSelectorElements.cpp
			src/devSystems/devInterface/Performance/Workbench/DevTimelineLayout.cpp
			src/devSystems/devInterface/Performance/Workbench/DevTimelineViewport.cpp
			src/devSystems/devInterface/Memory/Workbench/DevMemoryHistoryViewport.cpp
			src/devSystems/devInterface/Performance/DevPerformanceSelection.cpp
			src/devSystems/devInterface/Permanents/Elements/DevSelectorSearch.cpp
			src/devSystems/devInterface/Performance/Workbench/DevPerformanceWorkbench.cpp
			src/devSystems/devInterface/Performance/Workbench/DevTimelineData.cpp
			src/devSystems/devInterface/Performance/Workbench/DevTimelineControls.cpp
			src/devSystems/devInterface/Performance/Workbench/DevWorkbenchHeader.cpp
			src/devSystems/devInterface/Performance/Workbench/DevContiguousTimelineStrip.cpp
			src/devSystems/devInterface/Performance/Workbench/DevDrillDownTimelineCard.cpp
			src/devSystems/devInterface/Performance/Inspector/DevPerformanceInspector.cpp
			src/devSystems/devInterface/Memory/Selector/DevMemorySelector.cpp
			src/devSystems/devInterface/Memory/Workbench/DevMemoryWorkbench.cpp
			src/devSystems/devInterface/Memory/Workbench/DevMemoryWorkbenchData.cpp
			src/devSystems/devInterface/Memory/Workbench/DevMemoryWorkbenchControls.cpp
			src/devSystems/devInterface/Memory/Inspector/DevMemoryInspector.cpp
			src/devSystems/devInterface/Memory/Analysis/DevMemoryCapacityTool.cpp
			src/devSystems/devInterface/Memory/Analysis/DevMemoryPlanner.cpp
			src/devSystems/devInterface/Memory/Analysis/DevMemorySession.cpp
			src/devSystems/devInterface/Memory/Analysis/DevMemoryContextControls.cpp
			src/devSystems/devInterface/Diagnostics/Selector/DevDiagnosticsSelector.cpp
			src/devSystems/devInterface/Diagnostics/DevDiagnosticsModel.cpp
			src/devSystems/devInterface/Diagnostics/DevDiagnosticsControls.cpp
			src/devSystems/devInterface/Diagnostics/Workbench/DevDiagnosticsWorkbench.cpp
			src/devSystems/devInterface/Diagnostics/Inspector/DevDiagnosticsInspector.cpp
			src/devSystems/devInterface/Changes/Selector/DevChangesSelector.cpp
			src/devSystems/devInterface/Changes/DevChangesModel.cpp
			src/devSystems/devInterface/Changes/DevChangesControls.cpp
			src/devSystems/devInterface/Changes/Workbench/DevChangesWorkbench.cpp
			src/devSystems/devInterface/Changes/Inspector/DevChangesInspector.cpp
			src/devSystems/devInterface/Catalogue/Selector/DevCatalogueSelector.cpp
			src/devSystems/devInterface/Catalogue/DevCatalogueModel.cpp
			src/devSystems/devInterface/Catalogue/Workbench/DevCatalogueWorkbench.cpp
			src/devSystems/devInterface/Catalogue/Inspector/DevCatalogueInspector.cpp
			src/devSystems/devInterface/Permanents/Elements/DevContentHeader.cpp
			src/devSystems/devInterface/Permanents/Elements/DevInterface.cpp
			src/devSystems/devInterface/Permanents/Elements/DevInterfaceFooter.cpp
			src/devSystems/devInterface/Permanents/Elements/DevInterfaceHeader.cpp
			src/devSystems/devMonitoringAndReporting/DevMonitoringAndReporting.cpp
			src/devSystems/devMonitoringAndReporting/errors/DevError.cpp
			src/devSystems/devMonitoringAndReporting/errors/DevErrorRecorder.cpp
			src/devSystems/devMonitoringAndReporting/errors/DevErrorStackProvider.cpp
			src/devSystems/devMonitoringAndReporting/memory/DevMemory.cpp
			src/devSystems/devMonitoringAndReporting/memory/DevEnvironmentMemoryProbe.cpp
			src/devSystems/devMonitoringAndReporting/memory/DevExternalMemoryScope.cpp
			src/devSystems/devMonitoringAndReporting/memory/DevMemoryRecorder.cpp
			src/devSystems/devMonitoringAndReporting/memory/DevMemoryProbe.cpp
			src/devSystems/devMonitoringAndReporting/reporting/DevMemoryReporting.cpp
			src/devSystems/devMonitoringAndReporting/reporting/DevErrorAdvice.cpp
			src/devSystems/devMonitoringAndReporting/reporting/DevErrorAdviceCatalogue.cpp
			src/devSystems/devMonitoringAndReporting/reporting/DevErrorReporting.cpp
			src/devSystems/devMonitoringAndReporting/reporting/DevDiagnosticsReporting.cpp
			src/devSystems/devMonitoringAndReporting/reporting/DevDiagnosticsExport.cpp
			src/devSystems/devMonitoringAndReporting/reporting/DevPerformanceCapture.cpp
			src/devSystems/devMonitoringAndReporting/reporting/DevPerformanceExport.cpp
			src/devSystems/devMonitoringAndReporting/reporting/DevTimingReporting.cpp
			src/devSystems/devMonitoringAndReporting/timing/DevTiming.cpp
			src/devSystems/devMonitoringAndReporting/timing/DevGpuTiming.cpp
			src/devSystems/devMonitoringAndReporting/timing/DevTimingRecorder.cpp
			src/devSystems/devMonitoringAndReporting/timing/DevTimingZone.cpp
			src/devSystems/devTooling/DevTooling.cpp
		PUBLIC
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/devSystems/devTooling/bake/DevBakedChanges.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/devSystems/devTooling/bake/DevBakePipeline.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/devSystems/devTooling/bake/DevBakeTypes.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/devSystems/devTooling/bake/DevBakeValidation.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/devSystems/devTooling/bake/DevBakedChangesMetadata.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/devSystems/devTooling/bake/DevChangesReview.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/devSystems/devTooling/bake/DevChangesRuntime.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/devSystems/devInterface/Changes/DevChangesModel.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/devSystems/devInterface/Changes/DevChangesControls.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/devSystems/devInterface/Changes/DevChangesUi.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/devSystems/devTooling/catalogue/DevCatalogLease.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/devSystems/devTooling/catalogue/DevCatalogTypes.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/devSystems/devTooling/catalogue/DevCatalogues.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/devSystems/devTooling/catalogue/DevElementPreviews.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/devSystems/devInterface/Permanents/Elements/DevFselThemeSpecimens.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/devSystems/devTooling/overlay/DevOverlayCommandBuffer.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/devSystems/devTooling/overlay/DevOverlayService.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/devSystems/devTooling/overlay/DevOverlayTypes.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/devSystems/devTooling/inspect/DevInspectInteractionController.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/devSystems/devInterface/Permanents/Backend/DevInspectSelection.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/devSystems/devInterface/Permanents/Elements/DevInspectOverlayMenu.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/devSystems/devTooling/override/DevOverrideApply.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/devSystems/devTooling/override/DevOverrideCapture.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/devSystems/devTooling/override/DevOverrideEngine.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/devSystems/devTooling/override/DevOverrideTypes.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/devSystems/devTooling/schema/DevClayTypeAdapters.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/devSystems/devTooling/schema/DevFlowUiTypeAdapters.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/devSystems/devTooling/schema/DevSchemaDescriptor.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/devSystems/devTooling/schema/DevSchemaRegistry.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/devSystems/devTooling/schema/DevSchemaTypes.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/devSystems/devTooling/tree/DevTreeCapture.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/devSystems/devTooling/tree/DevTreeTypes.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/FlowUi/Private/Core/UserInterface/layout/clay/ClayDevTreeBridge.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/devSystems/devSystems.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/devSystems/devInterface/Permanents/Backend/DevInterface.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/devSystems/devInterface/Permanents/Backend/DevInterfaceIcons.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/devSystems/devInterface/Permanents/Backend/DevInterfaceState.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/devSystems/devInterface/Permanents/Backend/DevTheme.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/devSystems/devInterface/Permanents/Elements/DevContent.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/devSystems/devInterface/Permanents/Elements/DevContentAreas.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/devSystems/devInterface/Inspect/DevInspectContentParameters.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/devSystems/devInterface/Inspect/DevThemeEditorData.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/devSystems/devInterface/Inspect/Selector/DevThemeSelector.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/devSystems/devInterface/Inspect/DevThemeEditorModel.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/devSystems/devInterface/Inspect/DevValueSummary.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/devSystems/devInterface/Inspect/Inspector/DevThemeInspector.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/devSystems/devInterface/Inspect/Workbench/DevThemeWorkbench.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/devSystems/devInterface/Inspect/Selector/DevInspectSelector.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/devSystems/devInterface/Inspect/Selector/DevInspectSelectorElements.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/devSystems/devInterface/Inspect/Workbench/DevInspectWorkbench.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/devSystems/devInterface/Inspect/Workbench/DevClayWorkbench.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/devSystems/devInterface/Inspect/Workbench/DevClayDataDump.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/devSystems/devInterface/Inspect/Workbench/DevClayCodeGenerator.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/devSystems/devInterface/Inspect/Inspector/DevInspectInspector.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/devSystems/devInterface/Inspect/Inspector/DevClayInspector.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/devSystems/devInterface/Inspect/Inspector/TypeEditorElements/DevTypeEditorElements.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/devSystems/devInterface/Performance/DevPerformanceContentParameters.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/devSystems/devInterface/Performance/Selector/DevPerformanceSelector.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/devSystems/devInterface/Performance/Selector/DevPerformanceSelectorElements.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/devSystems/devInterface/Performance/DevPerformanceSelection.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/devSystems/devInterface/Permanents/Elements/DevSelectorSearch.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/devSystems/devInterface/Permanents/Elements/DevSelectorStyle.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/devSystems/devInterface/Performance/Workbench/DevPerformanceWorkbench.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/devSystems/devInterface/Performance/Workbench/DevTimelineData.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/devSystems/devInterface/Performance/Workbench/DevTimelineControls.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/devSystems/devInterface/Performance/Workbench/DevTimelineLayout.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/devSystems/devInterface/Performance/Workbench/DevTimelineViewport.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/devSystems/devInterface/CommonViewportDrawList.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/devSystems/devInterface/Performance/Workbench/DevWorkbenchHeader.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/devSystems/devInterface/Performance/Workbench/DevContiguousTimelineStrip.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/devSystems/devInterface/Performance/Workbench/DevDrillDownTimelineCard.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/devSystems/devInterface/Performance/Inspector/DevPerformanceInspector.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/devSystems/devInterface/Performance/Inspector/DevPerformanceAnalysis.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/devSystems/devInterface/Performance/Inspector/DevPerformanceCapturePolicy.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/devSystems/devInterface/Memory/DevMemoryContentParameters.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/devSystems/devInterface/Memory/Selector/DevMemorySelector.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/devSystems/devInterface/Memory/Selector/DevMemorySelection.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/devSystems/devInterface/Memory/Workbench/DevMemoryWorkbench.hpp>
            $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/devSystems/devInterface/Memory/Workbench/DevMemoryWorkbenchData.hpp>
            $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/devSystems/devInterface/Memory/Workbench/DevMemoryWorkbenchControls.hpp>
            $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/devSystems/devInterface/Memory/Workbench/DevMemoryHistoryViewport.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/devSystems/devInterface/Memory/Inspector/DevMemoryInspector.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/devSystems/devInterface/Memory/Analysis/DevMemoryPlanner.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/devSystems/devInterface/Memory/Analysis/DevMemorySession.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/devSystems/devInterface/Memory/Analysis/DevMemoryUi.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/devSystems/devInterface/Memory/Analysis/DevMemoryContextControls.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/devSystems/devInterface/Diagnostics/DevDiagnosticsContentParameters.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/devSystems/devInterface/Diagnostics/DevDiagnosticsModel.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/devSystems/devInterface/Diagnostics/DevDiagnosticsControls.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/devSystems/devInterface/Diagnostics/DevDiagnosticsUi.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/devSystems/devInterface/Diagnostics/DevDiagnosticsIcons.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/devSystems/devInterface/Diagnostics/Selector/DevDiagnosticsSelector.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/devSystems/devInterface/Diagnostics/Workbench/DevDiagnosticsWorkbench.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/devSystems/devInterface/Diagnostics/Inspector/DevDiagnosticsInspector.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/devSystems/devInterface/Changes/DevChangesContentParameters.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/devSystems/devInterface/Changes/Selector/DevChangesSelector.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/devSystems/devInterface/Changes/Workbench/DevChangesWorkbench.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/devSystems/devInterface/Changes/Inspector/DevChangesInspector.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/devSystems/devInterface/Catalogue/DevCatalogueContentParameters.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/devSystems/devInterface/Catalogue/DevCatalogueModel.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/devSystems/devInterface/Catalogue/DevCatalogueFocus.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/devSystems/devInterface/Catalogue/Selector/DevCatalogueSelector.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/devSystems/devInterface/Catalogue/Workbench/DevCatalogueWorkbench.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/devSystems/devInterface/Catalogue/Inspector/DevCatalogueInspector.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/devSystems/devInterface/Permanents/Elements/DevContentHeader.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/devSystems/devInterface/Permanents/Elements/DevInterface.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/devSystems/devInterface/Permanents/Elements/DevInterfaceFooter.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/devSystems/devInterface/Permanents/Elements/DevInterfaceHeader.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/devSystems/devMonitoringAndReporting/DevMonitoringAndReporting.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/devSystems/devMonitoringAndReporting/errors/DevError.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/devSystems/devMonitoringAndReporting/errors/DevErrorRecorder.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/devSystems/devMonitoringAndReporting/errors/DevErrorStackProvider.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/devSystems/devMonitoringAndReporting/errors/DevErrorTypes.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/devSystems/devMonitoringAndReporting/memory/DevMemory.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/devSystems/devMonitoringAndReporting/memory/DevContainerMemory.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/devSystems/devMonitoringAndReporting/memory/DevEnvironmentMemoryProbe.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/devSystems/devMonitoringAndReporting/memory/DevExternalMemoryScope.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/devSystems/devMonitoringAndReporting/memory/DevMemoryTypes.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/devSystems/devMonitoringAndReporting/memory/DevMemoryRecorder.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/devSystems/devMonitoringAndReporting/memory/DevMemoryProbe.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/devSystems/devMonitoringAndReporting/memory/DevMemorySources.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/devSystems/devMonitoringAndReporting/reporting/DevMemoryReporting.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/devSystems/devMonitoringAndReporting/reporting/DevErrorAdvice.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/devSystems/devMonitoringAndReporting/reporting/DevErrorReporting.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/devSystems/devMonitoringAndReporting/reporting/DevDiagnosticsReporting.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/devSystems/devMonitoringAndReporting/reporting/DevDiagnosticsExport.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/devSystems/devMonitoringAndReporting/reporting/DevPerformanceCapture.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/devSystems/devMonitoringAndReporting/reporting/DevTimingReporting.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/devSystems/devMonitoringAndReporting/timing/DevTiming.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/devSystems/devMonitoringAndReporting/timing/DevGpuTiming.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/devSystems/devMonitoringAndReporting/timing/DevTimingTypes.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/devSystems/devMonitoringAndReporting/timing/DevTimingZone.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/devSystems/devTooling/DevTooling.hpp>
	)
	if(WIN32)
		target_link_libraries(flowui PRIVATE Psapi)
	endif()
endif()

if(FLOWUI_FSELI)
    target_sources(flowui
        PUBLIC
            $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/FSEL.hpp>
            $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/FSEL/Theme.hpp>
            $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/FSEL/Box.hpp>
            $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/FSEL/Button.hpp>
            $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/FSEL/Checkbox.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/FSEL/ComboBox.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/FSEL/DragValue.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/FSEL/Label.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/FSEL/NumberInput.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/FSEL/Numeric.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/FSEL/PopupSurface.hpp>
            $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/FSEL/ProgressBar.hpp>
            $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/FSEL/internal/BoundedValueMath.hpp>
            $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/FSEL/internal/PointerInteraction.hpp>
            $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/FSEL/internal/BooleanControlInteraction.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/FSEL/internal/DragValueMath.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/FSEL/internal/NumericControl.hpp>
            $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/FSEL/internal/SelectableSurfaceBehavior.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/FSEL/internal/NumericText.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/FSEL/internal/ScrollIndicatorMath.hpp>
            $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/FSEL/RadioChoice.hpp>
            $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/FSEL/SelectableSurface.hpp>
            $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/FSEL/SelectableSurfaceStyle.hpp>
            $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/FSEL/Slider.hpp>
            $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/FSEL/internal/SliderMath.hpp>
            $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/FSEL/Spacer.hpp>
            $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/FSEL/SplitterHandle.hpp>
            $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/FSEL/Switch.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/FSEL/StandardIcons.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/FSEL/TextArea.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/FSEL/TextInput.hpp>
			$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/FSEL/internal/TextFieldCommon.hpp>
    )
endif()

if(FLOWUI_ICON_MANAGER)
    target_sources(flowui PRIVATE src/FlowUi/Public/Core/Service/managers/IconManager.cpp src/FlowUi/Private/Core/Service/managers/icons/IconCacheController.cpp src/FlowUi/Public/Core/Service/defaults/FselIcons.cpp)
endif()

target_include_directories(flowui
    PUBLIC
        $<BUILD_INTERFACE:${FLOWUI_GENERATED_INCLUDE_DIR}>
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
        $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>
)

target_include_directories(flowui
    SYSTEM PUBLIC
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/external>
        $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}/external>
)

set(FLOWUI_RENDERER_COMPANION_TARGETS)
if(FLOWUI_CONFIG_RENDERER_VULKAN)
    target_link_libraries(flowui PRIVATE Vulkan::Vulkan)
    add_library(flowui_vulkan_interop INTERFACE)
    add_library(FlowUi::VulkanInterop ALIAS flowui_vulkan_interop)
    set_target_properties(flowui_vulkan_interop PROPERTIES EXPORT_NAME VulkanInterop)
    target_link_libraries(flowui_vulkan_interop INTERFACE FlowUi::FlowUi Vulkan::Vulkan)
    list(APPEND FLOWUI_RENDERER_COMPANION_TARGETS flowui_vulkan_interop)
endif()
# Adapter targets also supply the include paths and definitions for selected
# headers. Keep the stock GLFW implementation private.
if(FLOWUI_CONFIG_PROVIDER_PLATFORM_CUSTOM)
    target_link_libraries(flowui PUBLIC ${FLOWUI_PROVIDER_PLATFORM_TARGETS})
else()
    target_link_libraries(flowui PRIVATE ${FLOWUI_PROVIDER_PLATFORM_TARGETS})
endif()
foreach(_flowui_domain IN ITEMS EXECUTION RENDERER TRANSLATORS STORAGE TEXT_LAYOUT FONT_MSDF ICON_RASTER)
    target_link_libraries(flowui PUBLIC ${FLOWUI_PROVIDER_${_flowui_domain}_TARGETS})
endforeach()
if(FLOWUI_BUILD_FONT_BAKER)
    target_link_libraries(flowui_font_baker PRIVATE ${FLOWUI_PROVIDER_FONT_MSDF_TARGETS})
endif()
target_link_libraries(flowui PRIVATE flowui_text_provider flowui_font_cpu flowui_image_decode)
if(FLOWUI_ICON_MANAGER)
    target_link_libraries(flowui PRIVATE flowui_icon_provider)
endif()

target_compile_definitions(flowui PRIVATE
        FLOWUI_RESOURCE_BUILD_DIRECTORY="${FLOWUI_RESOURCE_DIRECTORY}"
        FLOWUI_RESOURCE_SUBDIRECTORY="${FLOWUI_RESOURCE_SUBDIRECTORY}"
        FLOWUI_INTERNAL_VIEWPORT_MANAGER=1
)

target_compile_features(flowui PUBLIC cxx_std_23)

if(FLOWUI_AGENTIC_WORKFLOW)
    include(cmake/FlowUiAgentic.cmake)
endif()

include(cmake/FlowUiBaking.cmake)
_flowui_configure_baking(flowui)

if(FLOWUI_BUILD_TESTS)
    enable_testing()
    add_test(NAME flowui.cmake.settings
        COMMAND "${CMAKE_COMMAND}" -P "${CMAKE_CURRENT_SOURCE_DIR}/tests/CMake/Settings.cmake")
    add_test(NAME flowui.cmake.reference
        COMMAND "${CMAKE_COMMAND}" -Dcheck=ON -P "${CMAKE_CURRENT_SOURCE_DIR}/cmake/FlowUiSettingsReference.cmake")
    if(NOT CMAKE_CROSSCOMPILING AND FLOWUI_CONFIG_RENDERER_VULKAN AND NOT FLOWUI_CONFIG_PROVIDER_PLATFORM_CUSTOM)
        add_test(NAME flowui.cmake.embedded
            COMMAND "${CMAKE_COMMAND}" "-Dcompiler=${CMAKE_CXX_COMPILER}" "-Dgenerator=${CMAKE_GENERATOR}"
                -P "${CMAKE_CURRENT_SOURCE_DIR}/tests/CMake/Embedded.cmake")
    endif()
    add_subdirectory(tests/RuntimeVerification)
endif()

if(FLOWUI_INSTALL)
    include(CMakePackageConfigHelpers)

    if(NOT FLOWUI_CONFIG_PROVIDER_FONT_MSDF_CUSTOM)
        install(DIRECTORY "${_flowui_artery_dir}/"
            DESTINATION "${CMAKE_INSTALL_INCLUDEDIR}/external/artery-font-format"
            REGEX "/\\.git$" EXCLUDE
            REGEX "/\\.gitmodules$" EXCLUDE
            PATTERN "example.arfont" EXCLUDE
        )
    endif()
    get_property(FLOWUI_CONTENT_PROVIDER_MODULES GLOBAL PROPERTY FLOWUI_CONTENT_PROVIDER_MODULES)
    install(TARGETS flowui ${_flowui_font_dependencies} ${FLOWUI_CONTENT_PROVIDER_MODULES} ${FLOWUI_RENDERER_COMPANION_TARGETS}
        EXPORT FlowUiTargets
        ${_flowui_provider_header_install}
        ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR}
        LIBRARY DESTINATION ${CMAKE_INSTALL_LIBDIR}
        RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR}
        INCLUDES DESTINATION ${CMAKE_INSTALL_INCLUDEDIR}
    )

    if(FLOWUI_OPTIONAL_FONT_BAKING_EXPORT)
        install(TARGETS flowui_font_baking EXPORT FlowUiFontBakingTargets
            ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR})
        install(EXPORT FlowUiFontBakingTargets FILE FlowUiFontBakingTargets.cmake
            NAMESPACE FlowUi:: DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/FlowUi)
    endif()

    if(FLOWUI_BUILD_FONT_BAKER)
        install(TARGETS flowui_font_baker
            RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR}
        )
    endif()

    if(FLOWUI_BAKED_CHANGES)
        if(NOT CMAKE_CROSSCOMPILING)
            install(TARGETS flowui-dev-generate RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
        endif()
        install(FILES "${FLOWUI_BAKED_GENERATED_HPP}" DESTINATION "${CMAKE_INSTALL_INCLUDEDIR}/FlowUi/Private/Core/BootStrap/baking")
    endif()

    install(FILES include/FlowUi.hpp include/FSEL.hpp DESTINATION ${CMAKE_INSTALL_INCLUDEDIR})
    foreach(flowui_header IN LISTS FLOWUI_PUBLIC_HEADERS FLOWUI_PRIVATE_SUPPORT_HEADERS)
        get_filename_component(flowui_header_directory "${flowui_header}" DIRECTORY)
        install(FILES "${CMAKE_CURRENT_SOURCE_DIR}/include/${flowui_header}"
            DESTINATION "${CMAKE_INSTALL_INCLUDEDIR}/${flowui_header_directory}")
    endforeach()
    install(DIRECTORY include/FSEL include/devSystems DESTINATION ${CMAKE_INSTALL_INCLUDEDIR})
    _flowui_install_resource_pack()
    install(FILES cmake/FlowUiStagePack.cmake DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/FlowUi)
    install(FILES cmake/FlowUiResources.cmake cmake/FlowUiCopyResources.cmake cmake/FlowUiCopyRuntime.cmake DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/FlowUi)
    install(FILES external/clay.h DESTINATION ${CMAKE_INSTALL_INCLUDEDIR}/external)
    install(FILES
        "${FLOWUI_GENERATED_INCLUDE_DIR}/FlowUi/Public/Core/BootStrap/configuration/BuildConfig.hpp"
        DESTINATION "${CMAKE_INSTALL_INCLUDEDIR}/FlowUi/Public/Core/BootStrap/configuration"
    )

    install(EXPORT FlowUiTargets
        FILE FlowUiTargets.cmake
        NAMESPACE FlowUi::
        DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/FlowUi
    )

    configure_package_config_file(
        ${CMAKE_CURRENT_SOURCE_DIR}/cmake/FlowUiConfig.cmake.in
        ${CMAKE_CURRENT_BINARY_DIR}/FlowUiConfig.cmake
        INSTALL_DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/FlowUi
        PATH_VARS FLOWUI_INSTALL_RESOURCE_DIRECTORY
    )

    write_basic_package_version_file(
        ${CMAKE_CURRENT_BINARY_DIR}/FlowUiConfigVersion.cmake
        VERSION ${PROJECT_VERSION}
        COMPATIBILITY SameMajorVersion
    )

    install(FILES
        ${CMAKE_CURRENT_BINARY_DIR}/FlowUiConfig.cmake
        ${CMAKE_CURRENT_BINARY_DIR}/FlowUiConfigVersion.cmake
        DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/FlowUi
    )
endif()

# Bundled shared objects remain loadable after the installed prefix is relocated.
if(UNIX AND BUILD_SHARED_LIBS)
    if(APPLE)
        set(flowui_relative_library_origin "@loader_path")
    else()
        set(flowui_relative_library_origin "$ORIGIN")
    endif()
    foreach(runtime_target flowui plutosvg plutovg msdf-atlas-gen msdfgen-core msdfgen-ext)
        if(TARGET ${runtime_target})
            get_target_property(runtime_imported ${runtime_target} IMPORTED)
            get_target_property(runtime_source ${runtime_target} SOURCE_DIR)
            cmake_path(IS_PREFIX CMAKE_CURRENT_SOURCE_DIR "${runtime_source}" NORMALIZE owned)
            if(owned AND NOT runtime_imported)
                set_property(TARGET ${runtime_target} APPEND PROPERTY INSTALL_RPATH "${flowui_relative_library_origin}")
            endif()
        endif()
    endforeach()
    if(TARGET flowui_font_baker)
        file(RELATIVE_PATH flowui_tool_library_path "/${CMAKE_INSTALL_BINDIR}" "/${CMAKE_INSTALL_LIBDIR}")
        set_property(TARGET flowui_font_baker APPEND PROPERTY INSTALL_RPATH "${flowui_relative_library_origin}/${flowui_tool_library_path}")
    endif()
endif()
