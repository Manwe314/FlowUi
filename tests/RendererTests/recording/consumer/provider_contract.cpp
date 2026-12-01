#include "FlowUi/Private/renderer/RendererServiceSelection.hpp"
#include <type_traits>

namespace renderer = FlowUi::detail::renderer;
static_assert(
	renderer::RendererConcept<
		renderer::ActiveRendererService, FlowUi::detail::platform::ActivePlatformProviderService,
		FlowUi::detail::storage::ActiveStorageSystem, renderer::ActiveRendererPlatformBridge>);
static_assert(renderer::RendererManifestConcept<renderer::ActiveRendererManifest>);
static_assert(!std::is_integral_v<renderer::ActiveGraphicsTypes::ImageViewView>);
