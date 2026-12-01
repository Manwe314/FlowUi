#pragma once

#include "FlowUi/Private/storageSystem/StorageTypes.hpp"
#include "FlowUi/Public/ViewportTypes.hpp"
#include "FlowUi/Public/identificationTypes/WindowId.hpp"

#include <concepts>

namespace FlowUi {
class ViewPortManager;
} // namespace FlowUi
namespace FlowUi::detail::renderer {

inline constexpr uint32_t rendererViewportContractRevision = 2;
inline constexpr uint32_t nativeViewportContractRevision = 1;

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
template <typename Renderer>
concept RendererViewportConcept =
	requires(Renderer& renderer, const Renderer& observer, typename Renderer::WindowState& window,
			 ViewPortManager& viewports, const ViewPortCreateInfo& configuration,
			 PixelExtent extent, const storage::FrameToken& frame,
			 const typename Renderer::ViewportRecordingContext& recording, uint64_t frameEpoch) {
		{ observer.viewportCapabilities() } noexcept -> std::same_as<RendererViewportCapabilities>;
		{ observer.validateViewport(configuration, extent) } noexcept -> std::same_as<Status>;

		{
			renderer.prepareCommonViewport(window, viewports, frame)
		} noexcept -> std::same_as<Status>;
		{ renderer.encodeCommonViewport(viewports, frame) } noexcept -> std::same_as<Status>;
		{ renderer.recordViewport(viewports, recording) } noexcept -> std::same_as<Status>;
		{ renderer.cancelViewport(viewports, frameEpoch) } noexcept -> std::same_as<void>;
	};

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
