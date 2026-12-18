#include "Fixtures.hpp"
#include "DeterministicTextLayoutProvider.hpp"
#include "DistinctFontMsdfProvider.hpp"
#include "DistinctIconRasterProvider.hpp"
#include "support/Results.hpp"

#include "FlowUi/Private/Core/Service/managers/fonts/FontCatalogController.hpp"
#include "FlowUi/Private/Core/Service/managers/icons/IconManagerAccess.hpp"
#include "FlowUi/Private/Core/UserInterface/text/TextLayoutService.hpp"
#include <array>
#include <deque>
namespace {
using namespace FlowUi;
namespace text = detail::text;
using Provider = test::DeterministicTextLayoutProvider;
static_assert(std::derived_from<text::ActiveTextLayoutProvider, Provider>);

struct Fixture {
	std::deque<Font::FontFaceData> fonts;
	detail::manager_storage::FontFrameView view;
	text::TextLayoutService service;
	Fixture() {
		Font::FontVariantData variant;
		variant.fontSizePx = 10;
		variant.emSize = 10;
		variant.ascender = 8;
		variant.lineHeight = 12;
		variant.distanceRange = 4;
		variant.glyphs.emplace_back(Font::GlyphData{.codepoint = 'A',
													.planeRight = 5,
													.planeTop = 8,
													.imageLeft = 10,
													.imageRight = 15,
													.imageTop = 8,
													.advanceX = 6});
		variant.unicodeToGlyphIndex.emplace('A', 0);
		Font::FontFaceData face;
		face.atlasLayer = 3;
		face.atlasWidth = face.atlasHeight = 100;
		face.sourceAtlasWidth = face.sourceAtlasHeight = 50;
		face.variants.emplace_back(std::move(variant));
		fonts.emplace_back(std::move(face));
		view.fonts = &fonts;
		view.fontCount = 1;
		view.publicationRevision = 1;
		Provider::mode = Provider::Mode::Valid;
		Provider::calls = 0;
	}
	[[nodiscard]] text::TextLayoutRequest request() const noexcept {
		return {.text = "AA", .fontView = &view, .includeGlyphGeometry = true};
	}
};

void testCustomProviderDrivesFacadeCacheAndCoreFinalization() {
	Fixture fixture;
	auto request = fixture.request();
	const auto first = fixture.service.layout(request);
	FLOWUI_CHECK(first.success && Provider::calls == 1);
	FLOWUI_CHECK(first.glyphs.size() == 2 && std::fabs(first.measuredAdvance - 18) < .001f);
	FLOWUI_CHECK(std::fabs(first.glyphs[0].x - 2) < .001f);
	FLOWUI_CHECK(std::fabs(first.glyphs[1].x - 11) < .001f);
	FLOWUI_CHECK(first.glyphs[0].codepoint == 0);
	FLOWUI_CHECK(std::fabs(first.glyphs[0].u0 - .1f) < .001f);
	FLOWUI_CHECK(first.atlasLayer == 3 && first.distanceRangePx == 4);
	FLOWUI_CHECK(fixture.service.layout(request).success && Provider::calls == 1);
	request.text = "AAA";
	FLOWUI_CHECK(fixture.service.layout(request).success && Provider::calls == 2);
	++fixture.view.publicationRevision;
	FLOWUI_CHECK(fixture.service.layout(request).success && Provider::calls == 3);
	FLOWUI_CHECK(fixture.service.cacheEntryCount() == 1);
	fixture.service.clear();
	FLOWUI_CHECK(fixture.service.layout(request).success && Provider::calls == 4);
}

void testCustomFailuresRejectBeforeCachingAndClearUncachedData() {
	Fixture fixture;
	const auto request = fixture.request();
	for (const auto mode : {Provider::Mode::InvalidGlyph, Provider::Mode::InvalidRange,
							Provider::Mode::Nonfinite, Provider::Mode::FailureAllocation,
							Provider::Mode::FailureForeign, Provider::Mode::FailureKnown}) {
		fixture.service.clear();
		Provider::mode = mode;
		bool caught = false;
		try {
			const auto& result = fixture.service.layout(request);
			FLOWUI_CHECK(!result.success);
		} catch (const FlowUiException& error) {
			caught = true;
			const ErrorCode expected =
				mode == Provider::Mode::FailureAllocation ? ErrorCode::AllocationFailed
				: mode == Provider::Mode::FailureForeign  ? ErrorCode::ForeignExceptionObserved
														  : ErrorCode::AssetPayloadInvalid;
			FLOWUI_CHECK(error.error().code == expected);
			FLOWUI_CHECK(error.error().site == (mode == Provider::Mode::FailureKnown
													? ErrorSite::FontParse
													: ErrorSite::TextLayoutCompute));
			if (mode == Provider::Mode::FailureKnown)
				FLOWUI_CHECK(error.error().subject == 321);
		}
		FLOWUI_CHECK(caught && fixture.service.cacheEntryCount() == 0);
		Provider::mode = Provider::Mode::Valid;
		FLOWUI_CHECK(fixture.service.layout(request).success);
	}
	fixture.service.clear();
	auto missing = request;
	missing.fontView = nullptr;
	const auto& result = fixture.service.layout(missing);
	FLOWUI_CHECK(!result.success && result.glyphs.empty() && result.caretStops.empty());
}
} // namespace

namespace FlowUi::test {
std::vector<std::byte> makeFont() {
	DistinctFontMsdfProvider provider;
	const std::array source{std::byte{1}, std::byte{2}, std::byte{3}};
	auto baked = requireValue(provider.bake(
		{.sourceBytes = source, .faceName = "Fixture", .pixelSize = 18, .pixelRange = 6}));
	const auto bytes = requireValue(provider.encodeBaked(baked.asset));
	const auto decoded = requireValue(provider.loadBaked(bytes));
	FLOWUI_CHECK(decoded.atlas.pixels == baked.asset.atlas.pixels);
	FLOWUI_CHECK(decoded.variants.size() == 1 && decoded.variants.front().glyphs.size() == 95);
	FLOWUI_CHECK(decoded.variants.front().name == "Fixture");
	FLOWUI_CHECK(!bytes.empty());
	const auto truncated = provider.loadBaked(std::span(bytes).first(bytes.size() - 1));
	FLOWUI_CHECK(!truncated && truncated.error().code == ErrorCode::AssetPayloadInvalid);
	DistinctFontMsdfProvider::loadCalls = 0;
	return bytes;
}

void rejectFont(bool reject) noexcept {
	DistinctFontMsdfProvider::invalidOutput = reject;
}

Status checkIconRollback(IconManager& icons) noexcept {
	using Access = detail::icon::IconManagerAccess;
	const auto& atlas = Access::controller(icons);
	if (atlas.atlasPages.empty())
		return unexpectedError(
			makeError(ErrorCode::InternalInvariantBroken, ErrorSite::IconPublishAtlas));
	const auto initialArea = atlas.atlasPages.front().usedArea;
	const auto initialCount = atlas.variantsByKeyAndSize.size();
	DistinctIconRasterProvider::corruptRaster = true;
	const auto rejected = detail::catchResult<Status>(ErrorSite::IconRasterize, [&]() -> Status {
		const auto& variant = Access::variant(icons, "probe.svg", 24, 24);
		if (!variant.texture)
			return unexpectedError(
				makeError(ErrorCode::InternalInvariantBroken, ErrorSite::IconPublishAtlas));
		return {};
	});
	DistinctIconRasterProvider::corruptRaster = false;
	if (!expect(!rejected && rejected.error().code == ErrorCode::IconRasterInvalid &&
					rejected.error().site == ErrorSite::IconRasterize &&
					atlas.variantsByKeyAndSize.size() == initialCount &&
					atlas.atlasPages.front().usedArea == initialArea,
				"icon.failed_request_preserves_atlas"))
		return unexpectedError(
			makeError(ErrorCode::InternalInvariantBroken, ErrorSite::IconPublishAtlas));
	return detail::catchResult<Status>(ErrorSite::IconRasterize, [&]() -> Status {
		const auto& retry = Access::variant(icons, "probe.svg", 24, 24);
		if (!expect(retry.texture && atlas.variantsByKeyAndSize.size() == initialCount + 1,
					"icon.successful_retry_publishes_once"))
			return unexpectedError(
				makeError(ErrorCode::InternalInvariantBroken, ErrorSite::IconPublishAtlas));
		return {};
	});
}

void verifyRetirement() {
	FLOWUI_CHECK(DistinctFontMsdfProvider::bakeCalls == 1);
	FLOWUI_CHECK(DistinctFontMsdfProvider::encodeCalls == 1);
	FLOWUI_CHECK(DistinctFontMsdfProvider::loadCalls >= 3);
	FLOWUI_CHECK(DeterministicTextLayoutProvider::calls > 0);
	FLOWUI_CHECK(DistinctIconRasterProvider::parseCalls > 0);
	FLOWUI_CHECK(DistinctIconRasterProvider::rasterCalls > 0);
	FLOWUI_CHECK(DistinctIconRasterProvider::liveDocuments == 0);
	FLOWUI_CHECK(DistinctIconRasterProvider::destroyedDocuments ==
				 DistinctIconRasterProvider::parseCalls);
	checkpoint("providers.app");
	event("providers.cache");
	testCustomProviderDrivesFacadeCacheAndCoreFinalization();
	event("providers.failure");
	testCustomFailuresRejectBeforeCachingAndClearUncachedData();
}
} // namespace FlowUi::test
