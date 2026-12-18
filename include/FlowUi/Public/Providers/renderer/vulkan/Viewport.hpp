#pragma once

#include "FlowUi/Public/Core/BootStrap/configuration/BuildConfig.hpp"
#include "FlowUi/Public/Contracts/renderer/ViewportTypes.hpp"
#include "FlowUi/Public/Contracts/renderer/NativeViewportResources.hpp"

#if !defined(FLOWUI_INTERNAL_VIEWPORT_MANAGER)
#if !FLOWUI_CONFIG_VIEWPORT_INTEROP
#error "Vulkan viewport interop is disabled in this FlowUi build"
#endif
#if !FLOWUI_CONFIG_RENDERER_VULKAN
#error "The Vulkan viewport extension requires the selected Vulkan renderer"
#endif
#endif

#if (FLOWUI_CONFIG_VIEWPORT_INTEROP && FLOWUI_CONFIG_RENDERER_VULKAN) || defined(FLOWUI_INTERNAL_VIEWPORT_MANAGER)

#include "FlowUi/Private/Core/Service/errorManagement/ApiBoundary.hpp"
#include "FlowUi/Public/Providers/renderer/vulkan/NativeUse.hpp"
#include <algorithm>
#include <array>
#include <cstdint>
#include <optional>
#include <string_view>
#include <variant>
#include <vector>

#include <vulkan/vulkan.h>

struct VmaAllocator_T;

namespace FlowUi {

class ViewPortManager;
namespace detail::manager_storage {
class ViewportStorageController;
}

/** @addtogroup flowui_viewport_manager
 * @{
 */

/** @brief Native execution mode. FlowUi owns command submission and tracks completion in both modes. */
enum class VulkanViewportMode : uint8_t {
	InPass, /**< Record draws in a secondary buffer inside the managed pass. */
	SeparatePass /**< Record independent passes in a primary buffer outside rendering. */
};
/** @brief Native range identity. Every object is enclosed by a registered owner use. */
enum class VulkanNativeResourceKind : uint8_t {
	Buffer, /**< A byte interval of a registered buffer. */
	Image /**< Explicit mip levels, layers and aspects of a registered image. */
};
/** @brief Access required by callback commands, including indirect descriptor references. */
enum class VulkanNativeAccessMode : uint8_t {
	Read, /**< Read existing data without writing. */
	Write, /**< Write the range, potentially replacing prior data. */
	ReadWrite /**< Read and write the range in the recording scope. */
};
/** @brief Same-queue resource state. Foreign queue ownership transfers are unsupported. */
struct VulkanNativeResourceState {
	/** @brief Nonzero stages compatible with access. */
	VkPipelineStageFlags stages = VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT;
	VkAccessFlags access = 0; /**< Vulkan access flags at this boundary. */
	/** @brief Image layout at this boundary. Ignored for buffers. */
	VkImageLayout layout = VK_IMAGE_LAYOUT_UNDEFINED;
	/** @brief Compare stage, access and image layout together. */
	[[nodiscard]] constexpr bool
	operator==(const VulkanNativeResourceState&) const noexcept = default;
};
/**
 * @brief Declare a registered resource range and its states around native recording.
 *
 * Supply exactly one non-null handle and declare every accessed range, including
 * descriptor references. FlowUi transitions from initialState to recordingState
 * and then to finalState. Restore recordingState before returning from the callback.
 * Use explicit, nonoverflowing ranges. Image counts cannot use remaining-range
 * sentinels. An undefined initial image layout requires zero initial access and a write.
 */
struct VulkanNativeResourceAccess {
	NativeResourceUse owner{}; /**< Group use covering this object, obtained with useOf(owner.handle()). */
	VkBuffer buffer = VK_NULL_HANDLE; /**< Buffer for a byte range, null for an image. */
	VkImage image = VK_NULL_HANDLE; /**< Image for a subresource range, null for a buffer. */
	VkDeviceSize offset = 0; /**< First buffer byte. */
	VkDeviceSize size = 0; /**< Positive byte count. VK_WHOLE_SIZE is invalid. */
	/** @brief Color, depth or stencil aspects with positive mip and layer counts. */
	VkImageSubresourceRange subresources{};
	VulkanNativeResourceState initialState{}; /**< State before the entry barrier. */
	VulkanNativeResourceState recordingState{}; /**< Required entry and exit state of callback commands. */
	VulkanNativeResourceState finalState{}; /**< State after FlowUi's exit barrier. */
	VulkanNativeResourceKind kind = VulkanNativeResourceKind::Buffer; /**< Which handle and range apply. */
	VulkanNativeAccessMode mode = VulkanNativeAccessMode::Read; /**< Access required during recording. */
};
/** @brief Prepared sampled publication, borrowed only for the synchronous native callback. */
struct VulkanViewportSampledImage {
	TextureHandle texture{}; /**< Retained logical publication. */
	VkImageView imageView = VK_NULL_HANDLE; /**< Borrowed view for this publication. */
	VkSampler sampler = VK_NULL_HANDLE; /**< Matching borrowed sampler. */
	PixelExtent extent{}; /**< Source dimensions in pixels. */
};

/**
 * @brief Borrowed Vulkan device roots and negotiated features.
 *
 * Check vulkan::getNativeResources() before reading `result->get()`. The bundle
 * expires with the owning window or device generation. Copies of handles remain
 * borrowed. FlowUi owns their destruction and command submission. Call
 * vulkan::registerNativeCleanup() before creating application-owned child objects.
 */
struct ViewPortVulkanInterop {
	/** @brief Vulkan instance owned by the managed run. */
	VkInstance instance = VK_NULL_HANDLE;

	/** @brief Selected physical device used by FlowUi. */
	VkPhysicalDevice physicalDevice = VK_NULL_HANDLE;

	/** @brief Logical device used for viewport rendering. */
	VkDevice device = VK_NULL_HANDLE;

	/** @brief VMA allocator shared with FlowUi GPU resources. */
	VmaAllocator_T* allocator = nullptr;

	/** @brief Graphics queue used by FlowUi rendering. This borrow provides no submission authority. */
	VkQueue graphicsQueue = VK_NULL_HANDLE;

	/** @brief Graphics queue family index for command pool or resource setup. */
	uint32_t graphicsQueueFamily = UINT32_MAX;

	/** @brief Number of viewport frame resources FlowUi keeps in flight. */
	uint32_t framesInFlight = 1u;
	/** @brief Identity of the live graphics domain used for native borrows. */
	uint64_t graphicsDomainIdentity = 0;
	uint64_t deviceEpoch = 0; /**< Device generation within the graphics domain. */
	/** @brief Core features enabled on this logical device. */
	VkPhysicalDeviceFeatures enabledCoreFeatures{};
	VkQueueFlags graphicsQueueFlags = 0; /**< Operations supported by the selected queue family. */
	bool dynamicRenderingEnabled = false; /**< Whether dynamic rendering was enabled. */
	/** @brief Whether nonuniform sampled image indexing was enabled. */
	bool sampledImageArrayNonUniformIndexingEnabled = false;
};

/**
 * @brief Legacy in-pass context borrowed for one synchronous callback.
 *
 * Record draw commands for the current image. FlowUi sets up the pass, transitions
 * the image and submits the command buffer. The buffer, input views and pointers
 * expire at callback return.
 */
struct ViewPortRenderContext {
	/**
	 * @brief Secondary command buffer for viewport rendering.
	 *
	 * The command buffer is already begun before the callback is invoked and is
	 * ended by FlowUi after the callback returns.
	 */
	VkCommandBuffer commandBuffer = VK_NULL_HANDLE;

	/** @brief Current viewport render target extent in pixels. */
	VkExtent2D extent{};

	/** @brief Color format of the viewport render target. */
	VkFormat colorFormat = VK_FORMAT_UNDEFINED;

	/** @brief Frame-resource index for this callback invocation. */
	uint32_t frameIndex = 0u;

	/** @brief Application-defined viewport key. */
	ResourceKey key{};

	/** @brief Shared Vulkan interop handles, or nullptr if unavailable. */
	const ViewPortVulkanInterop* vulkan = nullptr;
	/** @brief Sampled inputs tracked for this recording. Discard these handles on return. */
	std::span<const VulkanViewportSampledImage> inputs{};
};

/**
 * @brief Legacy separate-pass context borrowed for one synchronous callback.
 *
 * Record outside the managed rendering pass. Close any pass started here and report
 * the output's final state. Leave the primary buffer recording for FlowUi to finish
 * and submit. All command, target and sampled handles expire at callback return.
 */
struct VulkanSeparatePassContext {
	VkCommandBuffer commandBuffer = VK_NULL_HANDLE; /**< Begun primary buffer for custom commands. */
	VkImage outputImage = VK_NULL_HANDLE; /**< Writable color image. */
	VkImageView outputView = VK_NULL_HANDLE; /**< Matching color attachment view. */
	VkExtent2D extent{}; /**< Target dimensions in pixels. */
	VkFormat colorFormat = VK_FORMAT_UNDEFINED; /**< Actual target format. */
	VkImageLayout initialLayout = VK_IMAGE_LAYOUT_ATTACHMENT_OPTIMAL; /**< Output layout on entry. */
	uint32_t frameIndex = 0; /**< Frame resource slot, reusable across submissions. */
	ResourceKey key{}; /**< Window-local producer key. */
	const ViewPortVulkanInterop* vulkan = nullptr; /**< Borrowed interop roots when available. */
	std::span<const VulkanViewportSampledImage> inputs{}; /**< Prepared inputs in declaration order. */
};
/** @brief Final boundary state declared by separate-pass commands before managed sampling. */
struct VulkanViewportPassResult {
	VkImageLayout finalLayout = VK_IMAGE_LAYOUT_ATTACHMENT_OPTIMAL; /**< Actual output layout at return. */
	/** @brief Stages covering the last output write. */
	VkPipelineStageFlags finalStages = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
	/** @brief Access mask matching that write. */
	VkAccessFlags finalAccess = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
};

/**
 * @brief Prepare an advanced legacy producer before storage sealing.
 *
 * Declare all private resources used by recording here. Borrow the context only
 * during preparation. FlowUi freezes the resulting declarations for recording.
 */
struct VulkanViewportPreparationContext {
	ViewportMetrics metrics{}; /**< Selected extent and mapping for this attempt. */
	NativeResourceAccess& resources; /**< Preparation-only adoption and lookup service. */
	const ViewPortVulkanInterop* vulkan = nullptr; /**< Borrowed interop roots when available. */
	std::span<const VulkanViewportSampledImage> inputs{}; /**< Resolved sampled inputs for this attempt. */
};

/** @brief Concrete public associated types for callback/producer contracts. */
struct VulkanViewportApiTypes {
	/** @brief Inherited pass recording argument. */
	using InPassContext = ViewPortRenderContext;
	/** @brief Independent pass recording argument. */
	using SeparatePassContext = VulkanSeparatePassContext;
	/** @brief Output state reported by separate-pass recording. */
	using PassResult = VulkanViewportPassResult;
	/** @brief Pre-sealing producer argument. */
	using PreparationContext = VulkanViewportPreparationContext;
	/** @brief Reason passed to the producer's release hook. */
	using ReleaseReason = NativeViewportReleaseReason;
	/** @brief Registered resource dependency. */
	using ResourceUse = NativeResourceUse;
	/** @brief Range and synchronization requirements. */
	using ResourceAccess = VulkanNativeResourceAccess;
};

namespace detail::renderer {
/** @brief Transitional Vulkan producer shape used only by the legacy viewport adapter. */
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
} // namespace detail::renderer

namespace vulkan {

/** @brief Device-level roots and the enabled features. Borrows confer no submission authority. */
using VulkanResources = ViewPortVulkanInterop;
/** @brief Vulkan execution scope inside the selected provider's queue domain. */
using VulkanViewportMode = FlowUi::VulkanViewportMode;
/** @brief Recorded access at the end of a raw callback, before FlowUi consumes the output. */
using OutputBoundary = VulkanViewportPassResult;

/** @brief Policy for the color contents before a separate pass records. */
enum class OutputContents : uint8_t {
	/** @brief FlowUi initializes the output with the configured clear color. */
	Clear,
	/** @brief FlowUi loads the slot's previous color when available, or clears a fresh image. */
	Load,
	/** @brief The application must fully define the output. FlowUi skips the managed clear/load pass. */
	Discard
};

/** @brief First writable raw color boundary granted to a separate-pass callback. */
enum class OutputAccess : uint8_t {
	ColorAttachment, /**< Begin with writable color attachment access. */
	TransferDestination /**< Begin with transfer writes. Requires Discard and transfer destination usage. */
};

/**
 * @brief Configure a single-sampled output for createNativeViewport().
 *
 * InPass permits Clear or Load with ColorAttachment. SeparatePass also permits
 * Discard, in which case the callback must define the entire output. TransferDestination
 * requires both Discard and VK_IMAGE_USAGE_TRANSFER_DST_BIT.
 * FlowUi adds color attachment and sampling usage. Transfer source and destination
 * are optional. Storage image usage is rejected. The device must support the format
 * and requested uses. Application code owns any private depth attachment.
 */
struct VulkanNativeViewportSettings {
	/** @brief Recording mode matching the callable signature. */
	VulkanViewportMode mode = VulkanViewportMode::InPass;
	/** @brief RGBA8 or BGRA8 UNORM or sRGB, or RGBA16 float. Undefined selects RGBA8 UNORM. */
	VkFormat colorFormat = VK_FORMAT_R8G8B8A8_UNORM;
	OutputContents outputContents = OutputContents::Clear; /**< How to initialize this slot. */
	OutputAccess initialAccess = OutputAccess::ColorAttachment; /**< Writable state granted on entry. */
	/** @brief Vulkan image uses needed by recording. */
	VkImageUsageFlags outputUsage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
	/** @brief Linear premultiplied RGBA in [0, 1], ignored with Discard. */
	std::array<float, 4> clearColor{0, 0, 0, 0};
};

/** @brief Capabilities of the checked live Vulkan window's provider. */
struct VulkanNativeViewportCapabilities {
	PixelExtent maximumExtent{}; /**< Upper bound in pixels, subject to format and usage support. */
	bool inPass = false; /**< Whether a managed color pass is available. */
	bool separatePass = false; /**< Whether separate recording is available. */
};

/** @brief The actual planned allocation and execution slot for one attempt. A slot is not a fence. */
struct ViewportTarget {
	VkExtent2D extent{}; /**< Actual target size in pixels. */
	uint64_t generation = 0; /**< Target allocation generation. */
	VkFormat colorFormat = VK_FORMAT_UNDEFINED; /**< Negotiated color attachment format. */
	VkSampleCountFlagBits samples = VK_SAMPLE_COUNT_1_BIT; /**< Sample count used by the target. */
	uint32_t frameSlot = 0; /**< Reusable execution slot. Use a receipt to establish completion. */
};

/**
 * @brief Read-only fragment sampling grant for one attempt.
 *
 * Use these handles only to record the matching attempt. FlowUi tracks the
 * publication through execution. Resolve it again for later attempts.
 */
struct SampledImage {
	VkImageView view = VK_NULL_HANDLE; /**< Non-null view for the selected publication. */
	VkSampler sampler = VK_NULL_HANDLE; /**< Matching sampler owned by FlowUi. */
	TextureHandle publication{}; /**< Logical texture identity. */
	PixelExtent extent{}; /**< Source dimensions in pixels. */
	uint64_t revision = 0; /**< Captured texture or atlas publication revision. */
	VkFormat format = VK_FORMAT_UNDEFINED; /**< Storage format of the sampled image. */
	/** @brief Required layout for the sampled descriptor. */
	VkImageLayout layout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
};

/** @brief Exact captured font atlas array with the layer addressing facts of this publication. */
struct SampledFontAtlas {
	SampledImage image{}; /**< Read-only array view and sampler for this attempt. */
	uint32_t layersUsed = 0; /**< Number of populated array layers. */
	uint32_t layersCapacity = 0; /**< Layer count of the allocated array. */
};

/** @brief Glyph geometry and atlas placement belonging to the exact sampled atlas publication. */
struct SampledFontGlyph {
	SampledFontAtlas atlas{}; /**< Exact array publication used by this glyph. */
	Font::GlyphData glyph{}; /**< Managed glyph metrics and atlas bounds. */
	uint32_t atlasLayer = 0; /**< Zero-based layer below layersUsed. */
	uint32_t sourceAtlasX = 0; /**< Horizontal offset of the face's source atlas in pixels. */
	uint32_t sourceAtlasY = 0; /**< Vertical offset of the face's source atlas in pixels. */
	uint32_t sourceAtlasHeight = 0; /**< Source height in pixels for converting glyph coordinates. */
	float distanceRange = 0; /**< Distance-field range in source pixels. */
};

namespace viewport_detail {
struct BorrowContext;
}

/**
 * @brief Resolve read-only inputs for the corresponding recording attempt.
 *
 * The context expires when preparation returns. Copy sampled handles into the
 * prepared value only for this attempt's recorder. Required lookup failures latch
 * and fail preparation even if the callback ignores the result.
 */
class PrepareContext {
public:
	/** @brief The preparation borrow cannot be copied. */
	PrepareContext(const PrepareContext&) = delete;
	/** @brief The active preparation context cannot be rebound. */
	PrepareContext& operator=(const PrepareContext&) = delete;
	/** @brief Resolve a required ready image. An absent key fails with ResourceNotFound. */
	[[nodiscard]] Result<SampledImage> sampledImage(ResourceKey key) noexcept;
	/** @brief Observe explicit absence without latching. An unready or invalid image is still an error. */
	[[nodiscard]] Result<std::optional<SampledImage>> trySampledImage(ResourceKey key) noexcept;
	/** @brief Borrow the exact array view and sampler of this attempt's captured font atlas. */
	[[nodiscard]] Result<SampledFontAtlas> sampledFontAtlas() noexcept;
	/** @brief Resolve a generation-checked glyph and its placement in the captured atlas. */
	[[nodiscard]] Result<SampledFontGlyph> sampledFontGlyph(
		const ManagedGlyphReference& glyph) noexcept;
	/** @brief Borrow a declared upstream viewport's planned, generation-checked color publication. */
	[[nodiscard]] Result<SampledImage> sampledViewport(ViewportImageSource source) noexcept;

	const VulkanResources& roots; /**< Borrowed device roots and enabled features. */
	const ViewportTarget target; /**< Selected target and slot for the matching recording callback. */
	/** @brief Receipt offered again during recording. Retain at most once per attempt. */
	const NativeUseReceipt useReceipt;

private:
	friend class FlowUi::detail::manager_storage::ViewportStorageController;
	PrepareContext(const VulkanResources& resources, ViewportTarget plannedTarget,
				   NativeUseReceipt receipt, viewport_detail::BorrowContext& borrows) noexcept
		: roots(resources), target(plannedTarget), useReceipt(receipt), borrows_(borrows) {}
	void latch(FlowUiError error) noexcept;
	viewport_detail::BorrowContext& borrows_;
	FlowUiError failure_{};
};

/**
 * @brief Record draw commands in a begun secondary buffer inside FlowUi's color pass.
 *
 * Inherit the pass and leave the buffer recording. FlowUi finishes and submits it.
 * The buffer expires on return. Retain useReceipt to track application assets.
 */
struct InPassContext {
	VkCommandBuffer commandBuffer = VK_NULL_HANDLE; /**< Borrowed secondary buffer. */
	ViewportTarget target{}; /**< Actual color format, dimensions and slot. */
	NativeUseReceipt useReceipt{}; /**< Receipt for this use, shared with preparation. */
};

/**
 * @brief Record separate passes into a begun primary buffer outside rendering.
 *
 * Close any pass you begin. Leave the buffer recording and report the last write
 * as an OutputBoundary. Attachment output requires a color attachment write and
 * compatible stages. Transfer output requires transfer destination usage, layout,
 * write access and a transfer-capable stage. FlowUi handles sampling transitions
 * and submission. Buffer, image and view borrows expire at callback return.
 */
struct RawViewportContext {
	VkCommandBuffer commandBuffer = VK_NULL_HANDLE; /**< Borrowed primary buffer. */
	VkImage outputImage = VK_NULL_HANDLE; /**< Writable color image. */
	VkImageView outputView = VK_NULL_HANDLE; /**< Corresponding attachment view. */
	ViewportTarget target{}; /**< Negotiated output and slot. */
	NativeUseReceipt useReceipt{}; /**< Receipt for this use, shared with preparation. */
	/** @brief Actual writable layout on entry. */
	VkImageLayout initialLayout = VK_IMAGE_LAYOUT_ATTACHMENT_OPTIMAL;
};

/**
 * @brief Borrow the live Vulkan device roots on the owning thread.
 *
 * A stale device or closed native admission fails. See ViewPortVulkanInterop
 * for the lifetime and ownership of the returned reference.
 */
[[nodiscard]] Result<std::reference_wrapper<const VulkanResources>>
getNativeResources(const ViewPortManager& manager) noexcept;
/** @brief Observe support for new Vulkan viewport registration on the selected live window. */
[[nodiscard]] Result<VulkanNativeViewportCapabilities>
nativeViewportCapabilities(const ViewPortManager& manager) noexcept;
/**
 * @brief Detach a createNativeViewport() registration on its owning thread.
 *
 * Success stops new attempts. Use pollNativeRetirement() on the returned receipt
 * before reclaiming assets used by this generation. Other users of the same assets
 * must retire independently. A missing key fails with ViewportNotFound.
 */
[[nodiscard]] Result<NativeRetirementReceipt>
detachNativeViewport(ViewPortManager& manager, ResourceKey key) noexcept;

namespace viewport_detail {
/**
 * @brief Internal adapter used by createNativeViewport() to own CPU callables.
 *
 * Application code supplies callables to the factory. Captured GPU handles remain
 * borrowed and the application tracks their retirement separately.
 */
class RecordingCallbacks {
public:
	/** @brief Dispose of callback storage without destroying borrowed GPU handles. */
	virtual ~RecordingCallbacks() = default;
	/** @brief Prepare the state for a single recording attempt. */
	[[nodiscard]] virtual Status prepare(PrepareContext&) noexcept = 0;
	/** @brief Dispatch an inherited-pass recorder. */
	[[nodiscard]] virtual Status record(const InPassContext&) noexcept = 0;
	/** @brief Dispatch a separate-pass recorder and obtain its output state. */
	[[nodiscard]] virtual Result<OutputBoundary> record(const RawViewportContext&) noexcept = 0;
};

/** @brief Internal registration of validated, owned callbacks for a live window. */
[[nodiscard]] Result<bool>
registerViewport(ViewPortManager& manager, ResourceKey key, const NativeViewportUiSettings& ui,
				 const VulkanNativeViewportSettings& native,
				 std::unique_ptr<RecordingCallbacks> callbacks) noexcept;

/** @brief Internal check for the exact nonthrowing recording result and arguments. */
template <typename Callback, typename Context, typename Return, typename... Prepared>
concept Recorder = requires(Callback& callback, const Context& context, const Prepared&... state) {
	{ std::invoke(callback, context, state...) } noexcept -> std::same_as<Return>;
};

/** @brief Check for a managed in-pass callback returning Status. */
template <typename Callback, typename... Prepared>
concept InPassRecorder = Recorder<Callback, InPassContext, Status, Prepared...>;

/** @brief Check for a raw callback returning a checked output boundary. */
template <typename Callback, typename... Prepared>
concept RawRecorder = Recorder<Callback, RawViewportContext, Result<OutputBoundary>, Prepared...>;

/** @brief Check the selected runtime mode against the supplied callable. */
template <typename Callback, typename... Prepared>
[[nodiscard]] bool supportsMode(VulkanViewportMode mode) noexcept {
	return (mode == VulkanViewportMode::InPass && InPassRecorder<Callback, Prepared...>) ||
		   (mode == VulkanViewportMode::SeparatePass && RawRecorder<Callback, Prepared...>);
}

/** @brief Report an incompatible recording context or missing prepared state. */
[[nodiscard]] inline FlowUiError wrongRecordMode() noexcept {
	return makeError(ErrorCode::ViewportConfigurationInvalid, ErrorSite::ViewportRecord);
}

/** @brief Internal deduction helper. Only checked preparation results expose a value. */
template <typename>
struct PreparedValue {};
/** @brief Extract the payload from a successful checked preparation result. */
template <typename Value>
struct PreparedValue<Result<Value>> {
	/** @brief Value held until the corresponding recording callback. */
	using type = Value;
};
/** @brief Deduce the stored value returned by the preparation callback. */
template <typename Prepare>
using PreparedFor = typename PreparedValue<std::invoke_result_t<Prepare&, PrepareContext&>>::type;
/** @brief Require a nonthrowing preparer and a trivially copyable, nonvoid result payload. */
template <typename Prepare>
concept Preparer = requires(Prepare& callback, PrepareContext& context) {
	typename PreparedFor<Prepare>;
	requires (!std::is_void_v<PreparedFor<Prepare>>);
	requires std::is_trivially_copyable_v<PreparedFor<Prepare>>;
	requires std::is_nothrow_move_constructible_v<PreparedFor<Prepare>>;
	{ std::invoke(callback, context) } noexcept -> std::same_as<Result<PreparedFor<Prepare>>>;
};

/** @brief Internal adapter retaining the callbacks and current prepared value. */
template <typename Record, typename Prepare = std::monostate, typename Prepared = std::monostate>
class Callbacks final : public RecordingCallbacks {
public:
	/** @brief Take ownership of recording and optional preparation callables. */
	Callbacks(Record record, Prepare prepare = {})
		: record_(std::move(record)), prepare_(std::move(prepare)) {}

	/** @brief Replace the previous attempt's state with the newly prepared value on success. */
	[[nodiscard]] Status prepare(PrepareContext& context) noexcept override {
		if constexpr (!std::same_as<Prepare, std::monostate>) {
			prepared_.reset();
			auto result = std::invoke(prepare_, context);
			if (!result)
				return unexpectedError(result.error());
			prepared_.emplace(std::move(*result));
		}
		return {};
	}

	/** @brief Invoke the matching in-pass callable with any prepared state. */
	[[nodiscard]] Status record(const InPassContext& context) noexcept override {
		return call<Status>(context);
	}

	/** @brief Invoke the matching raw callable and return its declared final boundary. */
	[[nodiscard]] Result<OutputBoundary> record(const RawViewportContext& context) noexcept override {
		return call<Result<OutputBoundary>>(context);
	}

private:
	template <typename Return, typename Context>
	[[nodiscard]] Return call(const Context& context) noexcept {
		if constexpr (std::same_as<Prepare, std::monostate>) {
			if constexpr (Recorder<Record, Context, Return>)
				return std::invoke(record_, context);
		} else if constexpr (Recorder<Record, Context, Return, Prepared>) {
			if (prepared_)
				return std::invoke(record_, context, std::as_const(*prepared_));
		}
		return unexpectedError(wrongRecordMode());
	}

	Record record_;
	[[no_unique_address]] Prepare prepare_;
	std::optional<Prepared> prepared_{};
};
} // namespace viewport_detail

/**
 * @brief Register an owned Vulkan recorder without a preparation callback.
 *
 * Call on the window's owning thread. Supply a valid nonthrowing callable matching
 * VulkanNativeViewportSettings::mode. InPass takes `const InPassContext&` and returns
 * exactly `Status`. SeparatePass takes `const RawViewportContext&` and returns exactly
 * `Result<OutputBoundary>`. Match output usage to the mode and initial access.
 * Keep captured references alive through the registration.
 *
 * Call registerNativeCleanup() before creating application-owned child
 * objects. During recording, retainNativeUse() on the context's useReceipt allows
 * pollNativeUse() to track the attempt. Check NativeUseSnapshot::retired() for
 * every use before reclaiming shared assets. Accepted and Uncertain still block
 * retirement. Call releaseNativeUse() when finished observing each receipt.
 * @return True on registration. A failed result reports a registration error.
 * Recording and receipt delivery occur later, when the output is demanded.
 */
template <typename Record>
	requires (viewport_detail::InPassRecorder<Record> || viewport_detail::RawRecorder<Record>)
[[nodiscard]] Result<bool> createNativeViewport(
	ViewPortManager& manager, ResourceKey key, const NativeViewportUiSettings& ui,
	const VulkanNativeViewportSettings& native, Record&& record) noexcept try {
	if (!viewport_detail::supportsMode<Record>(native.mode))
		return unexpectedError(makeError(ErrorCode::ViewportConfigurationInvalid,
										 ErrorSite::ViewportCreate));
	using Callbacks = viewport_detail::Callbacks<std::decay_t<Record>>;
	return viewport_detail::registerViewport(
		manager, key, ui, native, std::make_unique<Callbacks>(std::forward<Record>(record)));
} catch (...) {
	return unexpectedError(FlowUi::detail::currentExceptionError(ErrorSite::ViewportCreate));
}

/**
 * @brief Register owned preparation and recording callables for one native viewport.
 *
 * The nonthrowing preparer takes `PrepareContext&` and returns exactly
 * `Result<Value>`. Value must be nonvoid, trivially copyable and nothrow move
 * constructible. The adapter stores a successful value and passes it by const
 * reference as the second recording argument. Handles inside remain borrowed.
 * A preparation failure prevents recording.
 *
 * The nonthrowing recorder takes `const InPassContext&` and returns `Status`,
 * or takes `const RawViewportContext&` and returns `Result<OutputBoundary>`.
 * The chosen mode and usage must satisfy VulkanNativeViewportSettings.
 * The same receipt is offered during preparation and recording. Call retainNativeUse()
 * only once per receipt. Use pollNativeUse() and releaseNativeUse() for observation,
 * and registerNativeCleanup() for terminal cleanup. Every use must retire before
 * reclaiming shared assets.
 * @return True on registration, or a checked failure. No receipt is returned here.
 */
template <typename Prepare, typename Record>
	requires viewport_detail::Preparer<Prepare> &&
		(viewport_detail::InPassRecorder<Record, viewport_detail::PreparedFor<Prepare>> ||
		 viewport_detail::RawRecorder<Record, viewport_detail::PreparedFor<Prepare>>)
[[nodiscard]] Result<bool> createNativeViewport(
	ViewPortManager& manager, ResourceKey key, const NativeViewportUiSettings& ui,
	const VulkanNativeViewportSettings& native, Prepare&& prepare, Record&& record) noexcept try {
	using Prepared = viewport_detail::PreparedFor<Prepare>;
	if (!viewport_detail::supportsMode<Record, Prepared>(native.mode))
		return unexpectedError(makeError(ErrorCode::ViewportConfigurationInvalid,
										 ErrorSite::ViewportCreate));
	using Callbacks = viewport_detail::Callbacks<std::decay_t<Record>, std::decay_t<Prepare>, Prepared>;
	return viewport_detail::registerViewport(manager, key, ui, native,
		std::make_unique<Callbacks>(std::forward<Record>(record), std::forward<Prepare>(prepare)));
} catch (...) {
	return unexpectedError(FlowUi::detail::currentExceptionError(ErrorSite::ViewportCreate));
}

} // namespace vulkan

/**
 * @brief Configure a legacy Vulkan viewport and its declared resources.
 *
 * FollowLargestUiUse derives dimensions from UI demand. FixedPixels uses the
 * configured extent. Explicit production may request an extent under the same sizing
 * and limit policies. The registration copies the input and resource spans during
 * the call. Keep the referenced objects alive for all uses.
 */
struct VulkanViewportCreateInfo {
	/** @brief Common sizing, coordinate-system and clear settings. */
	ViewPortCreateInfo common{};
	/** @brief Storage format. Sampling must yield linear, premultiplied color.
	 * sRGB attachments encode linear shader output automatically. */
	VkFormat colorFormat = VK_FORMAT_R8G8B8A8_UNORM;
	/** @brief Runtime mode must match the supplied callback's exact callable contract. */
	VulkanViewportMode mode = VulkanViewportMode::InPass;
	/** @brief Additional output operations used by separate-pass commands. Sampling/color attachment are
	 * always included. */
	VkImageUsageFlags outputUsage =
		VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
	/** @brief Sampled inputs with non-null handles in the same storage domain. */
	std::span<const TextureRef> sampledInputs{};
	/** @brief Complete predeclared private registered asset uses for simple callbacks. */
	std::span<const NativeResourceUse> resourceUses{};
	/** @brief Explicit registered buffer/image ranges, including resources referenced through descriptors.
	 */
	std::span<const VulkanNativeResourceAccess> resourceAccesses{};
};

/** @brief Exact nonthrowing callback boundary for managed native in-pass drawing. */
template <typename Callback>
concept VulkanInPassCallbackConcept =
	requires(Callback& callback, const ViewPortRenderContext& context) {
		{ std::invoke(callback, context) } noexcept -> std::same_as<Status>;
	};
/** @brief Exact nonthrowing callback boundary for independent native pass sequences. */
template <typename Callback>
concept VulkanSeparatePassCallbackConcept =
	requires(Callback& callback, VulkanSeparatePassContext& context) {
		{
			std::invoke(callback, context)
		} noexcept -> std::same_as<Result<VulkanViewportPassResult>>;
	};

/** @brief Ownership trait for advanced legacy producers. Unrecognized types fail the check. */
template <typename Owner>
struct VulkanUniqueProducerOwner : std::false_type {};
/** @brief Recognize unique ownership, including a custom deleter. */
template <typename Producer, typename Deleter>
struct VulkanUniqueProducerOwner<std::unique_ptr<Producer, Deleter>> : std::true_type {};
/**
 * @brief Require a uniquely owned package with nonthrowing lifecycle methods.
 *
 * The package prepares before sealing, describes its complete uses and accesses,
 * records in the selected mode and receives a final CPU release notification.
 */
template <typename Owner>
concept VulkanAdvancedViewportOwnerConcept =
	VulkanUniqueProducerOwner<std::remove_cvref_t<Owner>>::value &&
	detail::renderer::NativeViewportProducerConcept<
		typename std::remove_cvref_t<Owner>::element_type, VulkanViewportApiTypes>;

/**
 * @brief Internal CPU adapter for owned callbacks and copied resource declarations.
 *
 * Applications register through vulkan::createNativeViewport() or the legacy
 * vulkan::createLegacyNativeViewport(). The adapter does not take ownership of
 * native objects referenced by the commands.
 */
class VulkanViewportProducer {
public:
	/** @brief Owned legacy recorder used within the managed color pass. */
	using InPassCallback = detail::renderer::OwnedViewportCallback<const ViewPortRenderContext>;
	/** @brief Owned legacy recorder returning the color output's final state. */
	using SeparatePassCallback =
		detail::renderer::OwnedViewportCallback<VulkanSeparatePassContext,
												Result<VulkanViewportPassResult>>;
	/**
	 * @brief Call release() once on an adopted advanced package before destroying it.
	 * The reason describes CPU registration lifetime. GPU uses retire separately.
	 */
	~VulkanViewportProducer() noexcept {
		if (advanced_)
			advanced_->release(releaseReason_);
	}
	/** @brief Mark a committed registration. Failed candidates retain RegistrationFailed. */
	void markRegistered() noexcept { releaseReason_ = NativeViewportReleaseReason::Removed; }
	/** @brief Record the final release reason for a closing window or lost device. */
	void setReleaseReason(NativeViewportReleaseReason reason) noexcept { releaseReason_ = reason; }
	/** @brief Read the reason that will be passed to the package at destruction. */
	[[nodiscard]] NativeViewportReleaseReason releaseReason() const noexcept {
		return releaseReason_;
	}
	/**
	 * @brief Build an internal recording adapter from validated settings and non-null callbacks.
	 * The caller transfers callback ownership. Allocation failure propagates to the
	 * registration boundary.
	 */
	[[nodiscard]] static std::unique_ptr<VulkanViewportProducer>
	createRaw(const vulkan::VulkanNativeViewportSettings& settings,
			  std::unique_ptr<vulkan::viewport_detail::RecordingCallbacks> callbacks) {
		auto producer = std::make_unique<VulkanViewportProducer>();
		producer->mode = settings.mode;
		producer->rawSettings_ = settings;
		producer->raw_ = std::move(callbacks);
		return producer;
	}
	/** @brief Borrow the recorder's settings, or return null for a legacy package. */
	[[nodiscard]] const vulkan::VulkanNativeViewportSettings* rawSettings() const noexcept {
		return raw_ ? &rawSettings_ : nullptr;
	}
	/** @brief Save the current target and receipt, then run the installed recorder's preparation. */
	[[nodiscard]] Status prepareRaw(vulkan::PrepareContext& context) noexcept {
		rawTarget_ = context.target;
		rawReceipt_ = context.useReceipt;
		return raw_->prepare(context);
	}
	/**
	 * @brief Create a legacy adapter for the selected recording mode.
	 *
	 * Supply a compatible nonthrowing callback or a non-null unique producer owner.
	 * A null package or incompatible mode fails before ownership transfer. Once moved
	 * into the adapter, an advanced package receives RegistrationFailed at destruction
	 * if registration never commits. The factory copies declarations before adoption.
	 */
	template <typename Callback>
	[[nodiscard]] static Result<std::unique_ptr<VulkanViewportProducer>>
	create(const VulkanViewportCreateInfo& info, Callback&& callback) noexcept try {
		if (info.mode != VulkanViewportMode::InPass &&
			info.mode != VulkanViewportMode::SeparatePass)
			return unexpectedError(
				makeError(ErrorCode::ViewportConfigurationInvalid, ErrorSite::ViewportCreate));
		auto producer = std::make_unique<VulkanViewportProducer>();
		producer->inputs.assign(info.sampledInputs.begin(), info.sampledInputs.end());
		producer->preparedInputs.reserve(producer->inputs.size());
		producer->declaredUses_.assign(info.resourceUses.begin(), info.resourceUses.end());
		producer->declaredAccesses_.assign(info.resourceAccesses.begin(),
										   info.resourceAccesses.end());
		if constexpr (VulkanAdvancedViewportOwnerConcept<Callback>) {
			using Package = typename std::remove_cvref_t<Callback>::element_type;
			if (!callback)
				return unexpectedError(
					makeError(ErrorCode::ViewportConfigurationInvalid, ErrorSite::ViewportCreate));
			const bool supportsInPass =
				requires(Package& package, const ViewPortRenderContext& context) {
					{ package.record(context) } noexcept -> std::same_as<Status>;
				};
			const bool supportsSeparatePass =
				requires(Package& package, VulkanSeparatePassContext& context) {
					{
						package.record(context)
					} noexcept -> std::same_as<Result<VulkanViewportPassResult>>;
				};
			if ((info.mode == VulkanViewportMode::InPass && !supportsInPass) ||
				(info.mode == VulkanViewportMode::SeparatePass && !supportsSeparatePass))
				return unexpectedError(
					makeError(ErrorCode::ViewportConfigurationInvalid, ErrorSite::ViewportCreate));
			producer->advanced_ = std::make_unique<AdvancedModel<std::remove_cvref_t<Callback>>>(
				std::forward<Callback>(callback));
		} else if (info.mode == VulkanViewportMode::InPass) {
			if constexpr (VulkanInPassCallbackConcept<std::remove_reference_t<Callback>>)
				producer->callback_ = InPassCallback::create(std::forward<Callback>(callback));
			else
				return unexpectedError(
					makeError(ErrorCode::ViewportConfigurationInvalid, ErrorSite::ViewportCreate));
		} else if (info.mode == VulkanViewportMode::SeparatePass) {
			if constexpr (VulkanSeparatePassCallbackConcept<std::remove_reference_t<Callback>>)
				producer->callback_ =
					SeparatePassCallback::create(std::forward<Callback>(callback));
			else
				return unexpectedError(
					makeError(ErrorCode::ViewportConfigurationInvalid, ErrorSite::ViewportCreate));
		} else
			return unexpectedError(
				makeError(ErrorCode::ViewportConfigurationInvalid, ErrorSite::ViewportCreate));
		producer->mode = info.mode;
		return producer;
	} catch (...) {
		return unexpectedError(detail::currentExceptionError(ErrorSite::ViewportCreate));
	}
	/** @brief Invoke only within the managed in-pass scope. */
	[[nodiscard]] Status record(const ViewPortRenderContext& context) noexcept {
		if (raw_)
			return raw_->record(vulkan::InPassContext{context.commandBuffer, rawTarget_, rawReceipt_});
		if (advanced_)
			return advanced_->record(context);
		auto* callback = std::get_if<InPassCallback>(&callback_);
		if (!callback || !*callback)
			return unexpectedError(
				makeError(ErrorCode::ViewportConfigurationInvalid, ErrorSite::ViewportRecord));
		return (*callback)(context);
	}
	/** @brief Invoke only outside a managed rendering pass. */
	[[nodiscard]] Result<VulkanViewportPassResult>
	record(VulkanSeparatePassContext& context) noexcept {
		if (raw_)
			return raw_->record(vulkan::RawViewportContext{
				context.commandBuffer, context.outputImage, context.outputView, rawTarget_,
				rawReceipt_, context.initialLayout});
		if (advanced_)
			return advanced_->record(context);
		auto* callback = std::get_if<SeparatePassCallback>(&callback_);
		if (!callback || !*callback)
			return unexpectedError(
				makeError(ErrorCode::ViewportConfigurationInvalid, ErrorSite::ViewportRecord));
		return (*callback)(context);
	}
	/** @brief Prepare an advanced package once per frozen output attempt. */
	[[nodiscard]] Status prepare(VulkanViewportPreparationContext& context,
								 uint64_t frameEpoch) noexcept try {
		if (preparedFrameEpoch_ == frameEpoch)
			return preparationStatus_;
		preparedFrameEpoch_ = frameEpoch;
		preparationStatus_ = advanced_ ? advanced_->prepare(context) : context.resources.status();
		if (preparationStatus_ && !context.resources.status())
			preparationStatus_ = context.resources.status();
		if (preparationStatus_ && advanced_) {
			const auto advancedUses = advanced_->describeUses();
			preparedUses_.clear();
			preparedUses_.reserve(declaredUses_.size() + advancedUses.size());
			preparedUses_.insert(preparedUses_.end(), declaredUses_.begin(), declaredUses_.end());
			for (const auto use : advancedUses) {
				const auto found = std::find_if(
					preparedUses_.begin(), preparedUses_.end(),
					[use](const auto& existing) noexcept {
						return existing.kind == use.kind &&
							   existing.packedHandle == use.packedHandle &&
							   existing.storageDomainIdentity == use.storageDomainIdentity &&
							   existing.graphicsDomainIdentity == use.graphicsDomainIdentity &&
							   existing.deviceEpoch == use.deviceEpoch;
					});
				if (found == preparedUses_.end())
					preparedUses_.emplace_back(use);
			}
			const auto accesses = advanced_->describeAccesses();
			preparedAccesses_.assign(declaredAccesses_.begin(), declaredAccesses_.end());
			preparedAccesses_.insert(preparedAccesses_.end(), accesses.begin(), accesses.end());
		}
		return preparationStatus_;
	} catch (...) {
		preparationStatus_ =
			unexpectedError(detail::currentExceptionError(ErrorSite::ViewportPrepare));
		return preparationStatus_;
	}
	/** @brief Declare every registered private group and dependency hidden from simple sampled inputs. */
	[[nodiscard]] std::span<const NativeResourceUse> describeUses() const noexcept {
		return advanced_ ? std::span<const NativeResourceUse>(preparedUses_)
						 : std::span<const NativeResourceUse>(declaredUses_);
	}
	/** @brief Frozen range/state declarations copied before storage sealing. */
	[[nodiscard]] std::span<const VulkanNativeResourceAccess> describeAccesses() const noexcept {
		return advanced_ ? std::span<const VulkanNativeResourceAccess>(preparedAccesses_)
						 : std::span<const VulkanNativeResourceAccess>(declaredAccesses_);
	}
	std::vector<TextureRef> inputs{}; /**< Logical sampled inputs copied from the registration. */
	/** @brief Producer identities corresponding to viewport-backed inputs. */
	std::vector<ViewportImageSource> viewportInputs{};
	/** @brief Views and samplers borrowed for this attempt. */
	std::vector<VulkanViewportSampledImage> preparedInputs{};
	VulkanViewportMode mode = VulkanViewportMode::InPass; /**< Mode checked against the selected recorder. */

private:
	struct AdvancedInterface {
		virtual ~AdvancedInterface() = default;
		[[nodiscard]] virtual Status prepare(VulkanViewportPreparationContext&) noexcept = 0;
		[[nodiscard]] virtual std::span<const NativeResourceUse> describeUses() const noexcept = 0;
		[[nodiscard]] virtual std::span<const VulkanNativeResourceAccess>
		describeAccesses() const noexcept = 0;
		[[nodiscard]] virtual Status record(const ViewPortRenderContext&) noexcept = 0;
		[[nodiscard]] virtual Result<VulkanViewportPassResult>
		record(VulkanSeparatePassContext&) noexcept = 0;
		virtual void release(NativeViewportReleaseReason) noexcept = 0;
	};
	template <typename Owner>
	struct AdvancedModel final : AdvancedInterface {
		explicit AdvancedModel(Owner&& owner) noexcept : owner_(std::move(owner)) {}
		[[nodiscard]] Status prepare(VulkanViewportPreparationContext& context) noexcept override {
			return owner_->prepare(context);
		}
		[[nodiscard]] std::span<const NativeResourceUse> describeUses() const noexcept override {
			return std::as_const(*owner_).describeUses();
		}
		[[nodiscard]] std::span<const VulkanNativeResourceAccess>
		describeAccesses() const noexcept override {
			return std::as_const(*owner_).describeAccesses();
		}
		[[nodiscard]] Status record(const ViewPortRenderContext& context) noexcept override {
			if constexpr (requires {
							  { owner_->record(context) } noexcept -> std::same_as<Status>;
						  })
				return owner_->record(context);
			else
				return unexpectedError(
					makeError(ErrorCode::ViewportConfigurationInvalid, ErrorSite::ViewportRecord));
		}
		[[nodiscard]] Result<VulkanViewportPassResult>
		record(VulkanSeparatePassContext& context) noexcept override {
			if constexpr (requires {
							  {
								  owner_->record(context)
							  } noexcept -> std::same_as<Result<VulkanViewportPassResult>>;
						  })
				return owner_->record(context);
			else
				return unexpectedError(
					makeError(ErrorCode::ViewportConfigurationInvalid, ErrorSite::ViewportRecord));
		}
		void release(NativeViewportReleaseReason reason) noexcept override {
			owner_->release(reason);
		}
		Owner owner_;
	};
	std::unique_ptr<AdvancedInterface> advanced_{};
	std::unique_ptr<vulkan::viewport_detail::RecordingCallbacks> raw_{};
	vulkan::VulkanNativeViewportSettings rawSettings_{};
	vulkan::ViewportTarget rawTarget_{};
	vulkan::NativeUseReceipt rawReceipt_{};
	std::vector<NativeResourceUse> declaredUses_{};
	std::vector<NativeResourceUse> preparedUses_{};
	std::vector<VulkanNativeResourceAccess> declaredAccesses_{}, preparedAccesses_{};
	Status preparationStatus_{};
	uint64_t preparedFrameEpoch_ = 0;
	NativeViewportReleaseReason releaseReason_ = NativeViewportReleaseReason::RegistrationFailed;
	std::variant<InPassCallback, SeparatePassCallback> callback_{};
};

/** @} */
} // namespace FlowUi

#endif

#if FLOWUI_CONFIG_VIEWPORT_INTEROP && FLOWUI_CONFIG_RENDERER_VULKAN
namespace FlowUi::vulkan {
namespace viewport_detail {
/** @brief Internal transfer of a prepared legacy adapter to the window registry. */
[[nodiscard]] Result<bool>
registerLegacyViewport(ViewPortManager& manager, ResourceKey key,
					   const VulkanViewportCreateInfo& info,
					   std::unique_ptr<VulkanViewportProducer> producer) noexcept;
}

/**
 * @ingroup flowui_viewport_manager
 * @brief Register a legacy in-pass callback, separate-pass callback or unique package.
 *
 * Use a live window on its owning thread with native viewport interop enabled.
 * A nonthrowing in-pass callback accepts `const ViewPortRenderContext&` and returns
 * Status. A nonthrowing separate-pass callback accepts `VulkanSeparatePassContext&`
 * and returns `Result<VulkanViewportPassResult>`. Advanced packages must match
 * VulkanAdvancedViewportOwnerConcept and be supplied as non-null unique owners.
 *
 * A rejected mode or null package fails before adoption. Once adopted, an advanced
 * package receives release() exactly once at adapter destruction, including on
 * registration failure. That callback ends CPU ownership. Registered resources
 * remain subject to storage retirement.
 * @return True on registration, or the creation or registration error.
 */
template <typename Producer>
[[nodiscard]] Result<bool>
createLegacyNativeViewport(ViewPortManager& manager, ResourceKey key,
						   const VulkanViewportCreateInfo& info, Producer&& producer) noexcept {
	static_assert(
		VulkanInPassCallbackConcept<std::remove_reference_t<Producer>> ||
			VulkanSeparatePassCallbackConcept<std::remove_reference_t<Producer>> ||
			VulkanAdvancedViewportOwnerConcept<Producer>,
		"Native producers must match a nonthrowing in-pass or separate-pass callback contract");
	auto owned = VulkanViewportProducer::create(info, std::forward<Producer>(producer));
	if (!owned)
		return unexpectedError(owned.error());
	return viewport_detail::registerLegacyViewport(manager, key, info, std::move(*owned));
}
} // namespace FlowUi::vulkan
#endif
