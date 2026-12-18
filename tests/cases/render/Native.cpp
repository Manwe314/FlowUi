#include "FlowUi/Public/Providers/renderer/vulkan/Viewport.hpp"
#include "FlowUi/Public/Core/Service/managers/ViewPortManager.hpp"
#include "../../support/Results.hpp"

#include <memory>

namespace {
using namespace FlowUi;
struct ThrowingCallback {
	Status operator()(const ViewPortRenderContext&) { return {}; }
};
struct WrongReturnCallback {
	void operator()(const ViewPortRenderContext&) noexcept {}
};
static_assert(!VulkanInPassCallbackConcept<ThrowingCallback>);
static_assert(!VulkanInPassCallbackConcept<WrongReturnCallback>);
static_assert(!std::is_copy_constructible_v<VulkanViewportProducer>);
static_assert(requires(ViewPortManager& manager) {
	{ manager.create(ResourceKey{"common"}, {}) }
	noexcept->std::same_as<Result<bool>>;
});
template <typename Info>
concept CommonCreateAccepts = requires(ViewPortManager& manager, Info info) {
	manager.create(ResourceKey{"native"}, info);
	manager.create(ResourceKey{"native"}, info);
};
static_assert(!CommonCreateAccepts<VulkanViewportCreateInfo>);
template <typename Callback>
concept ViewportCallbackAccepts =
	requires(ViewPort& viewport, Callback callback) { viewport.setPrepareCallback(callback); };
static_assert(!ViewportCallbackAccepts<ThrowingCallback>);
static_assert(!ViewportCallbackAccepts<WrongReturnCallback>);

struct CpuGroup {
	std::unique_ptr<int> value{};
	CpuGroup() noexcept = default;
	CpuGroup(CpuGroup&&) noexcept = default;
	CpuGroup& operator=(CpuGroup&&) noexcept = default;
};
struct AdvancedProducer {
	int* preparations;
	int* recordings;
	int* releases;
	NativeViewportReleaseReason* reason;
	bool ignoreResourceFailure = false;
	[[nodiscard]] Status prepare(VulkanViewportPreparationContext& context) noexcept {
		++*preparations;
		if (ignoreResourceFailure) {
			CpuGroup candidate{};
			const auto result = context.resources.adopt(std::move(candidate));
			if (!result)
				return {};
		}
		return {};
	}
	[[nodiscard]] std::span<const NativeResourceUse> describeUses() const noexcept { return {}; }
	[[nodiscard]] std::span<const VulkanNativeResourceAccess> describeAccesses() const noexcept {
		return {};
	}
	[[nodiscard]] Status record(const ViewPortRenderContext&) noexcept {
		++*recordings;
		return {};
	}
	void release(NativeViewportReleaseReason released) noexcept {
		++*releases;
		*reason = released;
	}
};
static_assert(FlowUi::detail::renderer::NativeViewportProducerConcept<AdvancedProducer,
																	  VulkanViewportApiTypes>);

void uniqueInPassOwnership() {
	int calls = 0;
	auto owned = VulkanViewportProducer::create(
		{},
		[payload = std::make_unique<int>(7),
		 &calls](const ViewPortRenderContext& context) noexcept -> Status {
			if (context.extent.width != 19)
				return unexpectedError(
					makeError(ErrorCode::ViewportConfigurationInvalid, ErrorSite::ViewportRecord));
			calls += *payload;
			return {};
		});
	FLOWUI_CHECK(owned);
	FLOWUI_CHECK((*owned)->record(ViewPortRenderContext{.extent = {19, 20}}));
	FLOWUI_CHECK(calls == 7);
	VulkanSeparatePassContext wrongMode{};
	FLOWUI_CHECK(!(*owned)->record(wrongMode));
}

void separatePassBoundaryAndModeValidation() {
	const VulkanViewportCreateInfo settings{.mode = VulkanViewportMode::SeparatePass};
	auto owned = VulkanViewportProducer::create(
		settings,
		[](VulkanSeparatePassContext& context) noexcept -> Result<VulkanViewportPassResult> {
			if (context.initialLayout != VK_IMAGE_LAYOUT_ATTACHMENT_OPTIMAL)
				return unexpectedError(
					makeError(ErrorCode::ViewportRecordingFailed, ErrorSite::ViewportRecord));
			return VulkanViewportPassResult{.finalLayout = VK_IMAGE_LAYOUT_GENERAL,
											.finalStages = VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
											.finalAccess = VK_ACCESS_SHADER_WRITE_BIT};
		});
	FLOWUI_CHECK(owned);
	VulkanSeparatePassContext context{};
	const auto finalState = FlowUi::test::requireValue((*owned)->record(context));
	FLOWUI_CHECK(finalState.finalLayout == VK_IMAGE_LAYOUT_GENERAL);
	FLOWUI_CHECK(finalState.finalAccess == VK_ACCESS_SHADER_WRITE_BIT);
	FLOWUI_CHECK(!(*owned)->record(ViewPortRenderContext{}));
	const auto mismatch = VulkanViewportProducer::create(
		settings, [](const ViewPortRenderContext&) noexcept -> Status { return {}; });
	FLOWUI_CHECK(!mismatch);
}

void declarationsCopiedAndDetachedRegistrationFails() {
	TextureRef declared{.handle = {3, 7}, .sourceWidth = 31, .sourceHeight = 47};
	VulkanViewportCreateInfo settings{.sampledInputs = std::span(&declared, 1)};
	auto owned = FlowUi::test::requireValue(VulkanViewportProducer::create(
		settings, [](const ViewPortRenderContext&) noexcept -> Status { return {}; }));
	declared.handle = {};
	FLOWUI_CHECK(owned->inputs[0].handle == TextureHandle(3, 7));
	ViewPortManager detached{};
	const auto result = FlowUi::vulkan::createLegacyNativeViewport(detached,
		ResourceKey{"native"}, {},
		[payload = std::make_unique<int>(11)](const ViewPortRenderContext&) noexcept -> Status {
			return *payload == 11 ? Status{}
								  : unexpectedError(makeError(ErrorCode::ViewportRecordingFailed,
															  ErrorSite::ViewportRecord));
		});
	FLOWUI_CHECK(!result);
	FLOWUI_CHECK(result.error().code == ErrorCode::ObjectNotInitialized);
}

void advancedPreparationAndTerminalRelease() {
	int preparations = 0, recordings = 0, releases = 0;
	NativeViewportReleaseReason reason = NativeViewportReleaseReason::RegistrationFailed;
	auto package = std::make_unique<AdvancedProducer>(
		AdvancedProducer{&preparations, &recordings, &releases, &reason});
	auto owner = FlowUi::test::requireValue(VulkanViewportProducer::create({}, std::move(package)));
	owner->markRegistered();
	NativeResourceAccess resources{};
	VulkanViewportPreparationContext preparation{.resources = resources};
	FLOWUI_CHECK(owner->prepare(preparation, 41));
	FLOWUI_CHECK(owner->prepare(preparation, 41));
	FLOWUI_CHECK(preparations == 1);
	FLOWUI_CHECK(owner->record(ViewPortRenderContext{}));
	FLOWUI_CHECK(recordings == 1);
	owner->setReleaseReason(NativeViewportReleaseReason::Removed);
	owner.reset();
	FLOWUI_CHECK(releases == 1);
	FLOWUI_CHECK(reason == NativeViewportReleaseReason::Removed);
	auto failingPackage = std::make_unique<AdvancedProducer>(
		AdvancedProducer{&preparations, &recordings, &releases, &reason, true});
	auto failingOwner =
		FlowUi::test::requireValue(VulkanViewportProducer::create({}, std::move(failingPackage)));
	NativeResourceAccess failingResources{};
	VulkanViewportPreparationContext failingPreparation{.resources = failingResources};
	FLOWUI_CHECK(!failingOwner->prepare(failingPreparation, 42));
	failingOwner.reset();
	FLOWUI_CHECK(releases == 2);
	FLOWUI_CHECK(reason == NativeViewportReleaseReason::RegistrationFailed);
}
} // namespace

int main() {
	FlowUi::test::event("render/Native");
	uniqueInPassOwnership();
	FlowUi::test::checkpoint("uniqueInPassOwnership");
	separatePassBoundaryAndModeValidation();
	FlowUi::test::checkpoint("separatePassBoundaryAndModeValidation");
	declarationsCopiedAndDetachedRegistrationFails();
	FlowUi::test::checkpoint("declarationsCopiedAndDetachedRegistrationFails");
	advancedPreparationAndTerminalRelease();
	FlowUi::test::checkpoint("advancedPreparationAndTerminalRelease");
	return FlowUi::test::finish();
}
