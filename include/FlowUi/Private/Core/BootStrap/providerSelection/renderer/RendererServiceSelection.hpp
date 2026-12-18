#pragma once

#include "FlowUi/Private/Contracts/renderer/RendererConcept.hpp"
#include "FlowUi/Private/Core/BootStrap/providerSelection/renderer/RendererPlatformBridgeSelection.hpp"
#include "FlowUi/Private/Contracts/renderer/RendererServiceRuntimeConcept.hpp"
#include "FlowUi/Private/Contracts/renderer/RendererServiceWorkConcept.hpp"
#include "FlowUi/Private/Core/BootStrap/providerSelection/renderer/RendererTypesSelection.hpp"
#include "FlowUi/Private/Core/BootStrap/providerSelection/storage/StorageSystemSelection.hpp"

#if FLOWUI_CONFIG_PROVIDER_RENDERER_CUSTOM
#include FLOWUI_CONFIG_PROVIDER_RENDERER_SERVICE_HEADER
#else
#include "FlowUi/Private/Providers/renderer/vulkan/vulkanService/VulkanRendererService.hpp"
#endif

#include "FlowUi/Private/Core/BootStrap/providerSelection/renderer/RendererNativeFwd.hpp"
#include "FlowUi/Private/Core/BootStrap/providerSelection/renderer/RendererViewportSelection.hpp"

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

/** Operation bits in the renderer ABI policy word for this contract revision. */
template <class Manifest>
[[nodiscard]] consteval std::uint32_t rendererOperationPolicy() noexcept {
	return (std::uint32_t{Manifest::mayDeferInitializationCancel} << 0u) |
		   (std::uint32_t{Manifest::mayDeferWindowAttach} << 1u) |
		   (std::uint32_t{Manifest::mayDeferSharedResources} << 2u) |
		   (std::uint32_t{Manifest::mayDeferWindowCreation} << 3u) |
		   (std::uint32_t{Manifest::mayDeferViewportInitialization} << 4u) |
		   (std::uint32_t{Manifest::mayDeferWindowCancel} << 5u) |
		   (std::uint32_t{Manifest::usesStartupUploadTickets} << 6u) |
		   (std::uint32_t{Manifest::mayDeferFrameStart} << 7u) |
		   (std::uint32_t{Manifest::mayDeferWindowDrain} << 8u) |
		   (std::uint32_t{Manifest::mayDeferTerminalRelease} << 9u) |
		   (std::uint32_t{Manifest::initializationModel == RendererInitializationModel::Deferred}
			<< 10u);
}
static_assert(rendererOperationPolicy<ActiveRendererManifest>() == FLOWUI_CONFIG_PROVIDER_RENDERER_POLICY,
			  "Selected renderer operation policy disagrees with its CMake registration.");

} // namespace FlowUi::detail::renderer
