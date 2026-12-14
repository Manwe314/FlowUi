#include "FlowUi/Private/Core/providerSelection/renderer/RendererServiceSelection.hpp"
#include "FlowUi/Private/Contracts/renderer/RendererViewportTypesConcept.hpp"
#include <type_traits>

namespace renderer = FlowUi::detail::renderer;
static_assert(
	renderer::RendererConcept<
		renderer::ActiveRendererService, FlowUi::detail::platform::ActivePlatformProviderService,
		FlowUi::detail::storage::ActiveStorageSystem, renderer::ActiveRendererPlatformBridge>);
static_assert(renderer::RendererManifestConcept<renderer::ActiveRendererManifest>);
static_assert(renderer::rendererServiceContractRevision == 5u);
static_assert(renderer::rendererStorageBridgeContractRevision == 2u);
static_assert(renderer::RendererStorageBridgeConcept<renderer::ActiveResourceOps,
													 renderer::ActiveGraphicsTypes,
													 renderer::ActiveRendererService>);
static_assert(renderer::RendererViewportTypesConcept<renderer::ActiveViewportTypes,
													 renderer::ActiveGraphicsTypes>);
static_assert(renderer::RendererViewportConcept<renderer::ActiveRendererService,
												FlowUi::detail::storage::ActiveStorageSystem>);
static_assert(!std::is_integral_v<renderer::ActiveGraphicsTypes::ImageViewView>);
