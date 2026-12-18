#pragma once

#include "FlowUi/Private/Core/Runtime/input/InputState.hpp"
#include "FlowUi/Public/Contracts/renderer/ViewportTypes.hpp"

#include <vector>

namespace FlowUi::detail::viewport_input {

/** Read-only snapshot of Clay's hit regions in tree order. */
struct ClayHitRegion {
	ViewportRect bounds{};
	ViewportRect clip{};
	uint32_t occurrence = 0;
	bool clipped = false;
};

struct ClayHitRoot {
	size_t first = 0;
	size_t count = 0;
	bool captures = false;
};

struct ClayHitSnapshot {
	std::vector<ClayHitRegion> regions{};
	std::vector<ClayHitRoot> roots{};
};

/** Copy final input geometry from the currently selected Clay context. */
[[nodiscard]] Status captureClayHits(ClayHitSnapshot& destination,
									 std::vector<int32_t>& traversal) noexcept;

/** Pointer routing uses the accepted window snapshot; candidate observations are read-only. */
class ViewportFrameInput final {
public:
	/** Begin an interactive UI frame and route the ordered event batch. */
	[[nodiscard]] Status begin(const input::InputState& source, float uiScaleInverse,
							   float scrollSensitivity, bool shiftScroll, bool focused,
							   bool suppressPrimary, uint32_t suppressedAnchor) noexcept;
	/** Observe a producer while constructing its typed preparation context. */
	[[nodiscard]] Result<renderer::ViewportContextInput>
	stage(ViewportId producer, const ViewportCameraSnapshot& camera, uint64_t contentRevision,
		  std::span<const ViewportImageOccurrence> occurrences) noexcept;
	/** Observe the events that were routed to an accepted occurrence before UI build. */
	[[nodiscard]] ViewportInputSnapshot input(ViewportId producer,
											 uint32_t occurrence) const noexcept;
	/** Promote candidate geometry only after the visible submission is accepted. */
	void commit() noexcept;
	/** Drop an unaccepted layout without invalidating the previously accepted layout. */
	void discard() noexcept;
#if FLOWUI_CONFIG_DEV_MODE && FLOWUI_CONFIG_DEV_MEMORY_LEVEL >= 2
	/** Add owned hit geometry, pointer routes and event backing to the window's viewport sample. */
	void accumulateDevMemory(devSystems::DevContainerMemoryAccumulator& memory) const noexcept;
#endif

private:
	struct Occurrence {
		ViewportCameraSnapshot camera{};
		ViewportImageOccurrence image{};
		uint64_t contentRevision = 0;
		ViewportId producer{};
	};
	struct Capture {
		Occurrence presented{};
		input::PointerSample last{};
		float scaleInverse = 1;
		PointerButton button = PointerButton::Primary;
	};
	using Occurrences = std::vector<Occurrence>;
	[[nodiscard]] static std::optional<ViewportMappedPosition>
	map(const Occurrence& occurrence, Point2D point, bool windowInside) noexcept;
	[[nodiscard]] const Occurrence* accepted(ViewportId producer, uint32_t occurrence) const noexcept;
	[[nodiscard]] const Occurrence* hit(Point2D point) const noexcept;
	[[nodiscard]] bool candidateHit(uint32_t occurrence, Point2D point) const noexcept;
	[[nodiscard]] bool captured(ViewportId producer, uint32_t occurrence,
								const ViewportPointerIdentity& pointer) const noexcept;
	[[nodiscard]] Status emit(const Occurrence& occurrence, input::PointerObservation observation,
							  float uiScaleInverse, float scrollScale, bool shiftScroll) noexcept;
	[[nodiscard]] Status route(input::PointerObservation observation, float uiScaleInverse,
							   float scrollScale, bool shiftScroll, bool focused,
							   bool suppressPrimary, uint32_t suppressedAnchor);
	[[nodiscard]] Status cancel(const Capture& capture, float uiScaleInverse) noexcept;

	ClayHitSnapshot acceptedHits_{};
	ClayHitSnapshot candidateHits_{};
	Occurrences accepted_{};
	Occurrences candidate_{};
	std::vector<Capture> captures_{};
	std::vector<input::PointerSample> pointers_{};
	std::vector<int32_t> traversal_{};
	std::vector<ViewportPointerEvent> events_{};
	std::vector<ViewportPointerEvent> stageEvents_{};
	std::vector<ViewportPointerState> presentedPointers_{};
	std::vector<ViewportPointerState> stagePointers_{};
	uint64_t nextSequence_ = 1;
	float frameScaleInverse_ = 1;
	float acceptedScaleInverse_ = 1;
	bool capturedClay_ = false;
	bool synthetic_ = false;
};

} // namespace FlowUi::detail::viewport_input
