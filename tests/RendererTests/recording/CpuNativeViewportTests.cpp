#include "CpuNativeViewport.hpp"
#include "FlowUi/Private/Core/managers/viewports/ViewportManagerAccess.hpp"
#include "FlowUi/Public/Core/application/App.hpp"
#include "FlowUi/Public/Core/managers/UiManager.hpp"
#include "RecordingRendererService.hpp"
#include "RecordingViewportController.hpp"
#include "TestHarness.hpp"

#include <algorithm>
#include <array>
#include <filesystem>
#include <memory>

namespace {
using namespace FlowUi;
namespace renderer = FlowUi::detail::renderer;
using FlowUi::test::requireValue;

constexpr ResourceKey cpuKey{"cpu.native"};
constexpr PixelExtent testExtent{3, 2};
constexpr std::array firstColor{std::byte{10}, std::byte{20}, std::byte{30}, std::byte{255}};
constexpr std::array secondColor{std::byte{38}, std::byte{50}, std::byte{95}, std::byte{255}};
constexpr std::array discardedColor{std::byte{245}, std::byte{231}, std::byte{207}, std::byte{255}};

[[nodiscard]] Status panel(UiManager& ui, ViewPortManager& viewports) {
	const auto texture = viewports.getTexture(cpuKey);
	if (!texture)
		return unexpectedError(texture.error());
	Clay_ElementDeclaration declaration{};
	declaration.layout.sizing = {.width = CLAY_SIZING_FIXED(60), .height = CLAY_SIZING_FIXED(40)};
	declaration.image.imageData = ui.imageData(*texture);
	CLAY(CLAY_ID("cpu-native-panel"), declaration) {}
	return {};
}

[[nodiscard]] auto latestPixels(ViewPortManager& viewports, ResourceKey key = cpuKey) {
	const auto* controller = renderer::ViewportManagerAccess::registry(viewports);
	FLOWUI_CHECK(controller && controller->storage);
	const auto& record = controller->records.at(key.value);
	const auto image = std::ranges::max_element(record.active.images, {},
		&FlowUi::test::recording_resources::RecordingViewportImageResource::contentRevision);
	FLOWUI_CHECK(image != record.active.images.end() && image->contentRevision != 0);
	const auto native = controller->storage->nativeImage(image->image);
	FLOWUI_CHECK(native.nativeImage && native.width == testExtent.width && native.height == testExtent.height);
	return native.nativeImage.bytes;
}

void verifyCpuViewport() {
	ViewPortManager detached;
	FLOWUI_CHECK(!detached.capabilities().nativeViewports && !cpu::getNativeResources(detached));
	AppConfig configuration;
	configuration.resources.roots.emplace_back(std::filesystem::path(FLOWUI_RECORDING_SOURCE_DIRECTORY) / "assets");
	auto app = requireValue(makeApplication(configuration));
	auto& viewports = requireValue(app.viewPorts()).get();
	FLOWUI_CHECK(viewports.capabilities().nativeViewports);
	const auto roots = requireValue(cpu::getNativeResources(viewports));
	FLOWUI_CHECK(roots.graphicsDomainIdentity && roots.deviceEpoch);
	auto* service = FlowUi::test::recording_resources::RendererService::activeService();
	FLOWUI_CHECK(service);
	bool reject = false;
	auto firstRow = firstColor;
	uint32_t attempts = 0;
	const auto paint = [&](cpu::NativeViewportContext& context) noexcept -> Status {
		++attempts;
		const auto rowBytes = static_cast<size_t>(testExtent.width) * firstColor.size();
		if (context.extent != testExtent || context.rowStride <= rowBytes ||
			context.pixels.size() != context.rowStride * testExtent.height)
			return unexpectedError(makeError(ErrorCode::ViewportRecordingFailed, ErrorSite::ViewportRecord));
		for (uint32_t row = 0; row < testExtent.height; ++row) {
			const auto& color = row == 0 ? firstRow : secondColor;
			const auto rowPixels = context.pixels.subspan(row * context.rowStride, context.rowStride);
			for (uint32_t column = 0; column < testExtent.width; ++column)
				std::ranges::copy(color, rowPixels.begin() + column * color.size());
			if (!std::ranges::all_of(rowPixels.subspan(rowBytes),
				[](std::byte padding) { return padding == std::byte{0xa5}; }))
				return unexpectedError(makeError(ErrorCode::ViewportRecordingFailed, ErrorSite::ViewportRecord));
		}
		if (reject)
			return unexpectedError(makeError(ErrorCode::ViewportRecordingFailed, ErrorSite::ViewportRecord));
		return {};
	};
	const NativeViewportUiSettings settings{.pixelExtent = testExtent,
		.sizingPolicy = ViewportSizingPolicy::FixedPixels};
	FLOWUI_CHECK(requireValue(cpu::createNativeViewport(viewports, cpuKey, settings,
		cpu::NativeViewportCallback::create(paint))));
	const auto* native = requireValue(viewports.getViewPort(cpuKey));
	FLOWUI_CHECK(native);
	const auto runFrame = [&] {
		return app.runFrame([&](UiManager& ui, WindowId) { return panel(ui, viewports); });
	};
	FLOWUI_CHECK(runFrame());
	FLOWUI_CHECK(attempts == 1);
	auto pixels = latestPixels(viewports);
	FLOWUI_CHECK(pixels.size() == testExtent.width * testExtent.height * firstColor.size());
	for (uint32_t row = 0; row < testExtent.height; ++row)
		for (uint32_t column = 0; column < testExtent.width; ++column)
			FLOWUI_CHECK(std::ranges::equal(pixels.subspan(
				(row * testExtent.width + column) * firstColor.size(), firstColor.size()),
				row == 0 ? firstColor : secondColor));
	service->advanceCompletions();
	FLOWUI_CHECK(app.pollEvents());
	firstRow = discardedColor;
	reject = true;
	const auto rejected = runFrame();
	FLOWUI_CHECK(!rejected && rejected.error().code == ErrorCode::ViewportRecordingFailed);
	FLOWUI_CHECK(attempts == 2 && std::ranges::equal(latestPixels(viewports).first(firstColor.size()), firstColor));
	reject = false;
	const auto hidden = requireValue(viewports.requestProduction(native->imageSource()));
	FLOWUI_CHECK(app.minimize_window(app.mainWindowId()));
	FLOWUI_CHECK(app.pollEvents());
	FLOWUI_CHECK(attempts == 3 && std::ranges::equal(latestPixels(viewports).first(discardedColor.size()), discardedColor));
	const auto accepted = requireValue(viewports.pollProduction(hidden));
	FLOWUI_CHECK(accepted.state == ViewportProductionState::Accepted && accepted.submissionSerial &&
		accepted.extent == testExtent);
	service->advanceCompletions();
	FLOWUI_CHECK(app.pollEvents());
	const auto completed = requireValue(viewports.pollProduction(hidden));
	FLOWUI_CHECK(completed.state == ViewportProductionState::Completed &&
		completed.submissionSerial == accepted.submissionSerial);
	FLOWUI_CHECK(viewports.releaseProduction(hidden));
}

void verifyHiddenNativeRootOwnsTypedDependency() {
	constexpr ResourceKey typedKey{"cpu.native.typed-input"};
	constexpr ResourceKey nativeKey{"cpu.native.dependent"};
	using Payload = std::unique_ptr<std::byte>;
	AppConfig configuration;
	configuration.resources.roots.emplace_back(std::filesystem::path(FLOWUI_RECORDING_SOURCE_DIRECTORY) / "assets");
	auto app = requireValue(makeApplication(configuration));
	auto& viewports = requireValue(app.viewPorts()).get();
	auto* service = FlowUi::test::recording_resources::RendererService::activeService();
	FLOWUI_CHECK(service);
	std::byte shade{};
	uint32_t commonInvocations = 0;
	uint32_t nativeInvocations = 0;
	auto renderCommon = [&](ViewportContext&, const Payload& payload) noexcept
		-> Result<std::array<ViewportPrimitive, 0>> {
		++commonInvocations;
		shade = *payload;
		return std::array<ViewportPrimitive, 0>{};
	};
	const auto typed = requireValue(viewports.registerCommon(
		CommonViewportDefinition<Payload, decltype(renderCommon)>{
			.key = typedKey, .render = std::move(renderCommon)}));
	const std::array inputs{typed.imageSource()};
	const NativeViewportUiSettings settings{.inputs = {inputs}, .pixelExtent = testExtent,
		.sizingPolicy = ViewportSizingPolicy::FixedPixels};
	FLOWUI_CHECK(requireValue(cpu::createNativeViewport(viewports, nativeKey, settings,
		cpu::NativeViewportCallback::create([&](cpu::NativeViewportContext& context) noexcept -> Status {
			if (commonInvocations != nativeInvocations + 1)
				return unexpectedError(makeError(ErrorCode::ViewportRecordingFailed, ErrorSite::ViewportRecord));
			++nativeInvocations;
			context.pixels.front() = shade;
			return {};
		}))));
	const auto* native = requireValue(viewports.getViewPort(nativeKey));
	FLOWUI_CHECK(native);
	const auto incompleteRequest = viewports.requestProduction(native->imageSource());
	FLOWUI_CHECK(!incompleteRequest &&
		incompleteRequest.error().code == ErrorCode::ViewportPayloadMissing);
	auto request = requireValue(viewports.productionRequest());
	const auto root = requireValue(request.bind(native->imageSource()));
	const auto missing = request.submit(root);
	FLOWUI_CHECK(!missing && missing.error().code == ErrorCode::ViewportPayloadMissing);
	FLOWUI_CHECK(commonInvocations == 0 && nativeInvocations == 0);

	const auto owned = std::byte{127};
	FLOWUI_CHECK(request.bind(typed, std::make_unique<std::byte>(owned)));
	auto duplicate = std::make_unique<std::byte>(std::byte{98});
	FLOWUI_CHECK(!request.bind(typed, std::move(duplicate)) && duplicate);
	const auto ticket = requireValue(request.submit(root));
	FLOWUI_CHECK(app.minimize_window(app.mainWindowId()));
	FLOWUI_CHECK(app.pollEvents());
	FLOWUI_CHECK(commonInvocations == 1 && nativeInvocations == 1);
	FLOWUI_CHECK(latestPixels(viewports, nativeKey).front() == owned);
	service->advanceCompletions();
	FLOWUI_CHECK(app.pollEvents());
	FLOWUI_CHECK(requireValue(viewports.pollProduction(ticket)).state == ViewportProductionState::Completed);
	FLOWUI_CHECK(viewports.releaseProduction(ticket));
}
} // namespace

int main() {
	FlowUi::test::Runner runner;
	runner.run("native CPU pixels publish only for accepted visible and hidden attempts", verifyCpuViewport);
	runner.run("hidden native roots own typed common dependencies", verifyHiddenNativeRootOwnsTypedDependency);
	return runner.finish();
}
