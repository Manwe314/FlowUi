#pragma once

#include "FlowUi/Private/Core/Runtime/input/InputState.hpp"
#include "FlowUi/Public/Core/UserInterface/UiTypes.hpp"

#include <optional>
#include <span>
#include <vector>

namespace FlowUi::detail::manager_storage {

/** Window-local declarations and one primary gesture. Geometry stays in Clay. */
class PointerInteraction {
public:
	using Declaration = PointerDeclaration;
	void begin(const input::InputState* source, float inverseScale, bool suppressPrimary);
	void reset() noexcept;
	void declare(uint32_t clayId, uint64_t identity, PointerPolicy policy, Declaration kind,
				 bool skipEvents = false);
	[[nodiscard]] std::optional<Clay_Vector2> firstPress(const FrameInput& frame) const noexcept;
	void resolve(WindowId window, const FrameInput& frame, bool popupSuppressed,
				 uint32_t suppressedAnchor, InteractionSnapshot& current);
#if FLOWUI_CONFIG_DEV_MODE && FLOWUI_CONFIG_DEV_MEMORY_LEVEL >= 2
	void accumulateDevMemory(devSystems::DevContainerMemoryAccumulator& memory) const noexcept;
#endif
	[[nodiscard]] bool pressBlocked() const noexcept { return blocked_; }

private:
	struct Target {
		uint64_t identity;
		uint32_t clayId;
		PointerPolicy policy;
		Declaration kind;
		bool skipEvents;
		bool ambiguous;
	};
	struct Recipient {
		uint64_t identity;
		uint32_t clayId;
		PointerResponse response;
	};
	[[nodiscard]] size_t slot(uint32_t clayId) const noexcept;
	[[nodiscard]] const Target* find(uint32_t clayId) const noexcept;
	void prepareTargets(WindowId window);
	[[nodiscard]] bool hasAmbiguousChild(uint32_t clayId) const noexcept;
	void pick(Clay_Vector2 point, InteractionSnapshot* hover, bool primary,
			  uint32_t suppressedAnchor);
	[[nodiscard]] Clay_Vector2 position(const input::PointerSample& sample) const noexcept;

	std::vector<Target> targets_;
	std::vector<uint32_t> indices_;
	std::vector<Recipient> captured_;
	std::vector<Recipient> primaryHits_;
	std::vector<int32_t> traversal_;
	std::vector<uint32_t> hits_;
	std::span<const input::PointerObservation> events_{};
	input::PointerSample source_{};
	float inverseScale_ = 1;
	bool ordered_ = false;
	bool synthetic_ = false;
	bool suppressed_ = false;
	bool wasDown_ = false;
	bool blocked_ = false;
	bool active_ = false;
	bool ambiguous_ = false;
};

/** Read the completed forest without mutating Clay's pointer state or invoking raw callbacks. */
[[nodiscard]] Status collectPointerHits(Clay_Vector2 point, std::vector<int32_t>& traversal,
										std::vector<uint32_t>& hits, bool& rootCaptured) noexcept;
/** Test whether this ID still has geometry in the completed layout. */
[[nodiscard]] bool hasPointerElement(uint32_t id) noexcept;
/** Clear a native pointer that no longer belongs to this window. */
void clearClayPointer() noexcept;

} // namespace FlowUi::detail::manager_storage
