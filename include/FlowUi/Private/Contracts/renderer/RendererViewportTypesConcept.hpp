#pragma once

#include "FlowUi/Private/Contracts/storage/StorageTypes.hpp"
#include "FlowUi/Public/Core/BootStrap/configuration/BuildConfig.hpp"
#include "FlowUi/Public/Core/Service/identificationTypes/TextureHandle.hpp"

#include <concepts>
#include <cstdint>
#include <type_traits>
#include <utility>
#include <vector>

namespace FlowUi::detail::renderer {

/** Shared planner values and fields; native command and encoder data remain provider-owned. */
template <typename ViewportTypes, typename GraphicsTypes>
concept RendererViewportTypesConcept =
	requires {
		typename ViewportTypes::ImageResource;
		typename ViewportTypes::FrameCommands;
		typename ViewportTypes::TargetGeneration;
		typename ViewportTypes::PreparedFrame;
		typename ViewportTypes::Encoder;
		typename GraphicsTypes::ImageAccessState;
		sizeof(typename ViewportTypes::ImageResource);
		sizeof(typename ViewportTypes::FrameCommands);
		sizeof(typename ViewportTypes::TargetGeneration);
		sizeof(typename ViewportTypes::PreparedFrame);
		sizeof(typename ViewportTypes::Encoder);
	} && std::is_nothrow_default_constructible_v<typename ViewportTypes::ImageResource> &&
	std::is_nothrow_move_constructible_v<typename ViewportTypes::ImageResource> &&
	std::is_nothrow_move_assignable_v<typename ViewportTypes::ImageResource> &&
	std::is_nothrow_destructible_v<typename ViewportTypes::ImageResource> &&
	std::is_nothrow_default_constructible_v<typename ViewportTypes::FrameCommands> &&
	std::is_nothrow_move_constructible_v<typename ViewportTypes::FrameCommands> &&
	std::is_nothrow_move_assignable_v<typename ViewportTypes::FrameCommands> &&
	std::is_nothrow_destructible_v<typename ViewportTypes::FrameCommands> &&
	std::is_nothrow_default_constructible_v<typename ViewportTypes::TargetGeneration> &&
	std::is_nothrow_move_constructible_v<typename ViewportTypes::TargetGeneration> &&
	std::is_nothrow_move_assignable_v<typename ViewportTypes::TargetGeneration> &&
	std::is_nothrow_destructible_v<typename ViewportTypes::TargetGeneration> &&
	std::is_nothrow_default_constructible_v<typename ViewportTypes::PreparedFrame> &&
	std::is_nothrow_move_constructible_v<typename ViewportTypes::PreparedFrame> &&
	std::is_nothrow_move_assignable_v<typename ViewportTypes::PreparedFrame> &&
	std::is_nothrow_destructible_v<typename ViewportTypes::PreparedFrame> &&
	std::is_nothrow_destructible_v<typename ViewportTypes::Encoder> &&
	requires(typename ViewportTypes::ImageResource& image,
			 const typename ViewportTypes::ImageResource& observed,
			 typename ViewportTypes::TargetGeneration& generation) {
		requires std::is_member_object_pointer_v<decltype(&ViewportTypes::ImageResource::image)>;
		requires std::same_as<decltype(image.image), storage::ImageHandle>;
		requires std::is_member_object_pointer_v<decltype(&ViewportTypes::ImageResource::width)>;
		requires std::same_as<decltype(image.width), uint32_t>;
		requires std::is_member_object_pointer_v<decltype(&ViewportTypes::ImageResource::height)>;
		requires std::same_as<decltype(image.height), uint32_t>;
		requires std::is_member_object_pointer_v<
			decltype(&ViewportTypes::ImageResource::initialized)>;
		requires std::same_as<decltype(image.initialized), bool>;
		requires std::is_member_object_pointer_v<
			decltype(&ViewportTypes::ImageResource::pendingFrameEpoch)>;
		requires std::same_as<decltype(image.pendingFrameEpoch), uint64_t>;
		requires std::is_member_object_pointer_v<
			decltype(&ViewportTypes::ImageResource::contentRevision)>;
		requires std::same_as<decltype(image.contentRevision), uint64_t>;
		requires std::is_member_object_pointer_v<
			decltype(&ViewportTypes::ImageResource::pendingPreservedContentRevision)>;
		requires std::same_as<decltype(image.pendingPreservedContentRevision), uint64_t>;
		requires std::is_member_object_pointer_v<decltype(&ViewportTypes::ImageResource::layout)>;
		requires std::same_as<decltype(image.layout), typename GraphicsTypes::ImageAccessState>;
		requires std::is_member_object_pointer_v<
			decltype(&ViewportTypes::ImageResource::pendingLayout)>;
		requires std::same_as<decltype(image.pendingLayout),
							  typename GraphicsTypes::ImageAccessState>;
		{
			image.layout = observed.pendingLayout
		} noexcept -> std::same_as<typename GraphicsTypes::ImageAccessState&>;
		requires std::is_member_object_pointer_v<
			decltype(&ViewportTypes::TargetGeneration::generation)>;
		requires std::same_as<decltype(generation.generation), uint64_t>;
		requires std::is_member_object_pointer_v<
			decltype(&ViewportTypes::TargetGeneration::images)>;
		requires std::same_as<decltype(generation.images),
							  std::vector<typename ViewportTypes::ImageResource>>;
		requires std::is_member_object_pointer_v<
			decltype(&ViewportTypes::TargetGeneration::commands)>;
		requires std::same_as<decltype(generation.commands),
							  std::vector<typename ViewportTypes::FrameCommands>>;
		requires std::is_member_object_pointer_v<
			decltype(&ViewportTypes::TargetGeneration::textures)>;
		requires std::same_as<decltype(generation.textures), std::vector<TextureHandle>>;
		{
			generation = {}
		} noexcept -> std::same_as<typename ViewportTypes::TargetGeneration&>;
	}
#if FLOWUI_CONFIG_DEV_MODE
	&&
	requires {
		typename ViewportTypes::DevCapture;
		sizeof(typename ViewportTypes::DevCapture);
	} && std::is_nothrow_default_constructible_v<typename ViewportTypes::DevCapture> &&
	std::is_nothrow_copy_assignable_v<typename ViewportTypes::DevCapture> &&
	std::is_nothrow_move_constructible_v<typename ViewportTypes::DevCapture> &&
	std::is_nothrow_move_assignable_v<typename ViewportTypes::DevCapture> &&
	std::is_nothrow_destructible_v<typename ViewportTypes::DevCapture> &&
	requires(typename ViewportTypes::ImageResource& image,
			 typename ViewportTypes::DevCapture& capture) {
		requires std::is_member_object_pointer_v<decltype(&ViewportTypes::ImageResource::view)>;
		requires std::same_as<decltype(image.view), storage::ImageViewHandle>;
		requires std::is_member_object_pointer_v<decltype(&ViewportTypes::DevCapture::image)>;
		requires std::same_as<decltype(capture.image), typename ViewportTypes::ImageResource>;
		requires std::is_member_object_pointer_v<decltype(&ViewportTypes::DevCapture::texture)>;
		requires std::same_as<decltype(capture.texture), TextureHandle>;
		requires std::is_member_object_pointer_v<
			decltype(&ViewportTypes::DevCapture::source_generation)>;
		requires std::same_as<decltype(capture.source_generation), uint64_t>;
		requires std::is_member_object_pointer_v<
			decltype(&ViewportTypes::DevCapture::source_frame)>;
		requires std::same_as<decltype(capture.source_frame), uint64_t>;
		requires std::is_member_object_pointer_v<decltype(&ViewportTypes::DevCapture::submission)>;
		requires std::same_as<decltype(capture.submission), uint64_t>;
		requires std::is_member_object_pointer_v<decltype(&ViewportTypes::DevCapture::frame_slot)>;
		requires std::same_as<decltype(capture.frame_slot), uint32_t>;
		requires std::is_member_object_pointer_v<decltype(&ViewportTypes::DevCapture::format)>;
		requires std::same_as<decltype(capture.format), storage::PixelFormat>;
		requires std::is_member_object_pointer_v<decltype(&ViewportTypes::DevCapture::recorded)>;
		requires std::same_as<decltype(capture.recorded), bool>;
	}
#endif
#if FLOWUI_CONFIG_AGENTIC_WORKFLOW
	&&
	requires(typename ViewportTypes::ImageResource& image) {
		requires std::is_member_object_pointer_v<
			decltype(&ViewportTypes::ImageResource::agentic_producer_app_tick)>;
		requires std::same_as<decltype(image.agentic_producer_app_tick), uint64_t>;
		requires std::is_member_object_pointer_v<
			decltype(&ViewportTypes::ImageResource::agentic_producer_window_frame)>;
		requires std::same_as<decltype(image.agentic_producer_window_frame), uint64_t>;
		requires std::is_member_object_pointer_v<
			decltype(&ViewportTypes::ImageResource::agentic_producer_submission_serial)>;
		requires std::same_as<decltype(image.agentic_producer_submission_serial), uint64_t>;
		requires std::is_member_object_pointer_v<
			decltype(&ViewportTypes::ImageResource::agentic_content_revision)>;
		requires std::same_as<decltype(image.agentic_content_revision), uint64_t>;
		requires std::is_member_object_pointer_v<
			decltype(&ViewportTypes::ImageResource::agentic_pending_app_tick)>;
		requires std::same_as<decltype(image.agentic_pending_app_tick), uint64_t>;
		requires std::is_member_object_pointer_v<
			decltype(&ViewportTypes::ImageResource::agentic_pending_window_frame)>;
		requires std::same_as<decltype(image.agentic_pending_window_frame), uint64_t>;
		requires std::is_member_object_pointer_v<
			decltype(&ViewportTypes::ImageResource::agentic_pending_revision)>;
		requires std::same_as<decltype(image.agentic_pending_revision), uint64_t>;
		requires std::is_member_object_pointer_v<
			decltype(&ViewportTypes::ImageResource::agentic_pending_frame_epoch)>;
		requires std::same_as<decltype(image.agentic_pending_frame_epoch), uint64_t>;
	}
#endif
;

} // namespace FlowUi::detail::renderer
