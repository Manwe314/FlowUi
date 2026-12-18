# The library config header and exported target facts must describe the
# combination selected for this executable, including any cache overrides.
set(configHeader "${CMAKE_CURRENT_BINARY_DIR}/flowui-build/include/FlowUi/Public/Core/BootStrap/configuration/BuildConfig.hpp")
file(SHA256 "${configHeader}" configHash)
file(READ "${configHeader}" headerText)
get_target_property(linkage FlowUi::FlowUi TYPE)
get_target_property(abiId FlowUi::FlowUi FLOWUI_CONFIG_ABI_ID)
if(NOT abiId MATCHES "^[0-9a-f]+$" OR NOT headerText MATCHES "#define FLOWUI_CONFIG_ABI_ID 0x${abiId}ull")
    message(FATAL_ERROR "Missing or inconsistent FlowUi ABI identity")
endif()

set(features "{}")
foreach(fact IN ITEMS BROWSER DEV_MODE FSELI ICON_MANAGER BAKED_CHANGES RUNTIME_FONT_BAKING
        VIEWPORT_INTEROP DEV_CAPTURE_CLAY AGENTIC_WORKFLOW DEV_TIMING_LEVEL DEV_ERROR_LEVEL
        DEV_MEMORY_LEVEL RENDERER_VULKAN PROVIDER_RENDERER_CUSTOM PROVIDER_PLATFORM_CUSTOM)
    get_target_property(value FlowUi::FlowUi FLOWUI_CONFIG_${fact})
    if(NOT value MATCHES "^[0-9]+$" OR
       NOT headerText MATCHES "#define FLOWUI_CONFIG_${fact} ${value}[\r\n]")
        message(FATAL_ERROR "Inconsistent FlowUi target and header for ${fact}")
    endif()
    string(JSON features SET "${features}" "${fact}" "${value}")
    set(actual_${fact} "${value}")
endforeach()
function(bench_expect_feature key expected)
    if((expected AND NOT actual_${key}) OR (NOT expected AND actual_${key}))
        message(FATAL_ERROR "FlowUi ${key} conflicts with profile ${BENCH_PROFILE_NAME}")
    endif()
endfunction()
bench_expect_feature(DEV_MODE ${benchProfile})
bench_expect_feature(AGENTIC_WORKFLOW ${benchProfile})
bench_expect_feature(DEV_CAPTURE_CLAY ${benchClay})
bench_expect_feature(BROWSER ${benchBrowser})
if(benchRecording OR benchMicro OR benchBrowser)
    set(benchVulkan OFF)
else()
    set(benchVulkan ON)
endif()
if(benchRecording OR benchMicro)
    bench_expect_feature(PROVIDER_RENDERER_CUSTOM ON)
    bench_expect_feature(PROVIDER_PLATFORM_CUSTOM ON)
elseif(benchVulkan)
    bench_expect_feature(PROVIDER_RENDERER_CUSTOM OFF)
    bench_expect_feature(PROVIDER_PLATFORM_CUSTOM OFF)
endif()
bench_expect_feature(RENDERER_VULKAN ${benchVulkan})
bench_expect_feature(VIEWPORT_INTEROP ${benchVulkan})
bench_expect_feature(FSELI ${benchFsel})
bench_expect_feature(ICON_MANAGER ${benchIcons})
bench_expect_feature(RUNTIME_FONT_BAKING ${benchRuntimeBaking})
if(NOT actual_DEV_TIMING_LEVEL EQUAL benchTiming OR NOT actual_DEV_ERROR_LEVEL EQUAL 2
   OR NOT actual_DEV_MEMORY_LEVEL EQUAL 2)
    message(FATAL_ERROR "Resolved renderer or timing settings conflict with ${BENCH_PROFILE_NAME}")
endif()

set(sourceHashes "{}")
if(benchMicro)
    set(workloadFiles Workloads/Utf8.hpp Workloads/Operations.hpp)
else()
    set(workloadFiles Workloads/Tiles.hpp Workloads/Tiles.cpp Workloads/Scene.hpp Workloads/Scene.cpp Workloads/PixelExtent.hpp)
endif()
foreach(filename IN LISTS workloadFiles)
    set(source "${CMAKE_CURRENT_SOURCE_DIR}/${filename}")
    get_filename_component(name "${source}" NAME)
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${source}")
    file(SHA256 "${source}" sourceHash)
    string(JSON sourceHashes SET "${sourceHashes}" "${name}" "\"${sourceHash}\"")
endforeach()

# Publish the final record only after linking. A reconfigure alone must never
# associate the hashes of today's source with yesterday's executable.
set(commandsFile "${CMAKE_CURRENT_BINARY_DIR}/build-commands.txt")
set(factsFile "${CMAKE_CURRENT_BINARY_DIR}/generated/build-facts.json")
set(recordFile "${CMAKE_CURRENT_BINARY_DIR}/bin/${benchTarget}-build.json")
set(commandsScript "${CMAKE_CURRENT_LIST_DIR}/RecordCommands.cmake")
get_filename_component(flowSource "${BENCH_FLOWUI_SOURCE}" ABSOLUTE)
file(GENERATE OUTPUT "${factsFile}"
    CONTENT "{
  \"schemaVersion\": 1,
  \"runner\": \"$<TARGET_FILE:${benchTarget}>\",
  \"flowUiSource\": \"${flowSource}\",
  \"profile\": \"${BENCH_PROFILE_NAME}\",
  \"host\": \"${BENCH_HOST}\",
  \"buildType\": \"$<CONFIG>\",
  \"generator\": \"${CMAKE_GENERATOR}\",
  \"compiler\": \"${CMAKE_CXX_COMPILER_ID}\",
  \"compilerVersion\": \"${CMAKE_CXX_COMPILER_VERSION}\",
  \"compilerPath\": \"${CMAKE_CXX_COMPILER}\",
  \"profilesSha256\": \"${profilesHash}\",
  \"configSha256\": \"${configHash}\",
  \"linkage\": \"${linkage}\",
  \"compileDatabase\": \"${CMAKE_CURRENT_BINARY_DIR}/compile_commands.json\",
  \"commands\": \"${commandsFile}\",
  \"abiId\": \"${abiId}\",
  \"workloadSourceHashes\": ${sourceHashes},
  \"features\": ${features}
}\n")
set_property(TARGET ${benchTarget} APPEND PROPERTY LINK_DEPENDS "${factsFile}" "${commandsScript}")
add_custom_command(TARGET ${benchTarget} POST_BUILD
    COMMAND "${CMAKE_COMMAND}" "-Dninja=${CMAKE_MAKE_PROGRAM}" "-Dtarget=${benchTarget}"
        "-Doutput=${commandsFile}" "-Dmetadata=${factsFile}" "-Drecord=${recordFile}"
        -P "${commandsScript}"
    BYPRODUCTS "${commandsFile}" "${recordFile}" VERBATIM)
