constexpr ResourceKey cpuKey{"cpu.native"};
constexpr PixelExtent testExtent{3, 2};
constexpr std::array firstColor{std::byte{10}, std::byte{20}, std::byte{30}, std::byte{255}};
constexpr std::array secondColor{std::byte{38}, std::byte{50}, std::byte{95}, std::byte{255}};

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
	const auto image = std::ranges::max_element(
		record.active.images, {},
		&FlowUi::test::recording_resources::RecordingViewportImageResource::contentRevision);
	FLOWUI_CHECK(image != record.active.images.end() && image->contentRevision != 0);
	const auto native = controller->storage->nativeImage(image->image);
	FLOWUI_CHECK(native.nativeImage && native.width == testExtent.width &&
				 native.height == testExtent.height);
	return native.nativeImage.bytes;
}

void verifyCpuViewport() {
	bool reject = false;
	uint32_t attempts = 0;
	const auto paint = [&](cpu::NativeViewportContext& context) noexcept -> Status {
		++attempts;
		const auto rowBytes = static_cast<size_t>(testExtent.width) * firstColor.size();
		if (context.extent != testExtent || context.rowStride <= rowBytes ||
			context.pixels.size() != context.rowStride * testExtent.height)
			return unexpectedError(
				makeError(ErrorCode::ViewportRecordingFailed, ErrorSite::ViewportRecord));
		for (uint32_t row = 0; row < testExtent.height; ++row) {
			const auto& color = row == 0 ? firstColor : secondColor;
			const auto rowPixels =
				context.pixels.subspan(row * context.rowStride, context.rowStride);
			for (uint32_t column = 0; column < testExtent.width; ++column)
				std::ranges::copy(color, rowPixels.begin() + column * color.size());
			if (!std::ranges::all_of(rowPixels.subspan(rowBytes),
									 [](std::byte padding) { return padding == std::byte{0xa5}; }))
				return unexpectedError(
					makeError(ErrorCode::ViewportRecordingFailed, ErrorSite::ViewportRecord));
		}
		if (reject)
			return unexpectedError(
				makeError(ErrorCode::ViewportRecordingFailed, ErrorSite::ViewportRecord));
		return {};
	};
	const NativeViewportUiSettings settings{.pixelExtent = testExtent,
											.sizingPolicy = ViewportSizingPolicy::FixedPixels};

	unsigned setupCalls = 0;
	auto runtime = bind(makeLaunch(
		configuration(),
		[](AppService& app, UiManager& ui) {
			return panel(ui, require(app.viewPorts(app.mainWindowId())).get());
		},
		[&](AppService& app) -> Status {
			++setupCalls;
			auto& viewports = require(app.viewPorts(app.mainWindowId())).get();
			const auto roots = require(cpu::getNativeResources(viewports));
			FLOWUI_CHECK(roots.graphicsDomainIdentity && roots.deviceEpoch);
			FLOWUI_CHECK(require(cpu::createNativeViewport(
				viewports, cpuKey, settings, cpu::NativeViewportCallback::create(paint))));
			return {};
		}));
	start(*runtime, setupCalls);
	auto& app = RuntimeAccess::service(*runtime);
	auto& viewports = require(app.viewPorts(app.mainWindowId())).get();
	FLOWUI_CHECK(
		std::holds_alternative<RuntimeWake>(runtime->advance(FrameOpportunity::Available)));
	FLOWUI_CHECK(attempts == 1);
	auto pixels = latestPixels(viewports);
	FLOWUI_CHECK(pixels.size() == testExtent.width * testExtent.height * firstColor.size());
	for (uint32_t row = 0; row < testExtent.height; ++row)
		for (uint32_t column = 0; column < testExtent.width; ++column)
			FLOWUI_CHECK(std::ranges::equal(
				pixels.subspan((row * testExtent.width + column) * firstColor.size(),
							   firstColor.size()),
				row == 0 ? firstColor : secondColor));

	RuntimeAccess::renderer(*runtime).advanceCompletions();
	reject = true;
	const auto progress = runtime->advance(FrameOpportunity::Available);
	const auto status =
		std::holds_alternative<Status>(progress) ? std::get<Status>(progress) : finish(*runtime);
	FLOWUI_CHECK(!status && status.error().code == ErrorCode::ViewportRecordingFailed &&
				 attempts == 2);
}
