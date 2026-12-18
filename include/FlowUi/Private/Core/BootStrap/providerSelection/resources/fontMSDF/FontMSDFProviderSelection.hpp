#pragma once
#include "FlowUi/Private/Contracts/resources/fontMSDF/FontMSDFProvider.hpp"
#include "FlowUi/Public/Core/BootStrap/configuration/BuildConfig.hpp"
#if FLOWUI_CONFIG_PROVIDER_FONT_MSDF_CUSTOM
#include FLOWUI_CONFIG_PROVIDER_FONT_MSDF_HEADER
#else
#include "FlowUi/Private/Providers/resources/fontMSDF/msdfAtlas/MsdfAtlasFontProvider.hpp"
#endif
namespace FlowUi::detail::font {
#if FLOWUI_CONFIG_PROVIDER_FONT_MSDF_CUSTOM
using ActiveFontMSDFProvider = FLOWUI_CONFIG_PROVIDER_FONT_MSDF_TYPE;
#else
using ActiveFontMSDFProvider = MsdfAtlasFontProvider;
#endif
static_assert(FontMSDFProvider<ActiveFontMSDFProvider>,
			  "Selected font provider must satisfy FontMSDFProvider revision 1.");
#if FLOWUI_CONFIG_RUNTIME_FONT_BAKING
static_assert(ActiveFontMSDFProvider::supportsBaking,
			  "Runtime font baking requires a baking-capable FontMSDFProvider.");
#endif
} // namespace FlowUi::detail::font
