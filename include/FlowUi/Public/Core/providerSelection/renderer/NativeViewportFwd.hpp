#pragma once

#include "FlowUi/Public/Core/configuration/BuildConfig.hpp"

#ifndef FLOWUI_VIEWPORT_INTEROP
#define FLOWUI_VIEWPORT_INTEROP FLOWUI_PUBLIC_VULKAN_INTEROP
#endif

#if defined(FLOWUI_CONFIG_CUSTOM_RENDERER) && FLOWUI_CONFIG_CUSTOM_RENDERER
#include FLOWUI_CONFIG_RENDERER_NATIVE_FORWARD_HEADER
#else
#include "FlowUi/Public/Providers/renderer/vulkan/ViewportFwd.hpp"
#endif
