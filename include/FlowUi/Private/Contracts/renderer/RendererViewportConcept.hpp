#pragma once

#include "FlowUi/Private/Contracts/application/StepResult.hpp"
#include "FlowUi/Private/Contracts/storage/StorageTypes.hpp"
#include "FlowUi/Public/Core/BootStrap/configuration/BuildConfig.hpp"
#include "FlowUi/Public/Contracts/renderer/ViewportTypes.hpp"
#include "FlowUi/Public/Core/Service/errorManagement/ErrorPolicy.hpp"
#include "FlowUi/Public/Core/Service/identificationTypes/WindowId.hpp"

#include <concepts>
#include <functional>
#include <memory>
#include <type_traits>
#include <utility>

namespace FlowUi {
class ViewPortManager;
} // namespace FlowUi
namespace FlowUi::detail::storage {
class StorageBinding;
}
namespace FlowUi::detail::manager_storage {
class ViewportRegistry;
struct ViewportRecord;
} // namespace FlowUi::detail::manager_storage
namespace FlowUi::devSystems {
class MemorySampleSink;
}
namespace FlowUi::detail::renderer {

inline constexpr uint32_t rendererViewportContractRevision = 5;
inline constexpr uint32_t nativeViewportContractRevision = 2;

/** Neutral target properties negotiated before native allocation. */
struct ViewportOutputConfiguration {
	storage::PixelFormat format = storage::PixelFormat::Rgba8Srgb;
	storage::ImageUsage extraUsage = storage::ImageUsage::None;
	bool native = false;
	PixelExtent maximumExtent{};
};

/** Semantic common vocabulary and concrete target limits supported by this device. */
struct RendererViewportCapabilities {
	PixelExtent maximumExtent{};
	uint32_t contractRevision = rendererViewportContractRevision;
	bool rectangles = false;
	bool sampledImages = false;
	bool positionedGlyphs = false;
	bool axisAlignedTransforms = false;
	bool rectangularClips = false;
	bool nativeViewports = false;
};

/** Complete selected viewport execution role on the owning renderer facade. */
template <typename Renderer, typename Storage>
concept RendererViewportConcept =
	requires {
		typename Renderer::Manifest::ViewportController;
		typename Renderer::Manifest::DeviceContext;
		typename Renderer::Manifest::ViewportTypes;
		sizeof(typename Renderer::Manifest::ViewportController);
	} &&
	std::derived_from<typename Renderer::Manifest::ViewportController,
					  manager_storage::ViewportRegistry> &&
	std::is_constructible_v<typename Renderer::Manifest::ViewportController, Storage&,
							typename Renderer::Manifest::DeviceContext&, WindowId, uint32_t> &&
	std::is_nothrow_destructible_v<typename Renderer::Manifest::ViewportController> &&
	std::same_as<typename Renderer::DeviceContext, typename Renderer::Manifest::DeviceContext> &&
	std::same_as<typename Renderer::UiEncoder,
				 typename Renderer::Manifest::ViewportTypes::Encoder> &&
	requires(Renderer& renderer, const Renderer& observer, typename Renderer::WindowState& window,
			 ViewPortManager& viewports, const ViewPortCreateInfo& configuration,
			 PixelExtent extent, const storage::FrameToken& frame,
			 const typename Renderer::ViewportRecordingContext& recording, uint64_t frameEpoch,
			 storage::StorageBinding& binding, WindowId windowId, uint32_t frameCount,
			 uint32_t frameSlot, MissingVisualPolicy missingPolicy) {
		{ observer.viewportCapabilities() } noexcept -> std::same_as<RendererViewportCapabilities>;
		{ observer.validateViewport(configuration, extent) } noexcept -> std::same_as<Status>;

		{
			renderer.prepareCommonViewport(window, viewports, frame)
		} noexcept -> std::same_as<Status>;
		{ renderer.encodeCommonViewport(viewports, frame) } noexcept -> std::same_as<Status>;
		{ renderer.recordViewport(viewports, recording) } noexcept -> std::same_as<Status>;
		{ renderer.cancelViewport(viewports, frameEpoch) } noexcept -> std::same_as<void>;
		{
			renderer.initializeViewportManager(viewports, binding, windowId, frameCount,
											   missingPolicy)
		} noexcept -> std::same_as<StepResult<Renderer::Manifest::mayDeferViewportInitialization>>;
		{ renderer.beginViewportFrame(viewports, frameSlot) } noexcept -> std::same_as<Status>;
		{ renderer.destroyViewportManager(viewports) } noexcept -> std::same_as<Status>;
	} &&
	requires(typename Renderer::Manifest::ViewportController& controller,
			 const typename Renderer::Manifest::ViewportController& observed,
			 typename Renderer::Manifest::ViewportTypes::TargetGeneration&& targets,
			 manager_storage::ViewportRecord& record, const storage::FrameToken& frame,
				 uint32_t width, uint32_t height,
			 storage::PixelFormat format, storage::ImageUsage extraUsage) {
		{
			controller.buildTargets(width, height, format, extraUsage)
		} -> std::same_as<typename Renderer::Manifest::ViewportTypes::TargetGeneration>;
		{ controller.discardUnpublished(std::move(targets)) } noexcept -> std::same_as<void>;
		{ controller.reserveRetirement() } -> std::same_as<void>;
		{ controller.retireTargets(std::move(targets)) } -> std::same_as<void>;
		{ controller.collectRetired() } -> std::same_as<void>;
		{ controller.destroyEncoder(record) } -> std::same_as<void>;
		{ controller.prepareTargetCommands(record, frame) } -> std::same_as<void>;
		{ controller.encodeCommon(record, frame) } -> std::same_as<void>;
	}
#if FLOWUI_CONFIG_DEV_MODE
	&&
	requires(typename Renderer::Manifest::ViewportController& controller,
			 const typename Renderer::Manifest::ViewportController& observed,
			 typename Renderer::Manifest::ViewportTypes::DevCapture& capture, uint32_t width,
			 uint32_t height, storage::PixelFormat format) {
		{ observed.supports_dev_capture(format) } noexcept -> std::same_as<bool>;
		{
			controller.create_dev_capture(width, height, format)
		} -> std::same_as<typename Renderer::Manifest::ViewportTypes::DevCapture>;
		{ controller.retire_dev_capture(capture) } noexcept -> std::same_as<bool>;
		{ controller.discard_dev_capture(capture) } noexcept -> std::same_as<void>;
		{ controller.collect_dev_captures() } noexcept -> std::same_as<void>;
	}
#if FLOWUI_CONFIG_DEV_MEMORY_LEVEL >= 2
	&&
	requires(const typename Renderer::Manifest::ViewportTypes::Encoder& encoder,
			 devSystems::MemorySampleSink& sink,
			 const typename Renderer::Manifest::ViewportTypes::PreparedFrame* prepared) {
		{ encoder.appendDevMemorySamples(sink, prepared) } noexcept -> std::same_as<void>;
	}
#endif
#endif
;

template <typename> inline constexpr bool isNativeResourcesResult = false;
template <typename Resources>
inline constexpr bool isNativeResourcesResult<Result<Resources>> = !std::is_void_v<Resources>;

/** Checked optional extension for a provider's own resource borrow and live availability. */
template <typename Api, typename Renderer>
concept NativeViewportApiConcept =
	std::same_as<typename Api::Renderer, Renderer> &&
	std::same_as<typename Api::GraphicsTypes, typename Renderer::GraphicsTypes> &&
	std::same_as<std::remove_cv_t<decltype(Api::contractRevision)>, uint32_t> &&
	(Api::contractRevision == nativeViewportContractRevision) &&
	requires(const Api& observer, const ViewPortManager& manager) {
		{ observer.getNativeResources(manager) } noexcept;
		requires isNativeResourcesResult<decltype(observer.getNativeResources(manager))>;
		{ observer.nativeViewportsAvailable() } noexcept -> std::same_as<bool>;
	};
} // namespace FlowUi::detail::renderer
