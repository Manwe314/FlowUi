#pragma once
#include "FlowUi/Private/Contracts/renderer/RendererContractTypes.hpp"
#include "FlowUi/Private/Contracts/renderer/RendererRuntimeTypes.hpp"
#include <concepts>
#include <cstdint>
#include <string_view>
#include <type_traits>
namespace FlowUi::detail::renderer {
/** Exact immutable package facts and owned startup options, including constant-expression checks.
 */
template <typename Manifest>
concept RendererManifestConcept = requires {
	typename Manifest::Service;
	typename Manifest::GraphicsTypes;
	typename Manifest::ResourceOps;
	typename Manifest::ViewportTypes;
	typename Manifest::ViewportController;
	typename Manifest::DeviceContext;
	typename Manifest::CommandBuffer;
	typename Manifest::Options;
	requires std::default_initializable<typename Manifest::Options>;
	requires std::copy_constructible<typename Manifest::Options>;
	requires std::same_as<decltype(Manifest::contractRevision), const uint32_t>;
	requires std::same_as<decltype(Manifest::packetRevision), const uint32_t>;
	requires std::same_as<decltype(Manifest::commonViewportRevision), const uint32_t>;
	requires std::same_as<decltype(Manifest::resourceOpsRevision), const uint32_t>;
	requires std::same_as<decltype(Manifest::storageBridgeRevision), const uint32_t>;
	requires std::same_as<decltype(Manifest::platformBridgeRevision), const uint32_t>;
	requires std::same_as<decltype(Manifest::requiredFeatures), const RendererFeature>;
	requires std::same_as<decltype(Manifest::supportedFeatures), const RendererFeature>;
	requires std::same_as<decltype(Manifest::providerIdentity), const std::string_view>;
	requires std::same_as<decltype(Manifest::visualRenderingAvailable), const bool>;
	requires std::same_as<decltype(Manifest::nativeViewportAvailable), const bool>;
	requires std::same_as<decltype(Manifest::initializationModel),
						  const RendererInitializationModel>;
	typename std::enable_if_t<Manifest::contractRevision == rendererServiceContractRevision>;
	typename std::enable_if_t<Manifest::packetRevision == render::renderPacketRevision>;
	typename std::enable_if_t<Manifest::commonViewportRevision == commonViewportContractRevision>;
	typename std::enable_if_t<Manifest::resourceOpsRevision == 1u>;
	typename std::enable_if_t<Manifest::storageBridgeRevision ==
							  rendererStorageBridgeContractRevision>;
	typename std::enable_if_t<Manifest::platformBridgeRevision == 1u>;
	typename std::enable_if_t<!Manifest::providerIdentity.empty()>;
	typename std::bool_constant<Manifest::visualRenderingAvailable>;
	typename std::bool_constant<Manifest::nativeViewportAvailable>;
	typename std::enable_if_t<supportsRendererFeatures(Manifest::requiredFeatures,
													   requiredRendererFeatures)>;
	typename std::enable_if_t<supportsRendererFeatures(Manifest::supportedFeatures,
													   Manifest::requiredFeatures)>;
	typename std::enable_if_t<supportsRendererFeatures(allRendererFeatures,
													   Manifest::supportedFeatures)>;
	typename std::enable_if_t<!Manifest::visualRenderingAvailable ||
							  supportsRendererFeatures(Manifest::supportedFeatures,
													   RendererFeature::Readback)>;
	typename std::enable_if_t<!Manifest::nativeViewportAvailable ||
							  supportsRendererFeatures(Manifest::supportedFeatures,
													   nativeViewportFeatures)>;
	typename std::enable_if_t<
		Manifest::initializationModel == RendererInitializationModel::Immediate ||
		Manifest::initializationModel == RendererInitializationModel::Deferred>;
};
} // namespace FlowUi::detail::renderer
