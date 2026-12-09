#include "../TestHarness.hpp"

#include "FlowUi/Public/Core/managers/FontManager.hpp"
#include "FlowUi/Public/Core/managers/ViewPortManager.hpp"
#if FLOWUI_PUBLIC_VULKAN_INTEROP
#include "FlowUi/Public/Providers/renderer/vulkan/Viewport.hpp"
#endif

#include <concepts>
#include <type_traits>
#include <utility>

namespace {

using namespace FlowUi;

static_assert(noexcept(std::declval<const FontManager&>().getAtlasResource()));
static_assert(std::same_as<decltype(std::declval<const FontManager&>().getAtlasResource()),
						   Result<Font::AtlasPublication>>);
static_assert(noexcept(std::declval<const FontManager&>().managedGlyph(0u, 0u)));
static_assert(std::same_as<decltype(std::declval<const FontManager&>().managedGlyph(0u, 0u)),
						   Result<ManagedGlyphMetrics>>);
static_assert(noexcept(std::declval<const FontManager&>().glyphCatalogue(0u)));
static_assert(std::same_as<decltype(std::declval<const FontManager&>().glyphCatalogue(0u)),
						   Result<std::vector<ManagedGlyphMetrics>>>);
static_assert(noexcept(Font::FontVariantData::kerningKey(65, 66)));
static_assert(noexcept(std::declval<const Font::FontVariantData&>().kerningAdvance(65, 66)));
static_assert(noexcept(std::declval<const Font::FontFaceData&>().defaultVariant()));

void verifyDetachedFontAtlas() {
	FontManager fonts;
	const auto atlas = fonts.getAtlasResource();
	FLOWUI_CHECK(!atlas);
	FLOWUI_CHECK(atlas.error().code == ErrorCode::ObjectNotInitialized);
	FLOWUI_CHECK(atlas.error().site == ErrorSite::FontLookupFamily);
	FLOWUI_CHECK(!fonts.managedGlyph(0u, 0u));
	FLOWUI_CHECK(!fonts.glyphCatalogue(0u));
}

void verifyBorrowedFontValues() {
	Font::FontVariantData variant;
	FLOWUI_CHECK(variant.kerningAdvance(65, 66) == 0);
	variant.kerningPairs.emplace(Font::FontVariantData::kerningKey(65, 66), -0.25f);
	FLOWUI_CHECK(variant.kerningAdvance(65, 66) == -0.25f);
	Font::FontFaceData face;
	FLOWUI_CHECK(face.defaultVariant() == nullptr);
	face.variants.emplace_back(std::move(variant));
	face.defaultVariantIndex = 0;
	FLOWUI_CHECK(face.defaultVariant() == std::addressof(face.variants.front()));
	face.defaultVariantIndex = 1;
	FLOWUI_CHECK(face.defaultVariant() == nullptr);
}

#if FLOWUI_PUBLIC_VULKAN_INTEROP
static_assert(noexcept(std::declval<ViewPort&>().clearPrepareCallback()));
static_assert(!noexcept(std::declval<ViewPort&>().setClearColor(0, 0, 0, 1)));
static_assert(!noexcept(std::declval<ViewPort&>().setClearEveryFrame(true)));
static_assert(noexcept(std::declval<const ViewPort&>().getSize()));
static_assert(noexcept(std::declval<const ViewPort&>().clearEveryFrame()));
static_assert(noexcept(vulkan::getNativeResources(std::declval<const ViewPortManager&>())));

struct CallableCopyFailure {
	int marker = 73;
};

struct ThrowingCallable {
	int* invocationCount;
	bool* failCopy;

	ThrowingCallable(int& invocations, bool& failure) noexcept
		: invocationCount(&invocations), failCopy(&failure) {}

	ThrowingCallable(const ThrowingCallable& source)
		: invocationCount(source.invocationCount), failCopy(source.failCopy) {
		if (*failCopy) throw CallableCopyFailure{};
	}

	[[nodiscard]] Status operator()(CommonViewportContext&) const noexcept {
		++*invocationCount;
		return {};
	}
};
static_assert(noexcept(
	std::declval<ViewPort&>().setPrepareCallback(std::declval<const ThrowingCallable&>())));

void verifyViewportConfigurationChannels() {
	ViewPort viewport;
	const auto checkDetached = [](Status status) {
		FLOWUI_CHECK(!status);
		FLOWUI_CHECK(status.error().code == ErrorCode::ViewportDetached);
		FLOWUI_CHECK(status.error().site == ErrorSite::ViewportConfigure);
	};
	checkDetached(viewport.clearPrepareCallback());
	checkDetached(viewport.setClearColor(1, 0, 0, 1));
	checkDetached(viewport.setClearEveryFrame(false));
	FLOWUI_CHECK(viewport.clearEveryFrame());
	FLOWUI_CHECK(!viewport.hasPrepareCallback());
	FLOWUI_CHECK(viewport.clearColor() == (std::array<float, 4>{0, 0, 0, 0}));

	int invocations = 0;
	bool failCopy = false;
	ThrowingCallable callable(invocations, failCopy);
	checkDetached(viewport.setPrepareCallback(callable));
	failCopy = true;
	const auto failedCopy = viewport.setPrepareCallback(callable);
	FLOWUI_CHECK(!failedCopy);
	FLOWUI_CHECK(failedCopy.error().code == ErrorCode::ForeignExceptionObserved);
	FLOWUI_CHECK(failedCopy.error().site == ErrorSite::ViewportConfigure);
	FLOWUI_CHECK(invocations == 0);
	FLOWUI_CHECK(!viewport.hasPrepareCallback());

	ViewPortManager viewports;
	FLOWUI_CHECK(!viewports.capabilities().nativeViewports);
	const auto interop = vulkan::getNativeResources(viewports);
	FLOWUI_CHECK(!interop);
	FLOWUI_CHECK(interop.error().code == ErrorCode::ObjectNotInitialized);
	FLOWUI_CHECK(interop.error().site == ErrorSite::ViewportLookup);
}
#endif

} // namespace

int main() {
	FlowUi::test::Runner runner;
	runner.run("detached font atlas keeps its checked R contract", verifyDetachedFontAtlas);
	runner.run("borrowed font values preserve ordinary absence outcomes", verifyBorrowedFontValues);
#if FLOWUI_PUBLIC_VULKAN_INTEROP
	runner.run("viewport configuration reports detached and callback-copy errors",
			   verifyViewportConfigurationChannels);
#endif
	return runner.finish();
}
