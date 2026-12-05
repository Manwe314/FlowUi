#include "FlowUi/Private/Contracts/renderer/RendererCompletionProof.hpp"
#include "FlowUi/Private/Core/managers/icons/IconManagerAccess.hpp"
#include "HeadlessVulkanFixture.hpp"
#include "IconGpuSampler.hpp"
#include "TestHarness.hpp"
#if FLOW_UI_DEV_MODE
#include "devSystems/devMonitoringAndReporting/errors/DevError.hpp"
#endif
#include <cmath>

#include <cstdlib>
#include <iostream>
#include <limits>

namespace {
namespace storage = FlowUi::detail::storage;
namespace icon = FlowUi::detail::icon;
using Access = icon::IconManagerAccess;
constexpr std::string_view landscapeSource =
	R"(<svg xmlns="http://www.w3.org/2000/svg" width="12" height="6"><rect width="12" height="6" fill="#ff8040" fill-opacity="0.5"/></svg>)";

struct ManagerFixture {
	storage::ActiveStorageSystem storageSystem;
	FlowUi::test::ScopedStorageCleanup<storage::ActiveStorageSystem> storageCleanup;
	storage::StorageBinding binding;
	FlowUi::IconManager manager;

	explicit ManagerFixture(FlowUi::test::HeadlessVulkanFixture& context,
							FlowUi::IconGenerationFailurePolicy generationPolicy =
								FlowUi::IconGenerationFailurePolicy::FailRequest)
		: storageSystem(context.resourceOps()), storageCleanup(storageSystem, context) {
		context.configureStorage(storageSystem);
		storage::StorageConfig config{};
		config.initialPersistentCpuBytes = 4096;
		config.cpuSoftBudgetBytes = 32u << 20u;
		config.gpuSoftBudgetBytes = 64u << 20u;
		storageSystem.initialize(config);
		binding.bind(storageSystem);
		FlowUi::IconManagerConfig icons{};
		icons.atlasSize = 64;
		icons.atlasPadding = 1;
		icons.maxAtlasPages = 1;
		icons.sizeBucketStep = 8;
		Access::initialize(manager, binding, icons, generationPolicy);
	}
	~ManagerFixture() {
		Access::destroy(manager);
		binding.detach();
	}

	void constrainCpuBudget() {
		uint64_t low = 0;
		uint64_t high = 32u << 20u;
		while (low < high) {
			const uint64_t candidate = low + (high - low) / 2u;
			try {
				storageSystem.setBudget(candidate, 64u << 20u);
				high = candidate;
			} catch (const FlowUi::FlowUiException& failure) {
				FLOWUI_CHECK(failure.error().code == FlowUi::ErrorCode::StorageBudgetExceeded);
				low = candidate + 1;
			}
		}
		storageSystem.setBudget(low, 64u << 20u);
	}
	void restoreCpuBudget() { storageSystem.setBudget(32u << 20u, 64u << 20u); }
};

void testRegistrationCacheAndRemoval(FlowUi::test::HeadlessVulkanFixture& context) {
	ManagerFixture fixture{context};
	FLOWUI_CHECK(
		FlowUi::test::requireValue(fixture.manager.registerSvg("translucent", landscapeSource)));
	FLOWUI_CHECK(
		!FlowUi::test::requireValue(fixture.manager.registerSvg("translucent", landscapeSource)));
	FLOWUI_CHECK(!FlowUi::test::requireValue(fixture.manager.registerSvg("translucent", "")));
	const auto& controller = Access::controller(fixture.manager);
	FLOWUI_CHECK(controller.documentsByKey.size() == 1);
	const auto source =
		controller.documentsByKey.at(FlowUi::ResourceKey{"translucent"}.value).source;
	FLOWUI_CHECK(fixture.storageSystem.readBlob(source).size() == landscapeSource.size());
	const auto first = Access::variant(fixture.manager, "translucent", 24, 24);
	fixture.storageSystem.flushUploads();
	FLOWUI_CHECK(first.sourceWidth == 24 && first.sourceHeight == 12);
	FLOWUI_CHECK(first.contentRect.w == 24 && first.contentRect.h == 12);
	FLOWUI_CHECK(first.paddedRect.w == 26 && first.paddedRect.h == 14);
	FLOWUI_CHECK(first.uv0x > 0 && first.uv0y > 0);
	FLOWUI_CHECK(Access::variant(fixture.manager, "translucent", 20, 20).texture == first.texture);
	const auto exact = Access::variant(fixture.manager, "translucent", 20, 20, true);
	fixture.storageSystem.flushUploads();
	FLOWUI_CHECK(exact.texture != first.texture);
	FLOWUI_CHECK(controller.variantsByKeyAndSize.size() == 2);
	FLOWUI_CHECK(FlowUi::test::requireValue(fixture.manager.remove("translucent")));
	FLOWUI_CHECK(controller.documentsByKey.empty() && controller.variantsByKeyAndSize.empty());
	fixture.storageSystem.collect();
	Access::beginTick(fixture.manager);
	FLOWUI_CHECK(controller.retiredRegions.empty());
	FLOWUI_CHECK(fixture.storageSystem.readBlob(source).empty());
	FLOWUI_CHECK(!FlowUi::test::requireValue(fixture.manager.remove("translucent")));
}

void testNumericDocumentIdentityAndOwnership(FlowUi::test::HeadlessVulkanFixture& context) {
	std::cout << "IconDocumentRecord size="
			  << sizeof(FlowUi::detail::manager_storage::IconDocumentRecord)
			  << " alignment=" << alignof(FlowUi::detail::manager_storage::IconDocumentRecord)
			  << " IconVariantKey size=" << sizeof(FlowUi::detail::manager_storage::IconVariantKey)
			  << '\n';
	ManagerFixture fixture{context};
	std::string runtimeName = "runtime-icon";
	FLOWUI_CHECK(FlowUi::test::requireValue(
		fixture.manager.registerSvg(FlowUi::ResourceKey::fromName(runtimeName), landscapeSource)));
	const auto texture = FlowUi::test::requireValue(
		fixture.manager.textureRef(FlowUi::ResourceKey::fromName(runtimeName)));
	const auto first = Access::variant(fixture.manager, "runtime-icon", 24, 24);
	runtimeName.assign(runtimeName.size(), 'x');
	FLOWUI_CHECK(texture.sourceKey.value == FlowUi::ResourceKey{"runtime-icon"}.value);
#if FLOW_UI_DEV_MODE
	FLOWUI_CHECK(texture.sourceKey.debugName == "runtime-icon");
	auto collision = FlowUi::ResourceKey::fromName("unregistered icon collision");
	collision.value = texture.sourceKey.value;
	FLOWUI_CHECK(!fixture.manager.contains(collision));
	FLOWUI_CHECK(!fixture.manager.registerSvg(collision, landscapeSource));
#else
	FLOWUI_CHECK(FlowUi::test::requireValue(fixture.manager.contains(FlowUi::ResourceKey::fromValue(
		texture.sourceKey.value, FlowUi::ResourceKeyFormatVersion))));
#endif
	const auto& controller = Access::controller(fixture.manager);
	FLOWUI_CHECK(controller.requestedKeyByTexture.at(texture.handle.packed()) ==
				 texture.sourceKey.value);
	FLOWUI_CHECK(FlowUi::test::requireValue(fixture.manager.contains("runtime-icon")));
	const auto wrongDomain = fixture.manager.contains(
		FlowUi::ResourceKey{"runtime-icon"}.withDomain(FlowUi::ResourceDomain::Image));
	FLOWUI_CHECK(!wrongDomain &&
				 wrongDomain.error().code == FlowUi::ErrorCode::ResourceKindMismatch);
	const auto wrongWindow =
		fixture.manager.contains(FlowUi::ResourceKey{"runtime-icon"}.inWindow(3u));
	FLOWUI_CHECK(!wrongWindow &&
				 wrongWindow.error().code == FlowUi::ErrorCode::ResourceWindowMismatch);
	FLOWUI_CHECK(!fixture.manager.contains(FlowUi::ResourceKey{}));
#if FLOW_UI_DEV_MODE
	FlowUi::devSystems::DevErrorMonitoring monitoring{};
#endif
	const auto documentCount = controller.documentsByKey.size();
	FLOWUI_CHECK(!FlowUi::test::requireValue(fixture.manager.contains("not-registered")));
	FLOWUI_CHECK(!fixture.manager.textureRef("not-registered"));
	FLOWUI_CHECK(controller.documentsByKey.size() == documentCount);
	FLOWUI_CHECK(FlowUi::test::requireValue(fixture.manager.remove("runtime-icon")));
	FLOWUI_CHECK(
		FlowUi::test::requireValue(fixture.manager.registerSvg("runtime-icon", landscapeSource)));
	const auto second = Access::variant(fixture.manager, "runtime-icon", 24, 24);
	FLOWUI_CHECK(first.key.nameKey == second.key.nameKey);
	FLOWUI_CHECK(first.key.documentIncarnation != second.key.documentIncarnation);
	FLOWUI_CHECK(first.texture != second.texture);
#if FLOW_UI_DEV_MODE
	if (monitoring.config().level != FlowUi::devSystems::DevErrorCaptureLevel::Disabled) {
		const auto evidence = monitoring.resourceRequestSnapshot();
		FLOWUI_CHECK(evidence.size() == 1u);
		FLOWUI_CHECK(evidence.front().requestedName == "not-registered");
		FLOWUI_CHECK(evidence.front().key.domain == FlowUi::ResourceDomain::Icon);
		FLOWUI_CHECK(evidence.front().key.window == FlowUi::InvalidWindowId);
		FLOWUI_CHECK(evidence.front().occurrence != 0u);
	}
#endif
}

void testMissingPoliciesAndEvidenceReset(FlowUi::test::HeadlessVulkanFixture& context) {
	for (const auto policy : {FlowUi::IconGenerationFailurePolicy::UseFallbackTexture,
							  FlowUi::IconGenerationFailurePolicy::SkipVisual}) {
		ManagerFixture fixture(context, policy);
#if FLOW_UI_DEV_MODE
		FlowUi::devSystems::DevErrorMonitoring monitoring{};
#endif
		std::string requestedName(256u, 'q');
		requestedName += "misspelled-icon";
		const std::string expectedName = requestedName;
		const auto key = FlowUi::ResourceKey::fromName(requestedName);
		const auto fallback = FlowUi::test::requireValue(fixture.manager.textureRef(key));
		FLOWUI_CHECK(!fallback.handle);
		FLOWUI_CHECK(fallback.skipIfUnavailable ==
					 (policy == FlowUi::IconGenerationFailurePolicy::SkipVisual));
		requestedName.assign(requestedName.size(), 'x');
		FLOWUI_CHECK(fallback.sourceKey.value == FlowUi::ResourceKey::fromName(expectedName).value);
#if FLOW_UI_DEV_MODE
		FLOWUI_CHECK(fallback.sourceKey.debugName == expectedName);
#endif
		FLOWUI_CHECK(fixture.manager.textureRef(fallback.sourceKey));
		FLOWUI_CHECK(!FlowUi::test::requireValue(fixture.manager.contains(fallback.sourceKey)));
		FLOWUI_CHECK(FlowUi::test::requireValue(
			fixture.manager.registerSvg(fallback.sourceKey, landscapeSource)));
		FLOWUI_CHECK(
			FlowUi::test::requireValue(fixture.manager.textureRef(fallback.sourceKey)).handle);
		FLOWUI_CHECK(FlowUi::test::requireValue(fixture.manager.remove(fallback.sourceKey)));
		FLOWUI_CHECK(fixture.manager.textureRef(fallback.sourceKey));
#if FLOW_UI_DEV_MODE
		if (monitoring.config().level != FlowUi::devSystems::DevErrorCaptureLevel::Disabled) {
			const auto evidence = monitoring.resourceRequestSnapshot();
			FLOWUI_CHECK(evidence.size() == 2u);
			FLOWUI_CHECK(evidence[0].requestedName == expectedName &&
						 evidence[1].requestedName == expectedName);
			FLOWUI_CHECK(evidence[0].occurrence != evidence[1].occurrence);
			FLOWUI_CHECK(evidence[0].key.domain == FlowUi::ResourceDomain::Icon);
		}
#endif
	}
}

void testSourceAndUploadRollback(FlowUi::test::HeadlessVulkanFixture& context) {
	ManagerFixture fixture{context};
	(void)fixture.storageSystem.intern("retry");
	(void)fixture.storageSystem.intern("flowui.icon.atlas.region");
	fixture.constrainCpuBudget();
	const auto failedRegistration = fixture.manager.registerSvg("retry", landscapeSource);
	FLOWUI_CHECK(!failedRegistration);
	FLOWUI_CHECK(Access::controller(fixture.manager).documentsByKey.empty());
	fixture.restoreCpuBudget();
	FLOWUI_CHECK(FlowUi::test::requireValue(fixture.manager.registerSvg("retry", landscapeSource)));
	const auto& controller = Access::controller(fixture.manager);
	const uint64_t areaBefore = controller.atlasPages.front().usedArea;
	fixture.constrainCpuBudget();
	FLOWUI_CHECK_THROWS(Access::variant(fixture.manager, "retry", 24, 24));
	FLOWUI_CHECK(controller.variantsByKeyAndSize.empty());
	FLOWUI_CHECK(controller.atlasPages.front().usedArea == areaBefore);
	fixture.restoreCpuBudget();
	FLOWUI_CHECK(Access::variant(fixture.manager, "retry", 24, 24).texture);
}

void testUploadedPixelsAndBlending(FlowUi::test::HeadlessVulkanFixture& context) {
	ManagerFixture fixture{context};
	FLOWUI_CHECK(
		FlowUi::test::requireValue(fixture.manager.registerSvg("pixels", landscapeSource)));
	const auto cpu = Access::raster(fixture.manager, "pixels", 24, 24);
	const auto variant = Access::variant(fixture.manager, "pixels", 24, 24);
	fixture.storageSystem.flushUploads();
	const auto& controller = Access::controller(fixture.manager);
	const auto nativeView =
		fixture.storageSystem.nativeImageView(controller.atlasPages[variant.pageIndex].view);
	const auto nativeSampler = fixture.storageSystem.nativeSampler(controller.atlasSampler);
	FlowUi::test::IconGpuSampler readback{context.context()};
	const auto imageView = nativeView.nativeImageView;
	const auto sampler = nativeSampler.nativeSampler;
	const auto actual =
		readback.sample(imageView, sampler, variant.contentRect.x + variant.sourceWidth / 2,
						variant.contentRect.y + variant.sourceHeight / 2);
	const size_t pixelOffset =
		(static_cast<size_t>(cpu.image.height / 2) * cpu.image.width + cpu.image.width / 2) * 4;
	const float alpha =
		static_cast<float>(std::to_integer<uint8_t>(cpu.image.pixels[pixelOffset + 3])) / 255.0f;
	FLOWUI_CHECK(std::abs(actual[3] - alpha) < 0.0001f);
	for (size_t channelIndex = 0; channelIndex < 3; ++channelIndex) {
		const float srgb = static_cast<float>(std::to_integer<uint8_t>(
							   cpu.image.pixels[pixelOffset + channelIndex])) /
						   255.0f;
		const float linear =
			srgb <= 0.04045f ? srgb / 12.92f : std::pow((srgb + 0.055f) / 1.055f, 2.4f);

		// Device sRGB decoding may use a finite-precision approximation.
		constexpr float sampleTolerance = 1.0f / 255.0f;
		FLOWUI_CHECK(std::abs(actual[channelIndex] - linear * alpha) < sampleTolerance);
		FLOWUI_CHECK(std::abs(actual[channelIndex + 4] - (linear * alpha + 1.0f - alpha)) <
					 sampleTolerance);
	}
	const auto padding =
		readback.sample(imageView, sampler, variant.paddedRect.x, variant.paddedRect.y);
	FLOWUI_CHECK(padding[0] == 0 && padding[1] == 0 && padding[2] == 0 && padding[3] == 0);
	FLOWUI_CHECK(padding[4] == 1 && padding[5] == 1 && padding[6] == 1 && padding[7] == 1);
	const auto edge =
		readback.sample(imageView, sampler, variant.contentRect.x + variant.sourceWidth - 1,
						variant.contentRect.y + variant.sourceHeight / 2);
	for (size_t channelIndex = 0; channelIndex < 4; ++channelIndex)
		FLOWUI_CHECK(std::abs(edge[channelIndex + 8] - edge[channelIndex] * 0.5f) < 1.0f / 255.0f);
}

void testSubmittedRegionRetirement(FlowUi::test::HeadlessVulkanFixture& context) {
	ManagerFixture fixture{context};
	FLOWUI_CHECK(FlowUi::test::requireValue(fixture.manager.registerSvg("held", landscapeSource)));
	const auto variant = Access::variant(fixture.manager, "held", 24, 24);
	fixture.storageSystem.flushUploads();
	const auto& controller = Access::controller(fixture.manager);
	const uint64_t occupiedArea = controller.atlasPages.front().usedArea;
	const auto fallback = fixture.storageSystem.createAnonymousTexture(
		storage::TextureViewDesc{.imageView = controller.atlasPages.front().view,
								 .sampler = controller.atlasSampler,
								 .sourceWidth = 64,
								 .sourceHeight = 64});
	fixture.storageSystem.setFallbackTexture(fallback);
	constexpr FlowUi::WindowId window = 17;
	fixture.storageSystem.registerWindow(window,
										 storage::WindowStorageDesc{.framesInFlight = 1,
																	.workerCount = 1,
																	.initialTextureBindings = 8,
																	.maxTextureBindings = 16});
	const auto frame = fixture.storageSystem.beginFrame(window, storage::FrameStorageDesc{});
	const std::array textures{variant.texture};
	const auto bindings = fixture.storageSystem.prepareTextureBindings(frame, textures);
	fixture.storageSystem.acknowledgeTextureBindings(frame, bindings.dirtyBindings);
	const auto lease = fixture.storageSystem.sealFrame(frame);
	const auto view = fixture.storageSystem.nativeImageView(controller.atlasPages.front().view);
	const auto nativeSampler = fixture.storageSystem.nativeSampler(controller.atlasSampler);
	FlowUi::test::IconGpuSampler readback{context.context()};
	const auto sampled = readback.sample(view.nativeImageView, nativeSampler.nativeSampler,
										 variant.contentRect.x, variant.contentRect.y);
	FLOWUI_CHECK(sampled[3] > 0);
	const auto submission = fixture.storageSystem.noteSubmission(lease);
	FLOWUI_CHECK(FlowUi::test::requireValue(fixture.manager.remove("held")));
	fixture.storageSystem.collect();
	Access::beginTick(fixture.manager);
	FLOWUI_CHECK(!controller.retiredRegions.empty());
	FLOWUI_CHECK(controller.atlasPages.front().usedArea == occupiedArea);
	FLOWUI_CHECK(!fixture.storageSystem.textureRetirementComplete(variant.texture));
	fixture.storageSystem.noteCompleted(
		::FlowUi::detail::renderer::CompletionProofAuthority::observe(submission));
	fixture.storageSystem.collect();
	Access::beginTick(fixture.manager);
	FLOWUI_CHECK(controller.retiredRegions.empty());
	FLOWUI_CHECK(controller.atlasPages.front().usedArea == 0);
	fixture.storageSystem.unregisterWindow(window, submission.serial);
	fixture.storageSystem.releaseAnonymousTexture(fallback);
}

void testFrozenRegionRetirement(FlowUi::test::HeadlessVulkanFixture& context) {
	ManagerFixture fixture{context};
	FLOWUI_CHECK(
		FlowUi::test::requireValue(fixture.manager.registerSvg("frozen", landscapeSource)));
	const auto original = Access::variant(fixture.manager, "frozen", 24, 24);
	fixture.storageSystem.flushUploads();
	const auto frozen =
		FlowUi::test::requireValue(fixture.storageSystem.snapshotTexture(original.texture));
	const auto& controller = Access::controller(fixture.manager);
	const auto oldView = fixture.storageSystem.nativeImageView(controller.atlasPages.front().view);
	const auto sampler = fixture.storageSystem.nativeSampler(controller.atlasSampler);
	FlowUi::test::IconGpuSampler readback{context.context()};
	const auto sampleOriginal = [&] {
		return readback.sample(oldView.nativeImageView, sampler.nativeSampler,
							   original.contentRect.x + original.sourceWidth / 2,
							   original.contentRect.y + original.sourceHeight / 2);
	};
	const auto originalPixels = sampleOriginal();
	FLOWUI_CHECK(FlowUi::test::requireValue(fixture.manager.remove("frozen")));
	for (uint32_t pass = 0; pass < 4; ++pass) {
		fixture.storageSystem.collect();
		Access::beginTick(fixture.manager);
	}
	FLOWUI_CHECK(!fixture.storageSystem.textureRetirementComplete(original.texture));
	FLOWUI_CHECK(controller.retiredRegions.size() == 1);
	constexpr std::string_view replacementSource =
		R"(<svg xmlns="http://www.w3.org/2000/svg" width="12" height="6"><rect width="12" height="6" fill="#0080ff"/></svg>)";
	FLOWUI_CHECK(
		FlowUi::test::requireValue(fixture.manager.registerSvg("frozen", replacementSource)));
	const auto replacement = Access::variant(fixture.manager, "frozen", 24, 24);
	fixture.storageSystem.flushUploads();
	FLOWUI_CHECK(replacement.texture != original.texture);
	FLOWUI_CHECK(replacement.pageIndex != original.pageIndex ||
				 replacement.paddedRect.x != original.paddedRect.x ||
				 replacement.paddedRect.y != original.paddedRect.y);
	FLOWUI_CHECK(sampleOriginal() == originalPixels);
	FLOWUI_CHECK(fixture.storageSystem.textureMetadata(frozen).state ==
				 storage::ResourceState::Ready);
	fixture.storageSystem.releaseAnonymousTexture(frozen);
	for (uint32_t pass = 0; pass < 8; ++pass) {
		fixture.storageSystem.collect();
		Access::beginTick(fixture.manager);
	}
	FLOWUI_CHECK(fixture.storageSystem.textureRetirementComplete(original.texture));
	FLOWUI_CHECK(controller.retiredRegions.empty());
	FLOWUI_CHECK(controller.atlasPages.front().usedArea ==
				 static_cast<uint64_t>(replacement.paddedRect.w) * replacement.paddedRect.h);
}

void testRenderCommandValidation(FlowUi::test::HeadlessVulkanFixture& context) {
	ManagerFixture fixture{context};
	FLOWUI_CHECK(
		FlowUi::test::requireValue(fixture.manager.registerSvg("render", landscapeSource)));
	auto reference = FlowUi::test::requireValue(fixture.manager.textureRef("render"));
	Clay_RenderCommand command{};
	command.boundingBox.width = 24;
	command.boundingBox.height = 24;
	command.commandType = CLAY_RENDER_COMMAND_TYPE_IMAGE;
	command.renderData.image.imageData = &reference;
	Clay_RenderCommandArray commands{.capacity = 1, .length = 1, .internalArray = &command};
	Access::prepare(fixture.manager, commands);
	FLOWUI_CHECK(reference.handle && reference.sourceWidth == 24 && reference.sourceHeight == 12);
	reference = FlowUi::test::requireValue(fixture.manager.textureRef("render"));
	command.boundingBox.width = 100'000'000.0f;
	command.boundingBox.height = 100'000'000.0f;
	FLOWUI_CHECK_THROWS(Access::prepare(fixture.manager, commands));
	command.boundingBox.width = std::numeric_limits<float>::infinity();
	FLOWUI_CHECK_THROWS(Access::prepare(fixture.manager, commands));
}
template <typename Provider>
void registerProviderOutputChecks(FlowUi::test::Runner& runner,
								  FlowUi::test::HeadlessVulkanFixture& context) {
	if constexpr (requires { Provider::corruptRaster.store(true); }) {
		runner.run(
			"invalid selected-provider pixels cannot reserve or publish an atlas region", [&] {
				ManagerFixture fixture{context};
				FLOWUI_CHECK(FlowUi::test::requireValue(
					fixture.manager.registerSvg("invalid-output", landscapeSource)));
				const auto& controller = Access::controller(fixture.manager);
				const auto before = controller.atlasPages.front().usedArea;
				struct RasterReset {
					~RasterReset() noexcept { Provider::corruptRaster.store(false); }
				} reset;
				Provider::corruptRaster.store(true);
				FLOWUI_CHECK_THROWS(Access::variant(fixture.manager, "invalid-output", 24, 24));
				FLOWUI_CHECK(controller.variantsByKeyAndSize.empty());
				FLOWUI_CHECK(controller.atlasPages.front().usedArea == before);
				Provider::corruptRaster.store(false);
				FLOWUI_CHECK(Access::variant(fixture.manager, "invalid-output", 24, 24).texture);
			});
	}
}

} // namespace

int main() {
	try {
		FlowUi::test::HeadlessVulkanFixture context;
		FlowUi::test::Runner runner;
		runner.run("numeric document identity and retained runtime spelling",
				   [&] { testNumericDocumentIdentityAndOwnership(context); });
		runner.run("icon fallback and skip keep owned evidence and reset missing diagnostics",
				   [&] { testMissingPoliciesAndEvidenceReset(context); });
		runner.run("icon source ownership, atlas fit, size reuse and retirement",
				   [&] { testRegistrationCacheAndRemoval(context); });
		runner.run("icon source and upload failures roll back before retry",
				   [&] { testSourceAndUploadRollback(context); });
		runner.run("actual uploaded GPU icon pixels, linear-premultiplied sampling and source-over blending",
				   [&] { testUploadedPixelsAndBlending(context); });
		runner.run("real icon render-command path and dimension validation",
				   [&] { testRenderCommandValidation(context); });
		runner.run("submitted icon regions remain held until completion",
				   [&] { testSubmittedRegionRetirement(context); });
		runner.run("frozen icon publications retain exact atlas pixels through source replacement",
				   [&] { testFrozenRegionRetirement(context); });
		registerProviderOutputChecks<icon::ActiveIconRasterProvider>(runner, context);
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
