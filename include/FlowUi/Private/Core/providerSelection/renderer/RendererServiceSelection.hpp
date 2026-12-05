#pragma once

#include "FlowUi/Private/Contracts/renderer/RendererConcept.hpp"
#include "FlowUi/Private/Core/providerSelection/renderer/RendererPlatformBridgeSelection.hpp"
#include "FlowUi/Private/Contracts/renderer/RendererServiceRuntimeConcept.hpp"
#include "FlowUi/Private/Contracts/renderer/RendererServiceWorkConcept.hpp"
#include "FlowUi/Private/Core/providerSelection/renderer/RendererTypesSelection.hpp"
#include "FlowUi/Private/Core/providerSelection/storage/StorageSystemSelection.hpp"

#if defined(FLOWUI_CONFIG_RENDERER_SERVICE_HEADER)
#include FLOWUI_CONFIG_RENDERER_SERVICE_HEADER
#else
#include "FlowUi/Private/Providers/renderer/vulkan/vulkanService/VulkanRendererService.hpp"
#endif

#include "FlowUi/Private/Core/providerSelection/renderer/RendererNativeFwd.hpp"
#include "FlowUi/Private/Core/providerSelection/renderer/RendererViewportSelection.hpp"

namespace FlowUi::detail::renderer {

using ActiveRendererService = typename ActiveRendererManifest::Service;
static_assert(RendererDomainOwnerConcept<ActiveRendererService, storage::ActiveStorageSystem>,
			  "Selected renderer must own the selected graphics domain and storage attachment.");
static_assert(std::same_as<ActiveRendererService::GraphicsTypes, ActiveGraphicsTypes>);
static_assert(std::same_as<ActiveRendererService::ResourceOps, ActiveResourceOps>);
static_assert(std::same_as<ActiveRendererManifest::ViewportController, ActiveViewportController>,
			  "H04 selected viewport controller family");
static_assert(std::same_as<ActiveRendererManifest::DeviceContext, ActiveDeviceContext>,
			  "H04 selected device context family");
static_assert(std::same_as<ActiveRendererManifest::CommandBuffer, ActiveCommandBuffer>,
			  "H04 selected command buffer family");
static_assert(std::same_as<ActiveRendererManifest::ViewportTypes::Encoder, ActiveUiEncoder>,
			  "H04 selected viewport encoder family");
static_assert(std::same_as<ActiveRendererService::UiEncoder, ActiveUiEncoder>,
			  "H04 selected viewport encoder family");
static_assert(
	RendererViewportTypesConcept<ActiveRendererManifest::ViewportTypes, ActiveGraphicsTypes>,
	"Selected viewport values must describe the shared planner's consumed fields.");
static_assert(
	RendererViewportConcept<ActiveRendererService, storage::ActiveStorageSystem>,
	"Selected renderer must implement viewport lifecycle and shared controller integration.");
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
