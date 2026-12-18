cmake_minimum_required(VERSION 3.25)
include("${CMAKE_CURRENT_LIST_DIR}/../../../cmake/FlowUi.cmake")

# Resolve one standalone request in a fresh directory-property scope. This is
# the settings stage before provider targets or compiler probes are created.
set(PROJECT_IS_TOP_LEVEL ON)
set(CMAKE_INSTALL_DATADIR share)
set(CMAKE_INSTALL_BINDIR bin)
flowui_configure(${features})
flowui_configure_advanced(${advanced})
if(custom_font)
    flowui_configure_providers(FONT_MSDF HEADER DistinctFontMsdfProvider.hpp
        TYPE ::FlowUi::test::DistinctFontMsdfProvider)
endif()
if(custom_icon)
    flowui_configure_providers(ICON_RASTER HEADER DistinctIconRasterProvider.hpp
        TYPE ::FlowUi::test::DistinctIconRasterProvider)
endif()
_flowui_resolve()

foreach(key IN ITEMS BROWSER DEV_MODE FSELI ICON_MANAGER RUNTIME_FONT_BAKING BAKED_CHANGES
        VIEWPORT_INTEROP INSTALL BUILD_FONT_BAKER AGENTIC_WORKFLOW DEV_CAPTURE_CLAY BUILD_TESTS)
    message(STATUS "observed ${key}=${FLOWUI_${key}}")
endforeach()
message(STATUS "observed BUILD_SHARED_LIBS=${BUILD_SHARED_LIBS}")
foreach(domain IN ITEMS FONT_MSDF ICON_RASTER)
    message(STATUS "observed ${domain}=${FLOWUI_PROVIDER_${domain}_HEADER}|${FLOWUI_PROVIDER_${domain}_TYPE}")
endforeach()
