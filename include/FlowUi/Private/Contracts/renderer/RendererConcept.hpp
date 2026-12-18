#pragma once

#include "FlowUi/Private/Contracts/application/StepResult.hpp"
#include "FlowUi/Private/Contracts/renderer/RendererDiagnosticConcept.hpp"
#include "FlowUi/Private/Contracts/renderer/RendererManifestConcept.hpp"
#include "FlowUi/Private/Contracts/renderer/RendererPlatformBridgeConcept.hpp"
#include "FlowUi/Private/Contracts/renderer/RendererServiceRuntimeConcept.hpp"
#include "FlowUi/Private/Contracts/renderer/RendererServiceWorkConcept.hpp"
#include "FlowUi/Private/Contracts/renderer/RendererStorageBridgeConcept.hpp"
#include "FlowUi/Private/Contracts/renderer/RendererViewportConcept.hpp"
#include "FlowUi/Private/Contracts/renderer/RendererViewportTypesConcept.hpp"
#include "FlowUi/Private/Contracts/storage/StorageSystemConcept.hpp"

#include <string_view>

namespace FlowUi {
struct AppConfig;
}

namespace FlowUi::detail::renderer {

/** Runtime and Work share the same facade, roots, and submission authority. */
template <typename Renderer, typename Storage>
concept RendererServiceConcept =
	RendererServiceRuntimeConcept<Renderer, Storage> && RendererServiceWorkConcept<Renderer>;

/** A provider may opt in to a checked native extension within the selected package. */
template <typename Renderer>
concept RendererNativeExtensionConcept =
#if FLOWUI_CONFIG_VIEWPORT_INTEROP
	(!Renderer::Manifest::nativeViewportAvailable) ||
	(requires { typename Renderer::NativeViewportApi; } &&
	 NativeViewportApiConcept<typename Renderer::NativeViewportApi, Renderer>);
#else
	true;
#endif

/** Exact complete selected role package; native correctness additionally requires conformance
 * tests. */
template <typename Renderer, typename Platform, typename Storage, typename Bridge>
concept RendererConcept =
	RendererManifestConcept<typename Renderer::Manifest> &&
	std::same_as<Renderer, typename Renderer::Manifest::Service> &&
	RendererDiagnosticConcept<Renderer> && RendererServiceConcept<Renderer, Storage> &&
	RendererViewportTypesConcept<typename Renderer::Manifest::ViewportTypes,
								 typename Renderer::GraphicsTypes> &&
	RendererViewportConcept<Renderer, Storage> && RendererNativeExtensionConcept<Renderer> &&
	storage::StorageSystemConcept<Storage> &&
	RendererPlatformBridgeConcept<Bridge, typename Renderer::Manifest, Platform> &&
	RendererStorageBridgeConcept<typename Renderer::ResourceOps, typename Renderer::GraphicsTypes,
								 Renderer> &&
	std::same_as<typename Renderer::ResourceOps, typename Renderer::Manifest::ResourceOps> &&
	std::same_as<typename Renderer::GraphicsTypes, typename Renderer::Manifest::GraphicsTypes> &&
	requires(Renderer& renderer, Bridge& bridge, Platform& platform,
			 const typename Platform::PresentationTarget& target,
			 typename Renderer::WindowState& window, const AppConfig& configuration) {
		{
			renderer.initializeDomain(bridge, platform, target, window, configuration)
		} noexcept -> std::same_as<Result<DomainInitializationState>>;
		{
			renderer.attachWindow(bridge, platform, target, window)
		} noexcept -> std::same_as<StepResult<Renderer::Manifest::mayDeferWindowAttach>>;
	};

} // namespace FlowUi::detail::renderer
