#include "FlowUi/Private/Providers/renderer/vulkan/vulkanService/VulkanAgenticFrameCapture.hpp"
#include "FlowUi/Private/Providers/renderer/vulkan/vulkanStorageBridge/StorageFormatConversions.hpp"

#if FLOWUI_CONFIG_AGENTIC_WORKFLOW

#include "FlowUi/Private/Core/Service/errorManagement/ApiBoundary.hpp"
#include "FlowUi/Private/Core/Service/managers/storage/ResourceKeyNormalization.hpp"
#include "FlowUi/Private/Core/Service/managers/viewports/ViewportManagerAccess.hpp"
#include "FlowUi/Private/Providers/renderer/vulkan/vulkanService/Vk_Context.hpp"
#include "FlowUi/Private/Providers/renderer/vulkan/vulkanStorageBridge/Vma.hpp"
#include "FlowUi/Private/Providers/renderer/vulkan/vulkanViewPort/ViewportStorageController.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstring>
#include <limits>
#include <memory>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

namespace FlowUi::devSystems::agentic::frame_capture {
namespace {

namespace storage = ::FlowUi::detail::storage;

/** @brief Own the mapped staging allocation and buffer for a capture.
 * After adoption, storage defers destruction until all accepted uses retire. */
struct AgenticStagingGroup final {
	VmaAllocator allocator{};
	VmaAllocation allocation{};
	VkBuffer buffer{};
	void* mapped{};
	uint64_t allocatedBytes = 0, domainIdentity = 0, deviceEpoch = 0;
	AgenticStagingGroup() noexcept = default;
	~AgenticStagingGroup() noexcept { reset(); }
	AgenticStagingGroup(AgenticStagingGroup&& other) noexcept { *this = std::move(other); }
	AgenticStagingGroup& operator=(AgenticStagingGroup&& other) noexcept {
		if (this != &other) {
			reset();
			allocator = std::exchange(other.allocator, nullptr);
			allocation = std::exchange(other.allocation, nullptr);
			buffer = std::exchange(other.buffer, VK_NULL_HANDLE);
			mapped = std::exchange(other.mapped, nullptr);
			allocatedBytes = std::exchange(other.allocatedBytes, 0);
			domainIdentity = std::exchange(other.domainIdentity, 0);
			deviceEpoch = std::exchange(other.deviceEpoch, 0);
		}
		return *this;
	}
	AgenticStagingGroup(const AgenticStagingGroup&) = delete;
	AgenticStagingGroup& operator=(const AgenticStagingGroup&) = delete;
	[[nodiscard]] uint64_t graphicsDomainIdentity() const noexcept { return domainIdentity; }
	[[nodiscard]] uint64_t graphicsDeviceEpoch() const noexcept { return deviceEpoch; }
	[[nodiscard]] storage::NativeGroupAllocationFacts nativeAllocationFacts() const noexcept {
		return {allocatedBytes, storage::NativeCostAccuracy::Known};
	}

private:
	void reset() noexcept {
		if (buffer)
			vmaDestroyBuffer(allocator, buffer, allocation);
		buffer = VK_NULL_HANDLE;
	}
};
static_assert(::FlowUi::detail::renderer::RendererOwnedPayloadConcept<AgenticStagingGroup>);
static_assert(storage::NativeObjectGroupDomainConcept<AgenticStagingGroup>);

struct Capture {
	AgenticCompletedImage image;
	std::uint64_t viewportNameValue = 0;
	storage::ActiveStorageSystem* storage = nullptr;
	storage::NativeObjectGroupHandle<AgenticStagingGroup> group{};
	VmaAllocator allocator{};
	VmaAllocation allocation{};
	VkBuffer buffer{};
	void* mapped{};
	VkDeviceSize bytes{};
	VkFormat format{};
	VkColorSpaceKHR colorSpace = VK_COLOR_SPACE_MAX_ENUM_KHR;
	bool recorded = false;
	~Capture() noexcept {
		if (storage && group)
			storage->releaseNativeGroup(group);
	}
};

struct Slot {
	std::vector<std::unique_ptr<Capture>> captures;
	AgenticFrameCaptureRequest request;
	std::uint32_t index = 0;
	bool admitted = false;
	bool submitted = false;
	bool quarantined = false;
};

struct Window {
	std::vector<Slot> slots;
	std::uint64_t id = 0;
};

struct Device {
	std::vector<Window> windows;
	VkDevice handle{};
	std::uint64_t sequence = 0;
	std::uint64_t pending_bytes = 0;
	std::uint64_t failures = 0;
	bool enabled = false;
};

struct Completion {
	AgenticCompletedImage image;
	Status (*sink)(void*, AgenticCompletedImage&&) noexcept = nullptr;
	void* owner = nullptr;
};

std::mutex capture_mutex;
std::vector<std::unique_ptr<Device>> devices;
std::atomic<bool> any_enabled{false};

[[nodiscard]] FlowUiError capture_error(ErrorCode code) noexcept {
	return makeError(code, ErrorSite::AgenticImage);
}

[[nodiscard]] std::uint64_t monotonic_ns() noexcept {
	return static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(
										  std::chrono::steady_clock::now().time_since_epoch())
										  .count());
}

[[nodiscard]] Device* find_device(VkDevice handle) noexcept {
	for (const auto& device : devices)
		if (device->handle == handle)
			return device.get();
	return nullptr;
}

[[nodiscard]] Slot* find_slot(Device& device, std::uint64_t window_id,
							  std::uint32_t frame_slot) noexcept {
	for (auto& window : device.windows)
		if (window.id == window_id)
			for (auto& slot : window.slots)
				if (slot.index == frame_slot)
					return &slot;
	return nullptr;
}

[[nodiscard]] std::uint8_t half_to_byte(const std::uint8_t* data) noexcept {
	std::uint16_t bits{};
	std::memcpy(&bits, data, sizeof(bits));
	const std::uint32_t exponent = (bits >> 10u) & 31u;
	const std::uint32_t mantissa = bits & 1023u;
	float value = exponent == 0u ? std::ldexp(static_cast<float>(mantissa), -24)
								 : std::ldexp(1.0f + static_cast<float>(mantissa) / 1024.0f,
											  static_cast<int>(exponent) - 15);
	if (bits & 0x8000u)
		value = 0.0f;
	if (exponent == 31u)
		value = mantissa ? 0.0f : ((bits & 0x8000u) ? 0.0f : 1.0f);
	return static_cast<std::uint8_t>(std::clamp(value, 0.0f, 1.0f) * 255.0f + 0.5f);
}

/** @brief Deliver recorded captures from a completed, non-quarantined slot.
 * copy_duration_ns measures host invalidation and conversion to RGB. The GPU
 * transfer and the wait for completion precede this interval.
 */
void finish_slot(VulkanContext& context, Device& device, Slot& slot,
				 std::vector<Completion>& completions) noexcept {
	for (auto& capture : slot.captures) {
		if (slot.submitted && !slot.quarantined && capture->recorded) {
			try {
				const std::uint64_t copy_begin = monotonic_ns();
				const VkResult invalidated = vmaInvalidateAllocation(
					capture->allocator, capture->allocation, 0u, capture->bytes);
				context.observeNativeResult(invalidated, ErrorSite::AgenticImage);
				if (invalidated != VK_SUCCESS) {
					++device.failures;
				} else {
					const bool half_float = capture->format == VK_FORMAT_R16G16B16A16_SFLOAT;
					const bool bgra = capture->format == VK_FORMAT_B8G8R8A8_UNORM ||
									  capture->format == VK_FORMAT_B8G8R8A8_SRGB;
					const std::size_t pixel_count =
						static_cast<std::size_t>(capture->image.width) * capture->image.height;
					const auto* pixels = static_cast<const std::uint8_t*>(capture->mapped);
					for (std::size_t pixel = 0u; pixel < pixel_count; ++pixel)
						for (std::size_t channel = 0u; channel < 3u; ++channel)
							capture->image.rgb[pixel * 3u + channel] =
								half_float ? half_to_byte(pixels + pixel * 8u + channel * 2u)
										   : pixels[pixel * 4u + (bgra ? 2u - channel : channel)];
					capture->image.completed_monotonic_ns = monotonic_ns();
					capture->image.copy_duration_ns =
						capture->image.completed_monotonic_ns - copy_begin;
					completions.emplace_back(Completion{std::move(capture->image),
														slot.request.completed_image,
														slot.request.owner});
				}
			} catch (...) {
				++device.failures;
			}
		}
		device.pending_bytes -= capture->bytes;
	}
	slot.captures.clear();
	slot.submitted = false;
	slot.quarantined = false;
	slot.admitted = false;
	slot.request = {};
}

void deliver(VkDevice handle, std::vector<Completion>& completions) noexcept {
	std::uint64_t failures = 0;
	for (auto& completion : completions)
		if (!completion.sink || !completion.sink(completion.owner, std::move(completion.image)))
			++failures;
	if (failures) {
		std::scoped_lock lock(capture_mutex);
		if (auto* device = find_device(handle))
			device->failures += failures;
	}
}

} // namespace

Status configure_resources(VulkanContext& context, bool enabled) noexcept {
	try {
		std::scoped_lock lock(capture_mutex);
		if (auto* device = find_device(context.device)) {
			if (!enabled && device->pending_bytes)
				return unexpectedError(capture_error(ErrorCode::AgenticBusy));
			device->enabled = enabled;
			any_enabled.store(std::any_of(devices.begin(), devices.end(),
										  [](const auto& candidate) { return candidate->enabled; }),
							  std::memory_order_relaxed);
			return {};
		}
		if (!enabled)
			return {};
		if (!context.device)
			return unexpectedError(capture_error(ErrorCode::AgenticUnavailable));
		auto device = std::make_unique<Device>();
		device->handle = context.device;
		device->enabled = true;
		device->windows.reserve(4u);
		devices.emplace_back(std::move(device));
		any_enabled.store(true, std::memory_order_relaxed);
		return {};
	} catch (...) {
		return unexpectedError(capture_error(ErrorCode::AllocationFailed));
	}
}

bool requested(const VulkanContext& context) noexcept {
	if (!any_enabled.load(std::memory_order_relaxed))
		return false;
	std::scoped_lock lock(capture_mutex);
	const auto* device = find_device(context.device);
	return device && device->enabled;
}

bool supports_surface(const VulkanContext& context, VkSurfaceKHR surface) noexcept {
	VkSurfaceCapabilitiesKHR capabilities{};
	return vkGetPhysicalDeviceSurfaceCapabilitiesKHR(context.phys, surface, &capabilities) ==
			   VK_SUCCESS &&
		   (capabilities.supportedUsageFlags & VK_IMAGE_USAGE_TRANSFER_SRC_BIT) != 0u;
}

bool supports_format(const VulkanContext& context, VkFormat format) noexcept {
	if (format != VK_FORMAT_R8G8B8A8_UNORM && format != VK_FORMAT_R8G8B8A8_SRGB &&
		format != VK_FORMAT_B8G8R8A8_UNORM && format != VK_FORMAT_B8G8R8A8_SRGB &&
		format != VK_FORMAT_R16G16B16A16_SFLOAT)
		return false;
	VkFormatProperties properties{};
	vkGetPhysicalDeviceFormatProperties(context.phys, format, &properties);
	return (properties.optimalTilingFeatures & VK_FORMAT_FEATURE_TRANSFER_SRC_BIT) != 0u;
}

Status begin_frame(VulkanContext& context, std::uint64_t window_id, std::uint32_t frame_slot,
				   const AgenticFrameCaptureRequest& request) noexcept {
	try {
		if (!request.completed_image || request.stamp.run_id.empty() ||
			request.stamp.capture_id.empty() || request.stamp.window_id != window_id ||
			request.stamp.frame_slot != frame_slot || !request.maximum_images ||
			request.maximum_images > 1024u || !request.maximum_readback_bytes ||
			!request.stamp.rgb.empty())
			return unexpectedError(capture_error(ErrorCode::AgenticInvalidRequest));
		std::scoped_lock lock(capture_mutex);
		auto* device = find_device(context.device);
		if (!device || !device->enabled)
			return unexpectedError(capture_error(ErrorCode::AgenticUnavailable));
		Slot* selected_slot = find_slot(*device, window_id, frame_slot);
		if (!selected_slot) {
			auto selected_window =
				std::find_if(device->windows.begin(), device->windows.end(),
							 [window_id](const Window& window) { return window.id == window_id; });
			if (selected_window == device->windows.end()) {
				device->windows.emplace_back();
				selected_window = std::prev(device->windows.end());
				selected_window->id = window_id;
				selected_window->slots.reserve(4u);
			}
			selected_window->slots.emplace_back();
			selected_slot = &selected_window->slots.back();
			selected_slot->index = frame_slot;
		}
		if (!selected_slot->captures.empty() || selected_slot->submitted ||
			selected_slot->quarantined)
			return unexpectedError(capture_error(ErrorCode::AgenticBusy));
		selected_slot->request = request;
		selected_slot->captures.reserve(request.maximum_images);
		selected_slot->admitted = true;
		return {};
	} catch (...) {
		return unexpectedError(capture_error(ErrorCode::AllocationFailed));
	}
}

Status prepareSource(VulkanContext& context, storage::ActiveStorageSystem& storage,
					 const storage::FrameToken& frame, VkExtent2D extent, VkFormat format,
					 std::string_view source, ResourceKey viewportKey,
					 VkColorSpaceKHR color_space, TextureHandle source_texture) noexcept {
	if (!any_enabled.load(std::memory_order_relaxed))
		return {};
	try {
		std::scoped_lock lock(capture_mutex);
		auto* device = find_device(context.device);
		if (!device || !device->enabled)
			return {};
		auto* slot = find_slot(*device, frame.window, frame.frameSlot);
		if (!slot || !slot->admitted || slot->submitted || slot->quarantined)
			return {};
		if ((source == "window" && !slot->request.capture_window) ||
			(source == "viewport" && !slot->request.capture_viewports))
			return {};
		// An empty declaration validates the mutable accounting capability before any allocation.
		storage.trackUses(frame, {});
		if (!context.allocator || !extent.width || !extent.height ||
			!supports_format(context, format)) {
			++device->failures;
			return unexpectedError(capture_error(ErrorCode::AgenticUnavailable));
		}
		if (source != "window" && source != "viewport")
			return unexpectedError(capture_error(ErrorCode::AgenticInvalidRequest));
		std::uint64_t viewportNameValue = 0;
		if (source == "viewport") {
			const auto normalized = ::FlowUi::detail::managerStorage::normalizeResourceKey(
				viewportKey, ResourceDomain::Viewport,
				::FlowUi::detail::managerStorage::ResourceScope::WindowLocal, frame.window);
			if (!normalized)
				return unexpectedError(normalized.error());
			viewportNameValue = normalized->name;
		} else if (viewportKey) {
			return unexpectedError(capture_error(ErrorCode::AgenticInvalidRequest));
		}
		for (const auto& existing : slot->captures)
			if (existing->image.source == source &&
				existing->viewportNameValue == viewportNameValue)
				return unexpectedError(capture_error(ErrorCode::AgenticInvalidRequest));
		const uint64_t pixelCount = uint64_t(extent.width) * extent.height;
		const uint64_t stride = format == VK_FORMAT_R16G16B16A16_SFLOAT ? 8u : 4u;
		uint64_t retainedCpuBytes = 0;
		for (const auto& retainedWindow : device->windows)
			for (const auto& retainedSlot : retainedWindow.slots)
				for (const auto& retained : retainedSlot.captures)
					retainedCpuBytes += retained->image.rgb.size();
		const uint64_t budget = slot->request.maximum_readback_bytes;
		if (pixelCount > std::numeric_limits<size_t>::max() / stride ||
			pixelCount > std::numeric_limits<size_t>::max() / 3u ||
			slot->captures.size() >= slot->request.maximum_images ||
			device->sequence == std::numeric_limits<uint64_t>::max() ||
			pixelCount > budget / (stride + 3u) || device->pending_bytes > budget ||
			retainedCpuBytes > budget - device->pending_bytes ||
			pixelCount * (stride + 3u) > budget - device->pending_bytes - retainedCpuBytes) {
			++device->failures;
			return unexpectedError(capture_error(ErrorCode::AgenticBudgetExhausted));
		}
		auto capture = std::make_unique<Capture>();
		capture->image = slot->request.stamp;
		capture->image.image_id =
			slot->request.stamp.image_id.empty()
				? "image_" + std::to_string(device->sequence++)
				: slot->request.stamp.image_id + "_" + std::to_string(device->sequence++);
		capture->image.width = capture->image.original_width = extent.width;
		capture->image.height = capture->image.original_height = extent.height;
		capture->image.source_format = storage::fromVkFormat(format);
		capture->image.source = source;
		capture->viewportNameValue = viewportNameValue;
		capture->image.viewport_key = viewportKey.debugName;
		capture->image.color_space = color_space == VK_COLOR_SPACE_SRGB_NONLINEAR_KHR
										 ? "srgb_nonlinear"
									 : color_space == VK_COLOR_SPACE_MAX_ENUM_KHR
										 ? "unknown"
										 : "vulkan:" + std::to_string(uint32_t(color_space));
		capture->image.encoding =
			format == VK_FORMAT_R16G16B16A16_SFLOAT ? "linear-clamped-rgb8" : "native-rgb8";
		capture->image.rgb.resize(size_t(pixelCount) * 3u);
		capture->allocator = context.allocator;
		capture->format = format;
		capture->colorSpace = color_space;
		capture->bytes = pixelCount * stride;
		AgenticStagingGroup candidate;
		candidate.allocator = context.allocator;
		candidate.domainIdentity = storage.graphicsDomainIdentity();
		candidate.deviceEpoch = storage.graphicsDeviceEpoch();
		VkBufferCreateInfo bufferInfo{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
		bufferInfo.size = capture->bytes;
		bufferInfo.usage = VK_BUFFER_USAGE_TRANSFER_DST_BIT;
		VmaAllocationCreateInfo allocationInfo{};
		allocationInfo.usage = VMA_MEMORY_USAGE_AUTO_PREFER_HOST;
		allocationInfo.flags =
			VMA_ALLOCATION_CREATE_HOST_ACCESS_RANDOM_BIT | VMA_ALLOCATION_CREATE_MAPPED_BIT;
		VmaAllocationInfo native{};
		const VkResult allocated =
			vmaCreateBuffer(context.allocator, &bufferInfo, &allocationInfo, &candidate.buffer,
							&candidate.allocation, &native);
		context.observeNativeResult(allocated, ErrorSite::AgenticImage);
		if (allocated != VK_SUCCESS || !native.pMappedData) {
			++device->failures;
			return unexpectedError(makeError(ErrorCode::AllocationFailed, ErrorSite::AgenticImage,
											 0u, capture->bytes, uint32_t(allocated)));
		}
		candidate.mapped = native.pMappedData;
		candidate.allocatedBytes = native.size;
		const storage::ResourceUse dependency{storage::ResourceKind::TextureView,
											  source_texture.packed()};
		const std::span<const storage::ResourceUse> dependencies =
			source_texture ? std::span<const storage::ResourceUse>(&dependency, 1)
						   : std::span<const storage::ResourceUse>{};
		auto adopted = storage.adoptNativeGroup(std::move(candidate), dependencies, frame.window);
		if (!adopted) {
			++device->failures;
			return unexpectedError(adopted.error());
		}
		capture->storage = &storage;
		capture->group = *adopted;
		const auto* nativeGroup = storage.nativeGroup(*adopted);
		capture->buffer = nativeGroup->buffer;
		capture->allocation = nativeGroup->allocation;
		capture->mapped = nativeGroup->mapped;
		const auto use = storage::useOf(*adopted);
		storage.trackUses(frame, std::span<const storage::ResourceUse>(&use, 1));
		device->pending_bytes += capture->bytes;
		slot->captures.emplace_back(std::move(capture));
		return {};
	} catch (...) {
		return unexpectedError(::FlowUi::detail::currentExceptionError(ErrorSite::AgenticImage));
	}
}

Status prepareFrame(VulkanContext& context, storage::ActiveStorageSystem& storage,
					const storage::FrameToken& frame, ViewPortManager& viewports,
					VkExtent2D window_extent, VkFormat window_format, VkColorSpaceKHR color_space,
					VkSurfaceKHR window_surface) noexcept {
	if (!any_enabled.load(std::memory_order_relaxed))
		return {};
	bool captureWindow = false, captureViewports = false;
	{
		std::scoped_lock lock(capture_mutex);
		auto* device = find_device(context.device);
		if (!device || !device->enabled)
			return {};
		const auto* slot = find_slot(*device, frame.window, frame.frameSlot);
		if (!slot || !slot->admitted || slot->submitted || slot->quarantined)
			return {};
		captureWindow = slot->request.capture_window;
		captureViewports = slot->request.capture_viewports;
	}
	Status firstFailure{};
	if (captureWindow && supports_surface(context, window_surface))
		firstFailure = prepareSource(context, storage, frame, window_extent, window_format,
									 "window", {}, color_space);
	if (!captureViewports)
		return firstFailure;
	auto* registry = ::FlowUi::detail::renderer::ViewportManagerAccess::registry(viewports);
	if (!registry)
		return firstFailure;
	for (auto* selected : registry->recordOrder) {
		const auto& record = *selected;
		if (!record.flags.has_flag(
				::FlowUi::detail::manager_storage::ViewportRecordFlag::referenced_this_frame))
			continue;
		const auto slot = frame.frameSlot;
		if (slot >= record.active.images.size() || slot >= record.active.textures.size()) {
			if (firstFailure)
				firstFailure = unexpectedError(capture_error(ErrorCode::AgenticUnavailable));
			continue;
		}
		const auto& image = record.active.images[slot];
		const auto prepared = prepareSource(
			context, storage, frame, {image.width, image.height},
			storage::toVkFormat(record.state.colorFormat), "viewport", record.state.key,
			VK_COLOR_SPACE_MAX_ENUM_KHR, record.active.textures[slot]);
		if (!prepared && firstFailure)
			firstFailure = unexpectedError(prepared.error());
	}
	return firstFailure;
}

Status record(VulkanContext& context, VkCommandBuffer command_buffer, VkImage image,
			  VkExtent2D extent, VkFormat format, VkImageLayout layout, uint64_t window_id,
			  uint32_t frame_slot, std::string_view source, ResourceKey viewportKey,
			  VkColorSpaceKHR color_space, const AgenticImageProducerStamp& producer) noexcept {
	if (!any_enabled.load(std::memory_order_relaxed))
		return {};
	std::scoped_lock lock(capture_mutex);
	auto* device = find_device(context.device);
	if (!device || !device->enabled)
		return {};
	auto* slot = find_slot(*device, window_id, frame_slot);
	if (!slot || !slot->admitted || slot->submitted || slot->quarantined)
		return {};
	if ((source == "window" && !slot->request.capture_window) ||
		(source == "viewport" && !slot->request.capture_viewports))
		return {};
	std::uint64_t viewportNameValue = 0;
	if (source == "viewport") {
		// Preparation has admitted the spelling; sealed recording consumes numeric metadata only.
		viewportKey.debugName = {};
		const auto normalized = ::FlowUi::detail::managerStorage::normalizeResourceKey(
			viewportKey, ResourceDomain::Viewport,
			::FlowUi::detail::managerStorage::ResourceScope::WindowLocal, window_id);
		if (!normalized)
			return unexpectedError(normalized.error());
		viewportNameValue = normalized->name;
	} else if (source != "window" || viewportKey) {
		return unexpectedError(capture_error(ErrorCode::AgenticInvalidRequest));
	}
	Capture* selected = nullptr;
	for (const auto& prepared : slot->captures)
		if (!prepared->recorded && prepared->image.source == source &&
			prepared->viewportNameValue == viewportNameValue &&
			prepared->image.width == extent.width &&
			prepared->image.height == extent.height && prepared->format == format &&
			prepared->colorSpace == color_space) {
			selected = prepared.get();
			break;
		}
	if (!selected || !command_buffer || !image ||
		(layout != VK_IMAGE_LAYOUT_ATTACHMENT_OPTIMAL &&
		 layout != VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL)) {
		++device->failures;
		return unexpectedError(capture_error(ErrorCode::AgenticInvalidRequest));
	}
	selected->image.source_image_revision = producer.source_image_revision;
	selected->image.producer_app_tick = producer.app_tick;
	selected->image.producer_window_frame = producer.window_frame;
	selected->image.producer_submission_serial = producer.submission_serial;
	selected->image.producer_available = producer.available;
	selected->image.producer_current_submission = producer.current_submission;
	if (source == "window") {
		selected->image.source_image_revision = selected->image.window_frame;
		selected->image.producer_app_tick = selected->image.app_tick;
		selected->image.producer_window_frame = selected->image.window_frame;
		selected->image.producer_available = true;
		selected->image.producer_current_submission = true;
	}
	selected->image.recorded_monotonic_ns = monotonic_ns();
	VkImageMemoryBarrier barrier{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
	barrier.image = image;
	barrier.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0u, 1u, 0u, 1u};
	barrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
	barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
	barrier.oldLayout = layout;
	barrier.newLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
	barrier.srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT | VK_ACCESS_SHADER_READ_BIT;
	barrier.dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
	vkCmdPipelineBarrier(
		command_buffer,
		VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT | VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
		VK_PIPELINE_STAGE_TRANSFER_BIT, 0u, 0u, nullptr, 0u, nullptr, 1u, &barrier);
	VkBufferImageCopy copy{};
	copy.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0u, 0u, 1u};
	copy.imageExtent = {extent.width, extent.height, 1u};
	vkCmdCopyImageToBuffer(command_buffer, image, barrier.newLayout, selected->buffer, 1u, &copy);
	barrier.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
	barrier.newLayout = layout;
	barrier.srcAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
	const bool attachment = layout == VK_IMAGE_LAYOUT_ATTACHMENT_OPTIMAL;
	barrier.dstAccessMask =
		attachment ? VK_ACCESS_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT
				   : VK_ACCESS_SHADER_READ_BIT;
	vkCmdPipelineBarrier(command_buffer, VK_PIPELINE_STAGE_TRANSFER_BIT,
						 attachment ? VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT
									: VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
						 0u, 0u, nullptr, 0u, nullptr, 1u, &barrier);
	VkMemoryBarrier host{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
	host.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
	host.dstAccessMask = VK_ACCESS_HOST_READ_BIT;
	vkCmdPipelineBarrier(command_buffer, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_HOST_BIT,
						 0u, 1u, &host, 0u, nullptr, 0u, nullptr);
	selected->recorded = true;
	return {};
}

void quarantine_frame(VulkanContext& context, std::uint64_t window_id,
					  std::uint32_t frame_slot) noexcept {
	std::scoped_lock lock(capture_mutex);
	if (auto* device = find_device(context.device))
		if (auto* slot = find_slot(*device, window_id, frame_slot)) {
			slot->admitted = false;
			slot->quarantined = true;
		}
}

void mark_submitted(VulkanContext& context, std::uint64_t window_id, std::uint32_t frame_slot,
					std::uint64_t submission_serial, std::uint64_t device_id,
					std::uint64_t queue_id) noexcept {
	std::scoped_lock lock(capture_mutex);
	if (auto* device = find_device(context.device))
		if (auto* slot = find_slot(*device, window_id, frame_slot)) {
			slot->submitted = true;
			slot->quarantined = false;
			for (auto& capture : slot->captures) {
				if (!capture->recorded)
					continue;
				capture->image.submission_serial = submission_serial;
				capture->image.device_id = device_id;
				capture->image.queue_id = queue_id;
				capture->image.submission_available = true;
				if (capture->image.producer_current_submission) {
					capture->image.producer_submission_serial = submission_serial;
					capture->image.producer_current_submission = false;
				}
			}
		}
}

void complete_slot(VulkanContext& context, std::uint64_t window_id,
				   std::uint32_t frame_slot) noexcept {
	std::vector<Completion> completions;
	{
		std::scoped_lock lock(capture_mutex);
		if (auto* device = find_device(context.device))
			if (auto* slot = find_slot(*device, window_id, frame_slot))
				finish_slot(context, *device, *slot, completions);
	}
	deliver(context.device, completions);
}

void cancel_frame(VulkanContext& context, std::uint64_t window_id,
				  std::uint32_t frame_slot) noexcept {
	std::scoped_lock lock(capture_mutex);
	if (auto* device = find_device(context.device))
		if (auto* slot = find_slot(*device, window_id, frame_slot)) {
			slot->admitted = false;
			if (!slot->submitted && !slot->quarantined) {
				for (const auto& capture : slot->captures)
					device->pending_bytes -= capture->bytes;
				slot->captures.clear();
				slot->request = {};
			}
		}
}

void release_window(VulkanContext& context, std::uint64_t window_id) noexcept {
	std::vector<Completion> completions;
	{
		std::scoped_lock lock(capture_mutex);
		if (auto* device = find_device(context.device)) {
			for (auto& window : device->windows)
				if (window.id == window_id)
					for (auto& slot : window.slots)
						finish_slot(context, *device, slot, completions);
			std::erase_if(device->windows,
						  [window_id](const Window& window) { return window.id == window_id; });
		}
	}
	deliver(context.device, completions);
}

void release_device(VulkanContext& context) noexcept {
	std::vector<Completion> completions;
	{
		std::scoped_lock lock(capture_mutex);
		if (auto* device = find_device(context.device))
			for (auto& window : device->windows)
				for (auto& slot : window.slots)
					finish_slot(context, *device, slot, completions);
	}
	deliver(context.device, completions);
	std::scoped_lock lock(capture_mutex);
	std::erase_if(devices, [&](const auto& device) { return device->handle == context.device; });
	any_enabled.store(std::any_of(devices.begin(), devices.end(),
								  [](const auto& device) { return device->enabled; }),
					  std::memory_order_relaxed);
}

void discard_device(VulkanContext& context) noexcept {
	std::scoped_lock lock(capture_mutex);
	// The caller has established device loss or drained execution. No mapped bytes
	// from an unsuccessful submission/drain are promoted into completed evidence.
	std::erase_if(devices, [&](const auto& device) { return device->handle == context.device; });
	any_enabled.store(std::any_of(devices.begin(), devices.end(),
								  [](const auto& device) { return device->enabled; }),
					  std::memory_order_relaxed);
}

std::uint64_t pending_bytes(const VulkanContext& context) noexcept {
	std::scoped_lock lock(capture_mutex);
	const auto* device = find_device(context.device);
	return device ? device->pending_bytes : 0u;
}

storage::NativeGroupMetadataFacts metadataMemoryFacts(const VulkanContext& context) noexcept {
	std::scoped_lock lock(capture_mutex);
	const auto* device = find_device(context.device);
	if (!device)
		return {};
	storage::NativeGroupMetadataFacts observed{sizeof(Device), sizeof(Device)};
	const auto addContainer = [&observed](const auto& container) noexcept {
		using Value = typename std::remove_cvref_t<decltype(container)>::value_type;
		observed.liveBytes += container.size() * sizeof(Value);
		observed.capacityBytes += container.capacity() * sizeof(Value);
	};
	const auto addImage = [&addContainer](const AgenticCompletedImage& image) noexcept {
		addContainer(image.rgb);
		addContainer(image.run_id);
		addContainer(image.capture_id);
		addContainer(image.image_id);
		addContainer(image.source);
		addContainer(image.viewport_key);
		addContainer(image.tree_artifact_id);
		addContainer(image.theme_artifact_id);
		addContainer(image.color_space);
		addContainer(image.encoding);
	};
	addContainer(device->windows);
	for (const auto& window : device->windows) {
		addContainer(window.slots);
		for (const auto& slot : window.slots) {
			addContainer(slot.captures);
			addImage(slot.request.stamp);
			for (const auto& capture : slot.captures) {
				observed.liveBytes += sizeof(Capture);
				observed.capacityBytes += sizeof(Capture);
				addImage(capture->image);
			}
		}
	}
	return observed;
}

std::uint64_t failure_count(const VulkanContext& context) noexcept {
	std::scoped_lock lock(capture_mutex);
	const auto* device = find_device(context.device);
	return device ? device->failures : 0u;
}

} // namespace FlowUi::devSystems::agentic::frame_capture

#endif
