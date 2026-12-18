#include "FlowUi/Private/Contracts/renderer/RendererCompletionProof.hpp"
#include "FlowUi/Private/Core/Runtime/AppRuntime.hpp"
#include "FlowUi/Private/Providers/storage/flowStorage/FlowStorageSystem.hpp"
#include "HeadlessVulkanFixture.hpp"
#include "../../support/Results.hpp"
#include "FlowUi/Public/Core/Service/errorManagement/Exception.hpp"

#include <array>
#include <iostream>

namespace {
template<typename Action>
void expectStorageFailure(Action action, FlowUi::ErrorCode code, FlowUi::ErrorSite site) {
    try {
        action();
    } catch (const FlowUi::FlowUiException& failure) {
        FLOWUI_CHECK(FlowUi::test::sameError(failure.error(), FlowUi::makeError(code, site)));
        return;
    }
    FlowUi::test::requireCheck(false, "storage operation unexpectedly succeeded");
}


struct CapacityReports {
	FlowUi::FlowUiError last{};
	size_t count = 0;
	bool valid = true;

	static void observe(void* context, const FlowUi::ErrorEventView& event) noexcept {
		auto& reports = *static_cast<CapacityReports*>(context);
		reports.last = event.error;
		++reports.count;
		reports.valid &=
			event.error.code == FlowUi::ErrorCode::StorageCapacityExceeded &&
			event.error.site == FlowUi::ErrorSite::ResourceColorBindingCapacity &&
			event.error.subjectKind() == FlowUi::ErrorSubjectKind::Window &&
			event.kind == FlowUi::ErrorEventKind::Resolved &&
			event.resolution == FlowUi::ErrorResolution::UsedFallback &&
			event.nativeMessage.find("1 ordinary texture slot in use") != std::string_view::npos &&
			event.nativeMessage.find("removeImage()") != std::string_view::npos;
	}
};

void checkCapacity(FlowUi::test::HeadlessVulkanFixture& vulkan) {
	using namespace FlowUi::detail::storage;
	CapacityReports reports;
	const FlowUi::ErrorObserverConfig config{.sink = {&reports, &CapacityReports::observe}};
#if FLOWUI_CONFIG_DEV_MODE
	FlowUi::detail::app_runtime::AppErrorObserver observer(config, nullptr);
#else
	FlowUi::detail::app_runtime::AppErrorObserver observer(config);
#endif
	FlowStorageSystem storage(vulkan.resourceOps());
	FlowUi::test::ScopedStorageCleanup cleanup(storage, vulkan);
	vulkan.configureStorage(storage);
	storage.initialize({});
	const auto image = storage.createImage(
		{.width = 1, .height = 1, .format = PixelFormat::Rgba8Unorm, .usage = ImageUsage::Sampled});
	const auto view = storage.createImageView(image, {});
	const auto sampler = storage.acquireSampler({});
	const TextureViewDesc description{.imageView = view, .sampler = sampler};
	const auto key = [&](std::string_view name) {
		return ResourceKey{.domain = ResourceDomain::Image, .name = storage.intern(name)};
	};
	const auto fallback = storage.publishTexture(key("fallback"), description);
	storage.setFallbackTexture(fallback);
	const auto firstKey = key("first");
	const auto first = storage.publishTexture(firstKey, description);
	const auto second = storage.publishTexture(key("second"), description);
	const auto third = storage.publishTexture(key("third"), description);
	storage.releaseImageView(view);
	storage.releaseSampler(sampler);
	storage.releaseImage(image);

	const WindowStorageDesc limits{.initialTextureBindings = 1, .maxTextureBindings = 2};
	storage.registerWindow(61u, limits);
	storage.registerWindow(62u, limits);
	const auto frame = storage.beginFrame(61u, {.frameNumber = 1});
	const std::array firstOnly{first};
	const auto initial = storage.prepareTextureBindings(frame, firstOnly);
	FLOWUI_CHECK(initial.capacityFallbacks.empty() && initial.dirtyBindings.size() == 2);
	storage.acknowledgeTextureBindings(frame, initial.dirtyBindings);
	const std::array requests{second, second, first};
	const auto full = storage.prepareTextureBindings(frame, requests);
	FLOWUI_CHECK(full.capacityFallbacks.size() == 1 && full.capacityFallbacks.front() == second);
	FLOWUI_CHECK(full.binding(first) && full.binding(first)->descriptorIndex == 1);
	FLOWUI_CHECK(!full.binding(second) && full.dirtyBindings.empty() && reports.count == 0);
	storage.acknowledgeTextureBindings(frame, full.dirtyBindings);
	FLOWUI_CHECK(reports.count == 1 && reports.last.subject == 61 && reports.last.auxiliary == 1);
	expectStorageFailure([&] { static_cast<void>(storage.resolveTexture(frame, second)); }, FlowUi::ErrorCode::StorageCapacityExceeded, FlowUi::ErrorSite::ResourceResolveTexture);
	const auto clean = storage.prepareTextureBindings(frame, firstOnly);
	storage.acknowledgeTextureBindings(frame, clean.dirtyBindings);
	const auto repeated = storage.prepareTextureBindings(frame, requests);
	storage.acknowledgeTextureBindings(frame, repeated.dirtyBindings);
	storage.invalidateWindowBindings(61u, first);
	const auto refresh = storage.prepareTextureBindings(frame, requests);
	FLOWUI_CHECK(refresh.dirtyBindings.size() == 1 &&
				 refresh.dirtyBindings.front().texture == first &&
				 refresh.dirtyBindings.front().descriptorIndex == 1);
	storage.acknowledgeTextureBindings(frame, refresh.dirtyBindings);
	FLOWUI_CHECK(reports.count == 1);
	const auto submission = storage.noteSubmission(storage.sealFrame(frame));

	// A second window assigns the same key independently. Report only after valid, complete writes.
	const auto other = storage.beginFrame(62u, {.frameNumber = 1});
	const std::array mixed{second, first, first, third};
	const auto batch = storage.prepareTextureBindings(other, mixed);
	FLOWUI_CHECK(batch.binding(second) && batch.binding(second)->descriptorIndex == 1);
	FLOWUI_CHECK(batch.capacityFallbacks.size() == 2 && batch.capacityFallbacks[0] == first &&
				 batch.capacityFallbacks[1] == third);
	FLOWUI_CHECK(batch.dirtyBindings.size() == 2);
	FLOWUI_CHECK(batch.dirtyBindings.front().descriptorIndex == 0 &&
				 batch.dirtyBindings.front().texture == fallback);
	std::array invalid{batch.dirtyBindings.front()};
	invalid.front().texture = first;
	expectStorageFailure([&] { storage.acknowledgeTextureBindings(other, invalid); }, FlowUi::ErrorCode::StoragePublicationFailed, FlowUi::ErrorSite::ResourcePublishTextureBindings);
	storage.acknowledgeTextureBindings(other, batch.dirtyBindings.last(1));
	storage.acknowledgeTextureBindings(other, batch.dirtyBindings.last(1));
	FLOWUI_CHECK(reports.count == 1);
	storage.acknowledgeTextureBindings(other, batch.dirtyBindings.first(1));
	FLOWUI_CHECK(reports.count == 2 && reports.last.subject == 62 && reports.last.auxiliary == 2);
	storage.cancelFrame(other);

	// Unpublishing is immediate. The slot stays occupied while its last submission is pending.
	FLOWUI_CHECK(storage.removeTexture(firstKey));
	FLOWUI_CHECK(!storage.findTexture(firstKey));
	storage.collect();
	const auto pending = storage.beginFrame(61u, {.frameSlot = 1, .frameNumber = 2});
	const std::array secondOnly{second};
	const auto delayed = storage.prepareTextureBindings(pending, secondOnly);
	FLOWUI_CHECK(delayed.capacityFallbacks.size() == 1 && !delayed.binding(second));
	storage.acknowledgeTextureBindings(pending, delayed.dirtyBindings);
	FLOWUI_CHECK(reports.count == 2);
	storage.cancelFrame(pending);

	storage.noteCompleted(FlowUi::detail::renderer::CompletionProofAuthority::observe(submission));
	storage.collect();
	const auto retry = storage.beginFrame(61u, {.frameNumber = 3});
	const std::array afterRetirement{second, third};
	const auto reassigned = storage.prepareTextureBindings(retry, afterRetirement);
	FLOWUI_CHECK(reassigned.binding(second) && reassigned.binding(second)->descriptorIndex == 1);
	FLOWUI_CHECK(!reassigned.binding(first) && reassigned.capacityFallbacks.size() == 1 &&
				 reassigned.capacityFallbacks.front() == third);
	storage.acknowledgeTextureBindings(retry, reassigned.dirtyBindings);
	FLOWUI_CHECK(reports.count == 3 && reports.last.subject == 61 && reports.last.auxiliary == 1);
	FLOWUI_CHECK(reports.valid);
	storage.cancelFrame(retry);
	storage.unregisterWindow(61u, submission.serial);
	storage.unregisterWindow(62u, 0);
}

} // namespace

int main() try {
	{
        FlowUi::test::HeadlessVulkanFixture vulkan;
        checkCapacity(vulkan);
    }
    FlowUi::test::checkpoint("texture_capacity");
    return FlowUi::test::finish();
} catch (const FlowUi::test::VulkanUnavailable& error) {
	std::cerr << error.what() << '\n';
#ifdef FLOWUI_TEST_REQUIRE_VULKAN_DEVICE
	return 1;
#else
	return 77;
#endif
}
