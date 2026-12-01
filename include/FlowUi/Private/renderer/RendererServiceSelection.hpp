#pragma once

#include "FlowUi/Private/renderer/RendererConcept.hpp"
#include "FlowUi/Private/renderer/RendererPlatformBridgeSelection.hpp"
#include "FlowUi/Private/renderer/RendererServiceRuntimeConcept.hpp"
#include "FlowUi/Private/renderer/RendererServiceWorkConcept.hpp"
#include "FlowUi/Private/renderer/RendererTypesSelection.hpp"
#include "FlowUi/Private/storageSystem/StorageSystemSelection.hpp"

#if defined(FLOWUI_CONFIG_RENDERER_SERVICE_HEADER)
#include FLOWUI_CONFIG_RENDERER_SERVICE_HEADER
#else
#include "FlowUi/Private/renderer/providers/vulkan/vulkanService/VulkanRendererService.hpp"
#endif

namespace FlowUi::detail::renderer {

using ActiveRendererService = typename ActiveRendererManifest::Service;
static_assert(RendererDomainOwnerConcept<ActiveRendererService, storage::ActiveStorageSystem>,
			  "Selected renderer must own the selected graphics domain and storage attachment.");
static_assert(std::same_as<ActiveRendererService::GraphicsTypes, ActiveGraphicsTypes>);
static_assert(std::same_as<ActiveRendererService::ResourceOps, ActiveResourceOps>);
static_assert(
	RendererSubmissionAuthorityConcept<ActiveRendererService>,
	"Selected renderer must account native work before publishing consumable presentation output.");
static_assert(RendererConcept<ActiveRendererService, platform::ActivePlatformProviderService,
							  storage::ActiveStorageSystem, ActiveRendererPlatformBridge>,
			  "Selected renderer, platform, storage, resource mechanics and viewport roles must "
			  "form one coherent package.");

static_assert(
	RendererServiceRuntimeConcept<ActiveRendererService, storage::ActiveStorageSystem>,
	"Selected renderer must implement the complete neutral window lifecycle and runtime surface.");

} // namespace FlowUi::detail::renderer
