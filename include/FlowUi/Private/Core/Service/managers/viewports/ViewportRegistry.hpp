#pragma once
#include "FlowUi/Private/Core/Runtime/renderPreparation/CommonViewportCompiler.hpp"
#include "FlowUi/Private/Core/Service/managers/viewports/ViewportFrameInput.hpp"
#include "FlowUi/Private/Contracts/renderer/RendererViewportConcept.hpp"
#include "FlowUi/Private/Core/BootStrap/providerSelection/renderer/RendererViewportTypesSelection.hpp"
#include "FlowUi/Private/Core/BootStrap/providerSelection/storage/StorageSystemSelection.hpp"
#include "FlowUi/Public/Core/Service/managers/ViewPortManager.hpp"
#include <algorithm>
#include <array>
#include <memory>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

namespace FlowUi::detail::renderer {
/** Sole owner of an opaque callback binding created and interpreted by the selected provider. */
class NativeViewportBinding {
public:
	/** Erase the provider type without allocating or transferring application GPU objects. */
	template <typename Producer>
	[[nodiscard]] static NativeViewportBinding take(std::unique_ptr<Producer> producer) noexcept {
		NativeViewportBinding binding;
		if (producer) {
			binding.owner_ = decltype(owner_){producer.release(), [](void* payload) noexcept {
				std::default_delete<Producer>{}(static_cast<Producer*>(payload));
			}};
			binding.type_ = &typeIdentity<Producer>;
#if FLOWUI_CONFIG_DEV_MODE && FLOWUI_CONFIG_DEV_MEMORY_LEVEL >= 2
			binding.devOwnedBytes_ = sizeof(Producer);
#endif
		}
		return binding;
	}

	/** Recover the binding only for the exact provider payload type. */
	template <typename Producer>
	[[nodiscard]] Producer* get() noexcept {
		return type_ == &typeIdentity<Producer> ? static_cast<Producer*>(owner_.get()) : nullptr;
	}
	/** Observe the binding without mutating its provider payload. */
	template <typename Producer>
	[[nodiscard]] const Producer* get() const noexcept {
		return type_ == &typeIdentity<Producer> ? static_cast<const Producer*>(owner_.get()) : nullptr;
	}
	/** Whether this registration owns an installed native callback. */
	[[nodiscard]] explicit operator bool() const noexcept { return bool(owner_); }
#if FLOWUI_CONFIG_DEV_MODE && FLOWUI_CONFIG_DEV_MEMORY_LEVEL >= 2
	/** Size of the allocation containing the erased callback. */
	[[nodiscard]] std::size_t devOwnedBytes() const noexcept {
		return owner_ ? devOwnedBytes_ : 0u;
	}
#endif

private:
	template <typename Producer> static constexpr unsigned char typeIdentity = 0;
	std::unique_ptr<void, void (*)(void*) noexcept> owner_{nullptr, nullptr};
	const void* type_ = nullptr;
#if FLOWUI_CONFIG_DEV_MODE && FLOWUI_CONFIG_DEV_MEMORY_LEVEL >= 2
	std::size_t devOwnedBytes_ = 0u;
#endif
};
} // namespace FlowUi::detail::renderer

namespace FlowUi::detail::manager_storage {
class ViewportRegistry;
using ViewportImageResource = renderer::ActiveViewportTypes::ImageResource;
using ViewportFrameCommands = renderer::ActiveViewportTypes::FrameCommands;
using ViewportTargetGeneration = renderer::ActiveViewportTypes::TargetGeneration;
#if FLOWUI_CONFIG_DEV_MODE
using ViewportDevCapture = renderer::ActiveViewportTypes::DevCapture;
#endif
struct ViewportFacadeState {
	storage::ActiveStorageSystem* storage = nullptr;
	ViewportRegistry* registry = nullptr;
	const bool* preparing = nullptr;
	WindowId window = InvalidWindowId;
	ViewportId id{};
	std::vector<ViewportId> inputs{};
	ResourceKey key{};
	TextureHandle texture{};
	int32_t width = 0;
	int32_t height = 0;
	storage::PixelFormat colorFormat = storage::PixelFormat::Rgba8Srgb;
	storage::ImageUsage extraUsage = storage::ImageUsage::None;
	std::array<float, 4> clearColor{0.0f, 0.0f, 0.0f, 0.0f};
	bool clearEveryFrame = true;
	renderer::NativeViewportBinding nativeBinding{};
	renderer::OwnedCommonViewportCallback prepareCallback{};
	std::unique_ptr<renderer::TypedViewportCallbackOwner> typedCallback{};
	ViewportCamera camera{};
	ViewportWorldYAxis worldYAxis = ViewportWorldYAxis::Down;
	bool enableTextLayout = true;
	ViewportView view{};
	LogicalExtent2D logicalExtent{};
	uint64_t configurationRevision = 1;
	uint64_t targetGeneration = 0;
	uint64_t acceptedRevision = 0;
	PixelExtent fixedExtent{};
	PixelExtent maximumExtent{};
	ViewportSizingPolicy sizingPolicy = ViewportSizingPolicy::FollowLargestUiUse;
	ViewportLimitPolicy limitPolicy = ViewportLimitPolicy::Reject;
	bool native = false;
};

enum class ViewportRecordFlag : uint8_t {
	referenced_this_frame = 1u << 0,
#if FLOWUI_CONFIG_DEV_MODE
	capture_requested = 1u << 1,
	capture_failed = 1u << 2,
	capture_release_requested = 1u << 3,
#endif
};

struct ViewportRecord {
	std::vector<ViewportImageOccurrence> occurrences{};
	std::unique_ptr<renderer::ViewportPayloadOwner> framePayload{};
	const struct ViewportProductionInput* productionInput = nullptr;
	uint64_t declarationEpoch = 0;
#if FLOWUI_CONFIG_DEV_MODE
	uint32_t payloadSupplier = 0;
	bool reportedDuplicatePayload = false;
#endif
	ViewportFacadeState state{};
	ViewPort* facadeAddress = nullptr;
	ViewportTargetGeneration active{};
	/** Prior registration retained until acceptance, or restored on proven cancellation. */
	ViewportTargetGeneration previousTargets{};
	bool preservePreviousTargets = false;
	renderer::CommonViewportCompiler commonCompiler{};
	std::unique_ptr<renderer::ActiveViewportTypes::Encoder> commonRenderer{};
	std::optional<render::FinalizedRenderPacket> commonPacket{};
	render::PacketTarget commonTarget{};
	renderer::ActiveViewportTypes::PreparedFrame commonPrepared{};
	bool commonPreparedValid = false;
	uint8_t planningVisit = 0;
#if FLOWUI_CONFIG_DEV_MODE
	ViewportDevCapture pending_capture{}, published_capture{};
#endif
#if FLOWUI_CONFIG_AGENTIC_WORKFLOW
	uint64_t agentic_next_content_revision = 1;
#endif
	uint32_t desiredWidth = 1;
	uint32_t desiredHeight = 1;
	uint32_t resizeHysteresisPixels = 4u;
	EnumFlags<ViewportRecordFlag> flags{};
};

struct RetiredViewportGeneration {
	ViewportTargetGeneration targets{};
	bool referencesReleased = false;
};
struct ViewportTextureOwner {
	ViewportId producer{};
	uint32_t frameSlot = 0;
};
struct ViewportOccurrenceDeclaration {
	ViewportRecord* producer = nullptr;
	TextureRef* texture = nullptr;
	ViewportPresentation presentation{};
	uint32_t occurrence = 0;
	bool emitted = false;
};
struct ViewportProductionInput {
	std::unique_ptr<renderer::ViewportPayloadOwner> payload{};
	ViewportCamera camera{};
	ViewportView legacyView{};
	LogicalExtent2D logicalExtent{};
	std::array<float, 4> clearColor{};
	uint64_t configurationRevision = 0;
	ViewportId producer{};
};
struct ViewportProductionRecord {
	std::vector<ViewportProductionInput> inputs{};
	ViewportProductionTicket ticket{};
	ViewportProductionSnapshot snapshot{};
	PixelExtent requestedExtent{};
	uint64_t attemptEpoch = 0;
	uint64_t plannedGeneration = 0;
	bool isolated = false;
};

/** Shared CPU registry, demand graph, publication identities and callback ownership. */
class ViewportRegistry {
public:
	ViewportRegistry(storage::ActiveStorageSystem& storageSystem, WindowId window,
					 uint32_t frameCount);
	~ViewportRegistry() noexcept;
	bool preparing = false;
	bool planningActive = false;
	bool declarationsOpen = false;
	uint64_t declarationEpoch = 0;
	std::vector<ViewportRecord*> declarations{};
	std::vector<ViewportOccurrenceDeclaration> occurrenceDeclarations{};
	std::vector<ViewportRecord*> demandRoots{};
	std::vector<ViewportRect> occurrenceClipStack{};
	viewport_input::ViewportFrameInput viewportInput{};
	uint64_t planningGeneration = 0;
	PixelExtent maximumExtent{16384, 16384};
	uint64_t nextProductionId = 1;
	uint64_t nextProductionRequestId = 1;
	uint64_t selectedOffscreenProduction = 0;
	uint64_t offscreenProductionCursor = 0;
	bool selectedOffscreenIsolated = false;
	std::vector<ViewportProductionRecord> productions{};
	::FlowUi::detail::MemoryDemandPeaks capacity_demand{};
	storage::ActiveStorageSystem* storage = nullptr;
	WindowId window = InvalidWindowId;
	uint32_t framesInFlight = 1;
	uint32_t currentFrameIndex = 0;
	uint64_t currentFrameEpoch = 0;
	uint64_t nextGeneration = 1;
	storage::SamplerHandle sampler{};
	std::unordered_map<uint64_t, ViewportRecord> records{};
	std::unordered_map<uint64_t, ViewPort> facades{};
	std::unordered_map<uint64_t, ViewportTextureOwner> textureOwners{};
	std::vector<RetiredViewportGeneration> retired{};
	std::vector<TextureHandle> commonTextures{};
	std::vector<ViewportRecord*> recordSlots{nullptr};
	std::vector<uint32_t> slotGenerations{0}, freeRecordSlots{};
	std::vector<ViewportRecord*> recordOrder{};
#if FLOWUI_CONFIG_DEV_MODE
	std::vector<ViewportDevCapture> retired_dev_captures{};
#endif
	/** Pending isolated requests own the topology and invocation state of their dependency closures. */
	[[nodiscard]] bool productionLocks(ViewportId producer) const noexcept;
};
} // namespace FlowUi::detail::manager_storage
