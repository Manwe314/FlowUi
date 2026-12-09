#pragma once

#include "FlowUi/Public/Core/configuration/BuildConfig.hpp"
#include "FlowUi/Public/Contracts/renderer/ViewportTypes.hpp"
#include "FlowUi/Public/Contracts/renderer/NativeViewportResources.hpp"

#if !defined(FLOWUI_INTERNAL_VIEWPORT_MANAGER)
#if !FLOWUI_VIEWPORT_INTEROP
#error "Vulkan viewport interop is disabled in this FlowUi build"
#endif
#if defined(FLOWUI_RENDERER_VULKAN) && !FLOWUI_RENDERER_VULKAN
#error "The Vulkan viewport extension requires the selected Vulkan renderer"
#endif
#endif

#if (FLOWUI_VIEWPORT_INTEROP && FLOWUI_RENDERER_VULKAN) || defined(FLOWUI_INTERNAL_VIEWPORT_MANAGER)

#include "FlowUi/Private/Core/errorManagement/ApiBoundary.hpp"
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

/** Native execution scope; both modes remain in FlowUi's submission/completion domain. */
enum class VulkanViewportMode : uint8_t { InPass, SeparatePass };
/** Native range identity. Every object is enclosed by a registered owner use. */
enum class VulkanNativeResourceKind : uint8_t { Buffer, Image };
enum class VulkanNativeAccessMode : uint8_t { Read, Write, ReadWrite };
/** Same-queue boundary; ownership transfers to foreign queues are outside this contract. */
struct VulkanNativeResourceState {
	VkPipelineStageFlags stages = VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT;
	VkAccessFlags access = 0;
	VkImageLayout layout = VK_IMAGE_LAYOUT_UNDEFINED;
	[[nodiscard]] constexpr bool
	operator==(const VulkanNativeResourceState&) const noexcept = default;
};
/** Complete admitted range and boundary states. FlowUi supplies initial->recording->final barriers.
 * Callback commands must return each resource to recordingState. Internal transitions are permitted
 * when restored before returning. Image ranges are explicit and never use REMAINING_* sentinels.
 */
struct VulkanNativeResourceAccess {
	NativeResourceUse owner{};
	VkBuffer buffer = VK_NULL_HANDLE;
	VkImage image = VK_NULL_HANDLE;
	VkDeviceSize offset = 0;
	VkDeviceSize size = 0;
	VkImageSubresourceRange subresources{};
	VulkanNativeResourceState initialState{};
	VulkanNativeResourceState recordingState{};
	VulkanNativeResourceState finalState{};
	VulkanNativeResourceKind kind = VulkanNativeResourceKind::Buffer;
	VulkanNativeAccessMode mode = VulkanNativeAccessMode::Read;
};
/** Prepared sampled publication, borrowed only for the synchronous native callback. */
struct VulkanViewportSampledImage {
	TextureHandle texture{};
	VkImageView imageView = VK_NULL_HANDLE;
	VkSampler sampler = VK_NULL_HANDLE;
	PixelExtent extent{};
};

/** @addtogroup flowui_viewport_manager
 * @{
 */

/**
 * @brief Vulkan handles exposed to viewport render callbacks.
 *
 * ViewPortVulkanInterop provides shared application Vulkan objects for custom
 * viewport render code. vulkan::getNativeResources() returns a checked
 * `Result<std::reference_wrapper<const ViewPortVulkanInterop>>`; after checking,
 * result->get() names the borrowed bundle as a normal const reference. The bundle
 * must not outlive the owning App/window, and copies still contain borrowed handles.
 * @warning The handles are owned by FlowUi's App runtime and must
 * not be destroyed by viewport callbacks.
 */
struct ViewPortVulkanInterop {
	/** @brief Vulkan instance owned by the FlowUi app. */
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
	/** Runtime graphics domain and device epoch. */
	uint64_t graphicsDomainIdentity = 0;
	uint64_t deviceEpoch = 0;
	/** Actual negotiated core features and queue properties, rather than physical-device support
	 * alone. */
	VkPhysicalDeviceFeatures enabledCoreFeatures{};
	VkQueueFlags graphicsQueueFlags = 0;
	bool dynamicRenderingEnabled = false;
	bool sampledImageArrayNonUniformIndexingEnabled = false;
};

/**
 * @brief Per-frame context passed to a viewport render callback.
 *
 * The callback records draw commands into commandBuffer for the current
 * viewport image. FlowUi owns the render pass setup, image transitions, and
 * final sampling layout; user code records the viewport contents. Context views and pointers are
 * borrowed for this synchronous callback only; do not retain or submit the
 * command buffer independently.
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
	/** Prepared and tracked sampled inputs; never retain the native handles after recording. */
	std::span<const VulkanViewportSampledImage> inputs{};
};

/** Native separate-pass scope: the primary command buffer is recording outside a rendering pass. */
struct VulkanSeparatePassContext {
	VkCommandBuffer commandBuffer = VK_NULL_HANDLE;
	VkImage outputImage = VK_NULL_HANDLE;
	VkImageView outputView = VK_NULL_HANDLE;
	VkExtent2D extent{};
	VkFormat colorFormat = VK_FORMAT_UNDEFINED;
	VkImageLayout initialLayout = VK_IMAGE_LAYOUT_ATTACHMENT_OPTIMAL;
	uint32_t frameIndex = 0;
	ResourceKey key{};
	const ViewPortVulkanInterop* vulkan = nullptr;
	std::span<const VulkanViewportSampledImage> inputs{};
};
/** Final boundary state declared by separate-pass commands before managed sampling. */
struct VulkanViewportPassResult {
	VkImageLayout finalLayout = VK_IMAGE_LAYOUT_ATTACHMENT_OPTIMAL;
	VkPipelineStageFlags finalStages = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
	VkAccessFlags finalAccess = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
};

/** Native preparation occurs before storage sealing; native recording receives the resulting frozen
 * inputs. */
struct VulkanViewportPreparationContext {
	ViewportMetrics metrics{};
	NativeResourceAccess& resources;
	const ViewPortVulkanInterop* vulkan = nullptr;
	std::span<const VulkanViewportSampledImage> inputs{};
};

/** Concrete public associated types for callback/producer contracts. */
struct VulkanViewportApiTypes {
	using InPassContext = ViewPortRenderContext;
	using SeparatePassContext = VulkanSeparatePassContext;
	using PassResult = VulkanViewportPassResult;
	using PreparationContext = VulkanViewportPreparationContext;
	using ReleaseReason = NativeViewportReleaseReason;
	using ResourceUse = NativeResourceUse;
	using ResourceAccess = VulkanNativeResourceAccess;
};

namespace detail::renderer {
/** Transitional Vulkan producer shape used only by the legacy viewport adapter. */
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

/** Device-level roots and the enabled features. Borrows confer no submission authority. */
using VulkanResources = ViewPortVulkanInterop;
/** Vulkan execution scope inside the selected provider's queue domain. */
using VulkanViewportMode = FlowUi::VulkanViewportMode;
/** Recorded access at the end of a raw callback, before FlowUi consumes the output. */
using OutputBoundary = VulkanViewportPassResult;

/** Policy for the color contents before a separate pass records. */
enum class OutputContents : uint8_t {
	/** FlowUi initializes the output with the configured clear color. */
	Clear,
	/** FlowUi loads the slot's previous color when available, or clears a fresh image. */
	Load,
	/** The application must fully define the output. FlowUi skips the managed clear/load pass. */
	Discard
};

/** First writable raw color boundary granted to a separate-pass callback. */
enum class OutputAccess : uint8_t { ColorAttachment, TransferDestination };

/** Vulkan policy for a single-sampled composable color output. The app owns any private depth. */
struct VulkanNativeViewportSettings {
	VulkanViewportMode mode = VulkanViewportMode::InPass;
	VkFormat colorFormat = VK_FORMAT_R8G8B8A8_UNORM;
	OutputContents outputContents = OutputContents::Clear;
	OutputAccess initialAccess = OutputAccess::ColorAttachment;
	VkImageUsageFlags outputUsage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
	std::array<float, 4> clearColor{0, 0, 0, 0};
};

/** Capabilities of the checked live Vulkan window's provider. */
struct VulkanNativeViewportCapabilities {
	PixelExtent maximumExtent{};
	bool inPass = false;
	bool separatePass = false;
};

/** The actual planned allocation and execution slot for one attempt. A slot is not a fence. */
struct ViewportTarget {
	VkExtent2D extent{};
	uint64_t generation = 0;
	VkFormat colorFormat = VK_FORMAT_UNDEFINED;
	VkSampleCountFlagBits samples = VK_SAMPLE_COUNT_1_BIT;
	uint32_t frameSlot = 0;
};

/** Read-only fragment sampling grant of a FlowUi texture in this attempt. */
struct SampledImage {
	VkImageView view = VK_NULL_HANDLE;
	VkSampler sampler = VK_NULL_HANDLE;
	TextureHandle publication{};
	PixelExtent extent{};
	uint64_t revision = 0;
	VkFormat format = VK_FORMAT_UNDEFINED;
	VkImageLayout layout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
};

/** Exact captured font atlas array with the layer addressing facts of this publication. */
struct SampledFontAtlas {
	SampledImage image{};
	uint32_t layersUsed = 0;
	uint32_t layersCapacity = 0;
};

/** Glyph geometry and atlas placement belonging to the exact sampled atlas publication. */
struct SampledFontGlyph {
	SampledFontAtlas atlas{};
	Font::GlyphData glyph{};
	uint32_t atlasLayer = 0;
	uint32_t sourceAtlasX = 0;
	uint32_t sourceAtlasY = 0;
	uint32_t sourceAtlasHeight = 0;
	float distanceRange = 0;
};

namespace viewport_detail {
struct BorrowContext;
}

/** Valid only during preparation. Required borrow errors fail the attempt even if ignored. */
class PrepareContext {
public:
	PrepareContext(const PrepareContext&) = delete;
	PrepareContext& operator=(const PrepareContext&) = delete;
	/** Resolve a required ready image from the owning App's image manager. */
	[[nodiscard]] Result<SampledImage> sampledImage(ResourceKey key) noexcept;
	/** Observe explicit absence without latching. An unready or invalid image is still an error. */
	[[nodiscard]] Result<std::optional<SampledImage>> trySampledImage(ResourceKey key) noexcept;
	/** Borrow the exact array view and sampler of this attempt's captured font atlas. */
	[[nodiscard]] Result<SampledFontAtlas> sampledFontAtlas() noexcept;
	/** Resolve a generation-checked glyph and its placement in the captured atlas. */
	[[nodiscard]] Result<SampledFontGlyph> sampledFontGlyph(
		const ManagedGlyphReference& glyph) noexcept;
	/** Borrow a declared upstream viewport's planned, generation-checked color publication. */
	[[nodiscard]] Result<SampledImage> sampledViewport(ViewportImageSource source) noexcept;

	const VulkanResources& roots;
	const ViewportTarget target;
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

/** Borrow of a begun inherited secondary command buffer in the managed color pass. */
struct InPassContext {
	VkCommandBuffer commandBuffer = VK_NULL_HANDLE;
	ViewportTarget target{};
	NativeUseReceipt useReceipt{};
};

/** Borrow of a begun primary command buffer outside rendering and its writable color output. */
struct RawViewportContext {
	VkCommandBuffer commandBuffer = VK_NULL_HANDLE;
	VkImage outputImage = VK_NULL_HANDLE;
	VkImageView outputView = VK_NULL_HANDLE;
	ViewportTarget target{};
	NativeUseReceipt useReceipt{};
	VkImageLayout initialLayout = VK_IMAGE_LAYOUT_ATTACHMENT_OPTIMAL;
};

/** Borrow the live selected Vulkan device and its enabled feature facts. */
[[nodiscard]] Result<std::reference_wrapper<const VulkanResources>>
getNativeResources(const ViewPortManager& manager) noexcept;
/** Observe support for new Vulkan viewport registration on the selected live window. */
[[nodiscard]] Result<VulkanNativeViewportCapabilities>
nativeViewportCapabilities(const ViewPortManager& manager) noexcept;
/** Stop new attempts and observe which existing uses can still reference app-owned assets. */
[[nodiscard]] Result<NativeRetirementReceipt>
detachNativeViewport(ViewPortManager& manager, ResourceKey key) noexcept;

namespace viewport_detail {
/** Owned CPU callables; all GPU handles captured or prepared by the app remain borrowed. */
class RecordingCallbacks {
public:
	virtual ~RecordingCallbacks() = default;
	[[nodiscard]] virtual Status prepare(PrepareContext&) noexcept = 0;
	[[nodiscard]] virtual Status record(const InPassContext&) noexcept = 0;
	[[nodiscard]] virtual Result<OutputBoundary> record(const RawViewportContext&) noexcept = 0;
};

[[nodiscard]] Result<bool>
registerViewport(ViewPortManager& manager, ResourceKey key, const NativeViewportUiSettings& ui,
				 const VulkanNativeViewportSettings& native,
				 std::unique_ptr<RecordingCallbacks> callbacks) noexcept;

template <typename Callback, typename Context, typename Return, typename... Prepared>
concept Recorder = requires(Callback& callback, const Context& context, const Prepared&... state) {
	{ std::invoke(callback, context, state...) } noexcept -> std::same_as<Return>;
};

template <typename Callback, typename... Prepared>
concept InPassRecorder = Recorder<Callback, InPassContext, Status, Prepared...>;

template <typename Callback, typename... Prepared>
concept RawRecorder = Recorder<Callback, RawViewportContext, Result<OutputBoundary>, Prepared...>;

template <typename Callback, typename... Prepared>
[[nodiscard]] bool supportsMode(VulkanViewportMode mode) noexcept {
	return (mode == VulkanViewportMode::InPass && InPassRecorder<Callback, Prepared...>) ||
		   (mode == VulkanViewportMode::SeparatePass && RawRecorder<Callback, Prepared...>);
}

[[nodiscard]] inline FlowUiError wrongRecordMode() noexcept {
	return makeError(ErrorCode::ViewportConfigurationInvalid, ErrorSite::ViewportRecord);
}

template <typename>
struct PreparedValue {};
template <typename Value>
struct PreparedValue<Result<Value>> {
	using type = Value;
};
template <typename Prepare>
using PreparedFor = typename PreparedValue<std::invoke_result_t<Prepare&, PrepareContext&>>::type;
template <typename Prepare>
concept Preparer = requires(Prepare& callback, PrepareContext& context) {
	typename PreparedFor<Prepare>;
	requires (!std::is_void_v<PreparedFor<Prepare>>);
	requires std::is_trivially_copyable_v<PreparedFor<Prepare>>;
	requires std::is_nothrow_move_constructible_v<PreparedFor<Prepare>>;
	{ std::invoke(callback, context) } noexcept -> std::same_as<Result<PreparedFor<Prepare>>>;
};

template <typename Record, typename Prepare = std::monostate, typename Prepared = std::monostate>
class Callbacks final : public RecordingCallbacks {
public:
	Callbacks(Record record, Prepare prepare = {})
		: record_(std::move(record)), prepare_(std::move(prepare)) {}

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

	[[nodiscard]] Status record(const InPassContext& context) noexcept override {
		return call<Status>(context);
	}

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

/** Register a recorder without custom preparation. Retain its receipt before using app assets. */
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

/** Register preparation and recording with a trivially copyable, borrowed prepared value. */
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
 * @brief Creation settings for a viewport render target.
 *
 * VulkanViewportCreateInfo controls the image format and clear behavior for a
 * viewport. The actual target size is selected by FlowUi from the UI image area
 * where the viewport texture is used.
 */
struct VulkanViewportCreateInfo {
	/** Common sizing, coordinate-system and clear settings. */
	ViewPortCreateInfo common{};
	/** Color storage format. Native commands must produce linear-premultiplied sampled color;
	 * sRGB attachments encode linear shader output automatically. */
	VkFormat colorFormat = VK_FORMAT_R8G8B8A8_UNORM;
	/** Runtime mode must match the supplied callback's exact callable contract. */
	VulkanViewportMode mode = VulkanViewportMode::InPass;
	/** Additional output operations used by separate-pass commands. Sampling/color attachment are
	 * always included. */
	VkImageUsageFlags outputUsage =
		VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
	/** Logical sampled inputs, copied and retained by the registration before publication. */
	std::span<const TextureRef> sampledInputs{};
	/** Complete predeclared private registered asset uses for simple callbacks. */
	std::span<const NativeResourceUse> resourceUses{};
	/** Explicit registered buffer/image ranges, including resources referenced through descriptors.
	 */
	std::span<const VulkanNativeResourceAccess> resourceAccesses{};
};

/** @} */

/** Exact nonthrowing callback boundary for managed native in-pass drawing. */
template <typename Callback>
concept VulkanInPassCallbackConcept =
	requires(Callback& callback, const ViewPortRenderContext& context) {
		{ std::invoke(callback, context) } noexcept -> std::same_as<Status>;
	};
/** Exact nonthrowing callback boundary for independent native pass sequences. */
template <typename Callback>
concept VulkanSeparatePassCallbackConcept =
	requires(Callback& callback, VulkanSeparatePassContext& context) {
		{
			std::invoke(callback, context)
		} noexcept -> std::same_as<Result<VulkanViewportPassResult>>;
	};

template <typename Owner>
struct VulkanUniqueProducerOwner : std::false_type {};
template <typename Producer, typename Deleter>
struct VulkanUniqueProducerOwner<std::unique_ptr<Producer, Deleter>> : std::true_type {};
/** Advanced packages have explicit unique CPU ownership. */
template <typename Owner>
concept VulkanAdvancedViewportOwnerConcept =
	VulkanUniqueProducerOwner<std::remove_cvref_t<Owner>>::value &&
	detail::renderer::NativeViewportProducerConcept<
		typename std::remove_cvref_t<Owner>::element_type, VulkanViewportApiTypes>;

/** Uniquely owned native callback plus copied resource declarations. */
class VulkanViewportProducer {
public:
	using InPassCallback = detail::renderer::OwnedViewportCallback<const ViewPortRenderContext>;
	using SeparatePassCallback =
		detail::renderer::OwnedViewportCallback<VulkanSeparatePassContext,
												Result<VulkanViewportPassResult>>;
	~VulkanViewportProducer() noexcept {
		if (advanced_)
			advanced_->release(releaseReason_);
	}
	/** Mark a committed CPU registration; failed candidates retain RegistrationFailed. */
	void markRegistered() noexcept { releaseReason_ = NativeViewportReleaseReason::Removed; }
	void setReleaseReason(NativeViewportReleaseReason reason) noexcept { releaseReason_ = reason; }
	[[nodiscard]] NativeViewportReleaseReason releaseReason() const noexcept {
		return releaseReason_;
	}
	[[nodiscard]] static std::unique_ptr<VulkanViewportProducer>
	createRaw(const vulkan::VulkanNativeViewportSettings& settings,
			  std::unique_ptr<vulkan::viewport_detail::RecordingCallbacks> callbacks) {
		auto producer = std::make_unique<VulkanViewportProducer>();
		producer->mode = settings.mode;
		producer->rawSettings_ = settings;
		producer->raw_ = std::move(callbacks);
		return producer;
	}
	[[nodiscard]] const vulkan::VulkanNativeViewportSettings* rawSettings() const noexcept {
		return raw_ ? &rawSettings_ : nullptr;
	}
	[[nodiscard]] Status prepareRaw(vulkan::PrepareContext& context) noexcept {
		rawTarget_ = context.target;
		rawReceipt_ = context.useReceipt;
		return raw_->prepare(context);
	}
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
	/** Invoke only within the managed in-pass scope. */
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
	/** Invoke only outside a managed rendering pass. */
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
	/** Prepare an advanced package once per frozen output attempt. */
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
	/** Declare every registered private group and dependency hidden from simple sampled inputs. */
	[[nodiscard]] std::span<const NativeResourceUse> describeUses() const noexcept {
		return advanced_ ? std::span<const NativeResourceUse>(preparedUses_)
						 : std::span<const NativeResourceUse>(declaredUses_);
	}
	/** Frozen range/state declarations copied before storage sealing. */
	[[nodiscard]] std::span<const VulkanNativeResourceAccess> describeAccesses() const noexcept {
		return advanced_ ? std::span<const VulkanNativeResourceAccess>(preparedAccesses_)
						 : std::span<const VulkanNativeResourceAccess>(declaredAccesses_);
	}
	std::vector<TextureRef> inputs{};
	std::vector<ViewportImageSource> viewportInputs{};
	std::vector<VulkanViewportSampledImage> preparedInputs{};
	VulkanViewportMode mode = VulkanViewportMode::InPass;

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

} // namespace FlowUi

#endif

#if FLOWUI_VIEWPORT_INTEROP && FLOWUI_RENDERER_VULKAN
namespace FlowUi::vulkan {
namespace viewport_detail {
[[nodiscard]] Result<bool>
registerLegacyViewport(ViewPortManager& manager, ResourceKey key,
					   const VulkanViewportCreateInfo& info,
					   std::unique_ptr<VulkanViewportProducer> producer) noexcept;
}

/** Transitional adapter for the Vulkan-only owner-adoption API. */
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
