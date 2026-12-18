#pragma once

#include "FlowUi/Public/Contracts/renderer/GraphicsTypes.hpp"
#include "FlowUi/Public/Core/BootStrap/configuration/RendererConfig.hpp"
#include "FlowUi/Public/Core/Service/errorManagement/Result.hpp"

#include <array>
#include <cstdint>
#include <utility>

namespace FlowUi::detail::renderer {

inline constexpr std::uint32_t rendererServiceContractRevision = 6;

/** Observable lifetime of the selected graphics domain. */
enum class RendererDomainState : std::uint8_t {
	Uninitialized,
	Initializing,
	Ready,
	Draining,
	Lost,
	Destroyed
};

/** Initialization readiness is independent of successful ownership acquisition. */
enum class DomainInitializationState : std::uint8_t { Ready, Pending };

/** Native roots remain owned by the provider until all storage borrowers detach. */
struct RendererRuntimeSnapshot {
	std::uint64_t domainIdentity = 0;
	std::uint64_t deviceEpoch = 0;
	RendererDomainState state = RendererDomainState::Uninitialized;
	bool storageAttached = false;
	/** First cause of Lost for this domain and epoch. Empty if no cause was supplied. */
	FlowUiError lossCause{};
};

/** Stable provider-reported hardware identity, copied without native structures. */
struct RendererHardwareSnapshot {
	std::array<char, 256> deviceName{};
	std::uint32_t vendorId = 0;
	std::uint32_t deviceId = 0;
	std::uint32_t driverVersion = 0;
};

/** Negotiated target availability is separate from retained backing dimensions. */
enum class TargetAvailability : uint8_t { Unavailable, Ready, Closing, Lost };
/** Actual target transfer function, independent of native surface format constants. */
enum class OutputColorProfile : uint8_t { Linear, Srgb };
/** Ready certifies the latest accepted configuration in the current window and device epoch.
 * Superseded completions cannot publish readiness. The negotiated active extent may differ from
 * the requested extent. Change targetGeneration whenever prepared work becomes incompatible.
 * Old backing can remain retained while unavailable.
 */
struct RendererTargetSnapshot {
	uint64_t targetGeneration = 0;
	uint64_t deviceEpoch = 0;
	PixelExtent requestedExtent{};
	PixelExtent activeExtent{};
	uint32_t framesInFlight = 0;
	PresentMode actualPresentMode = PresentMode::Fifo;
	TargetAvailability availability = TargetAvailability::Unavailable;
	OutputColorProfile colorProfile = OutputColorProfile::Linear;
};

/** Budget for nonblocking native completion observation. */
struct ProgressBudget {
	std::uint32_t maximumCompletions = 32;
};

/** Number of completions delivered during a bounded progress call. */
struct ProgressReport {
	std::uint32_t deliveredCompletions = 0;
	bool remaining = false;
	std::uint32_t deliveredReports = 0;
};

/** Retained readback accounting from the selected renderer observation implementation. */
struct RendererReadbackSnapshot {
	std::uint64_t pendingBytes = 0;
	std::uint64_t failureCount = 0;
};

/** Presentation result after consuming the submitted output capability. */
enum class PresentationState : std::uint8_t { Presented, Suboptimal, OutOfDate, Pending };

struct PresentationResult {
	PresentationState state = PresentationState::Presented;
	std::uint32_t nativeDiagnostic = 0;
};

/** Optional observation failures remain attributed without falsifying rendered output. */
struct FrameRecordingResult {
	bool observationInterrupted = false;
};

/** A target acquisition may request reconfiguration without admitting a submission. */
enum class FrameAcquisitionState : std::uint8_t { Ready, Suboptimal, OutOfDate, Pending, Skipped };
enum class AcquisitionLifetimeAction : uint8_t { Relocated, Abandoned };
struct RendererAcquisitionAccess;
/** Move-only acquired-image obligation. Abandonment returns cleanup to its live selected owner. */
class FrameAcquisition {
public:
	uint32_t imageIndex = 0;
	uint32_t nativeDiagnostic = 0;
	FrameAcquisitionState state = FrameAcquisitionState::Ready;
	FrameAcquisition() noexcept = default;
	FrameAcquisition(uint32_t image, uint32_t diagnostic,
					 FrameAcquisitionState acquiredState) noexcept
		: imageIndex(image), nativeDiagnostic(diagnostic), state(acquiredState) {}
	~FrameAcquisition() noexcept { reset(); }
	FrameAcquisition(const FrameAcquisition&) = delete;
	FrameAcquisition& operator=(const FrameAcquisition&) = delete;
	FrameAcquisition(FrameAcquisition&& other) noexcept { moveFrom(other); }
	FrameAcquisition& operator=(FrameAcquisition&& other) noexcept {
		if (this != &other) {
			reset();
			moveFrom(other);
		}
		return *this;
	}
	/** Whether this value still owns an unconsumed native acquisition. */
	[[nodiscard]] explicit operator bool() const noexcept { return context_ != nullptr; }

private:
	friend struct RendererAcquisitionAccess;
	using Hook = void (*)(void*, const FrameAcquisition*, AcquisitionLifetimeAction) noexcept;
	void reset() noexcept {
		auto* context = std::exchange(context_, nullptr);
		const auto hook = std::exchange(hook_, nullptr);
		if (context && hook)
			hook(context, this, AcquisitionLifetimeAction::Abandoned);
	}
	void moveFrom(FrameAcquisition& other) noexcept {
		imageIndex = other.imageIndex;
		nativeDiagnostic = other.nativeDiagnostic;
		state = other.state;
		context_ = std::exchange(other.context_, nullptr);
		hook_ = std::exchange(other.hook_, nullptr);
		if (context_ && hook_)
			hook_(context_, this, AcquisitionLifetimeAction::Relocated);
	}
	mutable void* context_ = nullptr;
	mutable Hook hook_ = nullptr;
};
/** Selected-authority construction/consumption; no callbacks allocate or submit work. */
struct RendererAcquisitionAccess {
	static void attach(FrameAcquisition& acquisition, void* context,
					   FrameAcquisition::Hook hook) noexcept {
		acquisition.reset();
		acquisition.context_ = context;
		acquisition.hook_ = hook;
		if (context && hook)
			hook(context, &acquisition, AcquisitionLifetimeAction::Relocated);
	}
	static void consume(const FrameAcquisition& acquisition) noexcept {
		acquisition.context_ = nullptr;
		acquisition.hook_ = nullptr;
	}
};

} // namespace FlowUi::detail::renderer
