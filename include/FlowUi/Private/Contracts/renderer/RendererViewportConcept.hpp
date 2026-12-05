#pragma once

#include "FlowUi/Private/Contracts/storage/StorageTypes.hpp"
#include "FlowUi/Public/Core/configuration/BuildConfig.hpp"
#include "FlowUi/Public/Contracts/renderer/ViewportTypes.hpp"
#include "FlowUi/Public/Core/errorManagement/ErrorPolicy.hpp"
#include "FlowUi/Public/Core/identificationTypes/WindowId.hpp"
#include "FlowUi/Public/Core/providerSelection/renderer/NativeViewportFwd.hpp"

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

inline constexpr uint32_t rendererViewportContractRevision = 2;
inline constexpr uint32_t nativeViewportContractRevision = 1;

/** Neutral target properties negotiated before native allocation. */
struct ViewportOutputConfiguration {
	storage::PixelFormat format = storage::PixelFormat::Rgba8Srgb;
	storage::ImageUsage extraUsage = storage::ImageUsage::None;
	bool native = false;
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
};
/** Native integration features of the selected live domain, independent of application callback
 * types. */
struct NativeViewportCapabilities {
	PixelExtent maximumExtent{};
	bool inPass = false;
	bool separatePass = false;
	bool registeredGroups = false;
	bool registeredRanges = false;
	bool borrowedReadOnlyImages = false;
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
		} noexcept -> std::same_as<Status>;
		{ renderer.beginViewportFrame(viewports, frameSlot) } noexcept -> std::same_as<Status>;
		{ renderer.destroyViewportManager(viewports) } noexcept -> std::same_as<Status>;
	} &&
	requires(typename Renderer::Manifest::ViewportController& controller,
			 const typename Renderer::Manifest::ViewportController& observed,
			 typename Renderer::Manifest::ViewportTypes::TargetGeneration&& targets,
			 manager_storage::ViewportRecord& record, const storage::FrameToken& frame,
			 const NativeViewportCreateInfo* nativeInfo, uint32_t width, uint32_t height,
			 storage::PixelFormat format, storage::ImageUsage extraUsage) {
		{
			observed.viewportConfiguration(nativeInfo)
		} noexcept -> std::same_as<Result<ViewportOutputConfiguration>>;
		{
			controller.buildTargets(width, height, format, extraUsage)
		} -> std::same_as<typename Renderer::Manifest::ViewportTypes::TargetGeneration>;
		{ controller.discardUnpublished(std::move(targets)) } noexcept -> std::same_as<void>;
		{ controller.reserveRetirement() } -> std::same_as<void>;
		{ controller.retireTargets(std::move(targets)) } -> std::same_as<void>;
		{ controller.collectRetired() } -> std::same_as<void>;
		{ controller.destroyEncoder(record) } -> std::same_as<void>;
		{ controller.prepareTargetCommands(record, frame) } -> std::same_as<void>;
		{ controller.prepareNativeInputs(record, frame) } -> std::same_as<void>;
		{ controller.encodeCommon(record, frame) } -> std::same_as<void>;
	}
#if FLOW_UI_DEV_MODE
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
#if FLOWUI_DEV_MEMORY_LEVEL >= 2
	&&
	requires(const typename Renderer::Manifest::ViewportTypes::Encoder& encoder,
			 devSystems::MemorySampleSink& sink,
			 const typename Renderer::Manifest::ViewportTypes::PreparedFrame* prepared) {
		{ encoder.appendDevMemorySamples(sink, prepared) } noexcept -> std::same_as<void>;
	}
#endif
#endif
#if FLOWUI_VIEWPORT_INTEROP
	&&
	requires(typename Renderer::Manifest::ViewportController& controller, uint64_t frameEpoch) {
		{ controller.commitNativeAccesses(frameEpoch) } noexcept -> std::same_as<void>;
		{ controller.cancelNativeAccesses(frameEpoch) } noexcept -> std::same_as<void>;
	}
#endif
;

/** Checked application native boundaries for selected extension contexts. */
template <typename Callback, typename Api>
concept NativeInPassCallbackConcept =
	requires(Callback& callback, const typename Api::InPassContext& context) {
		{ std::invoke(callback, context) } noexcept -> std::same_as<Status>;
	};
template <typename Callback, typename Api>
concept NativeSeparatePassCallbackConcept =
	requires(Callback& callback, typename Api::SeparatePassContext& context) {
		{
			std::invoke(callback, context)
		} noexcept -> std::same_as<Result<typename Api::PassResult>>;
	};
/** Advanced native preparation and complete use declaration with a mode-specific recording
 * operation. */
template <typename Producer, typename Api>
concept NativeViewportProducerConcept = requires(Producer& producer, const Producer& observer,
	typename Api::PreparationContext& preparation, typename Api::ReleaseReason reason) {
	{ producer.prepare(preparation) } noexcept -> std::same_as<Status>;
	{ observer.describeUses() } noexcept -> std::same_as<std::span<const typename Api::ResourceUse>>;
	{ observer.describeAccesses() } noexcept -> std::same_as<std::span<const typename Api::ResourceAccess>>;
	{ producer.release(reason) } noexcept -> std::same_as<void>;
} && (requires(Producer& producer, const typename Api::InPassContext& context) {
	{ producer.record(context) } noexcept -> std::same_as<Status>;
} || requires(Producer& producer, typename Api::SeparatePassContext& context) {
	{ producer.record(context) } noexcept -> std::same_as<Result<typename Api::PassResult>>;
});
/** Complete typed selected native extension, required only when native interop is enabled. */
template <typename Api, typename Renderer>
concept NativeViewportApiConcept =
	std::same_as<typename Api::Renderer, Renderer> &&
	std::same_as<typename Api::GraphicsTypes, typename Renderer::GraphicsTypes> &&
	std::same_as<std::remove_cv_t<decltype(Api::contractRevision)>, uint32_t> &&
	(Api::contractRevision == nativeViewportContractRevision) &&
	requires(Api& api, const Api& observer, ViewPortManager& manager, ResourceKey key,
			 const typename Api::CreateInfo& settings,
			 std::unique_ptr<typename Api::Producer> producer, const storage::FrameToken& frame,
			 typename Api::ReleaseReason reason) {
		{
			observer.nativeViewportCapabilities()
		} noexcept -> std::same_as<NativeViewportCapabilities>;
		{ observer.validateNativeViewport(settings) } noexcept -> std::same_as<Status>;
		{
			api.registerNativeProducer(manager, key, settings, std::move(producer))
		} noexcept -> std::same_as<Result<bool>>;
		{ api.prepareNativeViewport(manager, frame) } noexcept -> std::same_as<Status>;
		{ api.detachNativeViewport(manager, key, reason) } noexcept -> std::same_as<Result<bool>>;
	};
} // namespace FlowUi::detail::renderer
