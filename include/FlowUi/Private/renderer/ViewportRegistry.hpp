#pragma once
#include "FlowUi/Private/renderer/CommonViewportCompiler.hpp"
#include "FlowUi/Private/renderer/RendererViewportTypesSelection.hpp"
#include "FlowUi/Private/storageSystem/StorageSystemSelection.hpp"
#include "FlowUi/Public/managers/ViewPortManager.hpp"
#include <algorithm>
#include <array>
#include <memory>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>
namespace FlowUi::detail::renderer {
/** Neutral target properties negotiated before native allocation. */
struct ViewportOutputConfiguration {
	storage::PixelFormat format = storage::PixelFormat::Rgba8Srgb;
	storage::ImageUsage extraUsage = storage::ImageUsage::None;
	bool native = false;
};
} // namespace FlowUi::detail::renderer
namespace FlowUi::detail::manager_storage {
class ViewportRegistry;
using ViewportImageResource = renderer::ActiveViewportTypes::ImageResource;
using ViewportFrameCommands = renderer::ActiveViewportTypes::FrameCommands;
using ViewportTargetGeneration = renderer::ActiveViewportTypes::TargetGeneration;
#if FLOW_UI_DEV_MODE
using ViewportDevCapture = renderer::ActiveViewportTypes::DevCapture;
#endif
struct ViewportFacadeState {
	storage::ActiveStorageSystem* storage = nullptr;
	ViewportRegistry* registry = nullptr;
	const bool* preparing = nullptr;
	WindowId window = InvalidWindowId;
	ViewportId id{};
	std::vector<ViewportId> inputs{};
	std::string key{};
	TextureHandle texture{};
	int32_t width = 0;
	int32_t height = 0;
	storage::PixelFormat colorFormat = storage::PixelFormat::Rgba8Srgb;
	storage::ImageUsage extraUsage = storage::ImageUsage::None;
	std::array<float, 4> clearColor{0.0f, 0.0f, 0.0f, 0.0f};
	bool clearEveryFrame = true;
	std::unique_ptr<NativeViewportProducer> nativeProducer{};
	renderer::OwnedCommonViewportCallback prepareCallback{};
	ViewportView view{};
	LogicalExtent2D logicalExtent{};
	uint64_t configurationRevision = 1;
	uint64_t targetGeneration = 0;
	uint64_t acceptedRevision = 0;
	PixelExtent fixedExtent{};
	ViewportSizingPolicy sizingPolicy = ViewportSizingPolicy::FollowLargestUiUse;
	ViewportLimitPolicy limitPolicy = ViewportLimitPolicy::Reject;
	bool native = false;
};

enum class ViewportRecordFlag : uint8_t {
	referenced_this_frame = 1u << 0,
#if FLOW_UI_DEV_MODE
	capture_requested = 1u << 1,
	capture_failed = 1u << 2,
	capture_release_requested = 1u << 3,
#endif
};

struct ViewportRecord {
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
#if FLOW_UI_DEV_MODE
	ViewportDevCapture pending_capture{}, published_capture{};
#endif
#if FLOW_UI_AGENTIC_WORKFLOW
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
	std::string key{};
	uint32_t frameSlot = 0;
};
struct ViewportProductionRecord {
	ViewportProductionTicket ticket{};
	ViewportProductionSnapshot snapshot{};
	PixelExtent requestedExtent{};
	uint64_t attemptEpoch = 0;
	uint64_t plannedGeneration = 0;
};

/** Shared CPU registry, demand graph, publication identities and callback ownership. */
class ViewportRegistry {
public:
	ViewportRegistry(storage::ActiveStorageSystem& storageSystem, WindowId window,
					 uint32_t frameCount);
	~ViewportRegistry() noexcept;
	bool preparing = false;
	bool planningActive = false;
	uint64_t planningGeneration = 0;
	PixelExtent maximumExtent{16384, 16384};
	uint64_t nextProductionId = 1;
	std::vector<ViewportProductionRecord> productions{};
	::FlowUi::detail::MemoryDemandPeaks capacity_demand{};
	storage::ActiveStorageSystem* storage = nullptr;
	WindowId window = InvalidWindowId;
	uint32_t framesInFlight = 1;
	uint32_t currentFrameIndex = 0;
	uint64_t currentFrameEpoch = 0;
	uint64_t nextGeneration = 1;
	storage::SamplerHandle sampler{};
	std::unordered_map<std::string, ViewportRecord> records{};
	std::unordered_map<std::string, ViewPort> facades{};
	std::unordered_map<uint64_t, ViewportTextureOwner> textureOwners{};
	std::vector<RetiredViewportGeneration> retired{};
	std::vector<TextureHandle> commonTextures{};
	std::vector<ViewportRecord*> recordSlots{nullptr};
	std::vector<uint32_t> slotGenerations{0}, freeRecordSlots{};
	std::vector<ViewportRecord*> recordOrder{};
#if FLOW_UI_DEV_MODE
	std::vector<ViewportDevCapture> retired_dev_captures{};
#endif
};
} // namespace FlowUi::detail::manager_storage
