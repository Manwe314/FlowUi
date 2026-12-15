#include "FlowUi/Private/Core/providerSelection/renderer/RendererServiceSelection.hpp"
#include "FlowUi/Private/Contracts/renderer/RendererViewportTypesConcept.hpp"

namespace renderer = FlowUi::detail::renderer;
using Service = renderer::ActiveRendererService;
using Storage = FlowUi::detail::storage::ActiveStorageSystem;

static_assert(renderer::rendererServiceContractRevision == 6u);
static_assert(renderer::rendererStorageBridgeContractRevision == 3u);
static_assert(renderer::RendererViewportTypesConcept<Service::Manifest::ViewportTypes,
													 Service::GraphicsTypes>);
static_assert(
	renderer::RendererStorageBridgeConcept<Service::ResourceOps, Service::GraphicsTypes, Service>);
static_assert(renderer::RendererViewportConcept<Service, Storage>);
static_assert(
	renderer::RendererConcept<Service, FlowUi::detail::platform::ActivePlatformProviderService,
							  Storage, renderer::ActiveRendererPlatformBridge>);
