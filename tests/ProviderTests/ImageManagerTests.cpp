#include "FlowUi/Private/Core/managers/storage/StorageBinding.hpp"
#include "FlowUi/Public/Core/managers/ImageManager.hpp"
#include "HeadlessVulkanFixture.hpp"
#include "TestHarness.hpp"
#include <array>
#include <cmath>
#ifdef FLOWUI_ICON_TEST_COMPUTE_SPV
#include "IconGpuSampler.hpp"
#endif
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <new>
#if FLOW_UI_DEV_MODE
#include "devSystems/devMonitoringAndReporting/errors/DevError.hpp"
#endif
namespace imageAllocationProbe {
thread_local bool rejectAllocations = false;
}
// Exercise actual diagnostic/container allocation failures using the existing fault-probe pattern.
void* operator new(std::size_t size) {
	if (imageAllocationProbe::rejectAllocations)
		throw std::bad_alloc{};
	if (void* allocation = std::malloc(size == 0 ? 1 : size))
		return allocation;
	throw std::bad_alloc{};
}
void operator delete(void* allocation) noexcept {
	std::free(allocation);
}
void operator delete(void* allocation, std::size_t) noexcept {
	std::free(allocation);
}
namespace FlowUi::detail::image {
struct ImageManagerAccess {
	static void initialize(ImageManager& manager, storage::StorageBinding& binding,
						   MissingVisualPolicy policy) {
		manager.init(binding, policy);
	}
	static void destroy(ImageManager& manager) noexcept { manager.destroy(); }
};
} // namespace FlowUi::detail::image
namespace {
using namespace FlowUi;
namespace storage = FlowUi::detail::storage;
struct ImageFixture {
	storage::ActiveStorageSystem system;
	FlowUi::test::ScopedStorageCleanup<storage::ActiveStorageSystem> storageCleanup;
	storage::StorageBinding binding;
	ImageManager manager;
	std::filesystem::path path;
	explicit ImageFixture(test::HeadlessVulkanFixture& context, MissingVisualPolicy policy)
		: system(context.resourceOps()), storageCleanup(system, context) {
		context.configureStorage(system);
		system.initialize({});
		binding.bind(system);
		detail::image::ImageManagerAccess::initialize(manager, binding, policy);
		path =
			std::filesystem::path(FLOWUI_IMAGE_FIXTURE_DIRECTORY) /
			(std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()) + ".ppm");
		std::filesystem::create_directories(path.parent_path());
		std::ofstream output(path, std::ios::binary);
		output << "P6\n2 1\n255\n";
		const std::array<unsigned char, 6> pixels{255, 0, 0, 0, 255, 0};
		output.write(reinterpret_cast<const char*>(pixels.data()), pixels.size());
		FLOWUI_CHECK(output.good());
	}
	~ImageFixture() {
		detail::image::ImageManagerAccess::destroy(manager);
		binding.detach();
		std::error_code ignored;
		std::filesystem::remove(path, ignored);
	}
};
void diagnosticAllocationFailurePreservesFallback(test::HeadlessVulkanFixture& context) {
	ImageFixture fixture(context, MissingVisualPolicy::SkipVisual);
#if FLOW_UI_DEV_MODE
	devSystems::DevErrorMonitoring monitoring({.level = devSystems::DevErrorCaptureLevel::Summary});
	const auto bootstrap = detail::managerStorage::retainResourceKey("allocation-bootstrap");
	FLOWUI_CHECK(bootstrap.value != 0);
	const auto spellingDrops = detail::managerStorage::droppedResourceSpellings();
#endif
	const std::string requestedName(400, 'f');
	const auto requested = ResourceKey::fromName(requestedName);
	Result<TextureRef> missing;
	{
		struct AllocationGuard {
			AllocationGuard() noexcept { imageAllocationProbe::rejectAllocations = true; }
			~AllocationGuard() { imageAllocationProbe::rejectAllocations = false; }
		} guard;
		missing = fixture.manager.getTexture(requested);
	}
	FLOWUI_CHECK(missing && !missing->handle && missing->skipIfUnavailable);
	FLOWUI_CHECK(missing->sourceKey.value == requested.value);
#if FLOW_UI_DEV_MODE
	FLOWUI_CHECK(detail::managerStorage::droppedResourceSpellings() == spellingDrops + 1);
	if (monitoring.config().level != devSystems::DevErrorCaptureLevel::Disabled)
		FLOWUI_CHECK(monitoring.droppedResourceRequests() == 1);
#endif
}

void imageLifecycle(test::HeadlessVulkanFixture& context) {
	ImageFixture fixture(context, MissingVisualPolicy::SkipVisual);
	FLOWUI_CHECK(!fixture.manager.register_image_file(ResourceKey{}, fixture.path));
	FLOWUI_CHECK(
		!fixture.manager.register_image_file(ResourceKey{"hero"}.inWindow(2), fixture.path));
	FLOWUI_CHECK(test::requireValue(fixture.manager.register_image_file("hero", fixture.path)));
	fixture.system.flushUploads();
	const auto first = test::requireValue(fixture.manager.getTexture("hero"));
	FLOWUI_CHECK(first.handle && first.sourceWidth == 2 && first.sourceHeight == 1);
	const auto metadata = fixture.system.textureMetadata(first.handle);
	FLOWUI_CHECK(metadata.state == storage::ResourceState::Ready);
	FLOWUI_CHECK(test::requireValue(fixture.manager.contains("hero")));
	const auto frozen = test::requireValue(fixture.system.snapshotTexture(first.handle));
#ifdef FLOWUI_ICON_TEST_COMPUTE_SPV
	const auto publication = test::requireValue(fixture.system.nativeTextureSource(frozen));
	const auto nativeView = fixture.system.nativeImageView(publication.imageView);
	const auto nativeSampler = fixture.system.nativeSampler(publication.sampler);
	test::IconGpuSampler sampler(context.context());
	const auto red = sampler.sample(nativeView.nativeImageView, nativeSampler.nativeSampler, 0, 0);
	const auto green =
		sampler.sample(nativeView.nativeImageView, nativeSampler.nativeSampler, 1, 0);
	FLOWUI_CHECK(std::abs(red[0] - 1.0f) < 0.0001f && red[1] == 0 && red[2] == 0);
	FLOWUI_CHECK(std::abs(green[1] - 1.0f) < 0.0001f && green[0] == 0 && green[2] == 0);
#endif
	const auto poolBefore =
		fixture.system.stats().cpu[static_cast<std::size_t>(storage::MemoryClass::StringPool)];
	for (uint64_t token = 1; token < 1000; ++token)
		FLOWUI_CHECK(!test::requireValue(
			fixture.manager.contains(ResourceKey::fromValue(token, ResourceKeyFormatVersion))));
	const auto poolAfter =
		fixture.system.stats().cpu[static_cast<std::size_t>(storage::MemoryClass::StringPool)];
	FLOWUI_CHECK(poolBefore.cumulativeAllocationCount == poolAfter.cumulativeAllocationCount);
	FLOWUI_CHECK(!test::requireValue(fixture.manager.register_image_file("hero", fixture.path)));
	fixture.system.flushUploads();
	FLOWUI_CHECK(test::requireValue(fixture.manager.removeImage("hero")));
	FLOWUI_CHECK(!test::requireValue(fixture.manager.contains("hero")));
	FLOWUI_CHECK(fixture.system.nativeTextureSource(frozen));
	fixture.system.releaseAnonymousTexture(frozen);
	FLOWUI_CHECK(test::requireValue(fixture.manager.register_image_file("hero", fixture.path)));
	fixture.system.flushUploads();
	FLOWUI_CHECK(test::requireValue(fixture.manager.getTexture("hero")).handle != first.handle);
#if FLOW_UI_DEV_MODE
	devSystems::DevErrorMonitoring monitoring{};
#endif
	const auto missing = test::requireValue(fixture.manager.getTexture("heor"));
	FLOWUI_CHECK(!missing.handle && missing.skipIfUnavailable);
#if FLOW_UI_DEV_MODE
	if (monitoring.config().level != devSystems::DevErrorCaptureLevel::Disabled) {
		const auto evidence = monitoring.resourceRequestSnapshot();
		FLOWUI_CHECK(evidence.size() == 1 && evidence.front().requestedName == "heor");
	}
#endif
	FLOWUI_CHECK(!test::requireValue(fixture.manager.removeImage("heor")));
}
} // namespace
int main() {
	try {
		FlowUi::test::HeadlessVulkanFixture context;
		FlowUi::test::Runner runner;
		runner.run("diagnostic allocation failures preserve successful missing fallback",
				   [&] { diagnosticAllocationFailurePreservesFallback(context); });
		runner.run("numeric image publication replacement and missing evidence",
				   [&] { imageLifecycle(context); });
		return runner.finish();
	} catch (const FlowUi::test::VulkanUnavailable& error) {
		std::cerr << error.what() << '\n';
#if FLOWUI_TEST_REQUIRE_VULKAN_DEVICE
		return 1;
#else
		return 77;
#endif
	}
}
