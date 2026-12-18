#include "../runtime/PublicFixture.hpp"
#include "FlowUi/Public/Core/Service/managers/IconManager.hpp"
#include "FlowUi/Public/Core/Service/resources/Resources.hpp"

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <limits>
#include <span>
#include <utility>

namespace {
using namespace FlowUi;
using namespace FlowUi::test::runtime;
namespace fs = std::filesystem;

template <class Value>
[[nodiscard]] Value require(Result<Value> result,
							std::source_location location = std::source_location::current()) {
	if (!result) {
		const auto message = result.error().message();
		std::fprintf(stderr, "%s:%u: %.*s (site %u)\n", location.file_name(), location.line(),
					 static_cast<int>(message.size()), message.data(),
					 static_cast<unsigned>(result.error().site));
		std::abort();
	}
	return std::move(*result);
}

template <class Value>
void expectError(const Result<Value>& result, ErrorCode code,
				 std::source_location location = std::source_location::current()) {
	check(!result && result.error().code == code, "unexpected error code", location);
}

// Two RGBA PNGs with different source dimensions expose a working-directory fallback.
constexpr unsigned char narrowPng[]{
	0x89, 0x50, 0x4e, 0x47, 0x0d, 0x0a, 0x1a, 0x0a, 0x00, 0x00, 0x00, 0x0d, 0x49, 0x48,
	0x44, 0x52, 0x00, 0x00, 0x00, 0x01, 0x00, 0x00, 0x00, 0x01, 0x08, 0x06, 0x00, 0x00,
	0x00, 0x1f, 0x15, 0xc4, 0x89, 0x00, 0x00, 0x00, 0x0d, 0x49, 0x44, 0x41, 0x54, 0x78,
	0x9c, 0x63, 0x48, 0xd8, 0x12, 0xd5, 0x00, 0x00, 0x04, 0xd5, 0x01, 0xef, 0xca, 0xba,
	0xce, 0x52, 0x00, 0x00, 0x00, 0x00, 0x49, 0x45, 0x4e, 0x44, 0xae, 0x42, 0x60, 0x82};
constexpr unsigned char widePng[]{
	0x89, 0x50, 0x4e, 0x47, 0x0d, 0x0a, 0x1a, 0x0a, 0x00, 0x00, 0x00, 0x0d, 0x49, 0x48, 0x44,
	0x52, 0x00, 0x00, 0x00, 0x02, 0x00, 0x00, 0x00, 0x01, 0x08, 0x06, 0x00, 0x00, 0x00, 0xf4,
	0x22, 0x7f, 0x8a, 0x00, 0x00, 0x00, 0x0e, 0x49, 0x44, 0x41, 0x54, 0x78, 0x9c, 0x63, 0x38,
	0xb0, 0x25, 0xaa, 0x01, 0x84, 0x01, 0x15, 0xe1, 0x04, 0x9d, 0x53, 0xb2, 0x74, 0xb9, 0x00,
	0x00, 0x00, 0x00, 0x49, 0x45, 0x4e, 0x44, 0xae, 0x42, 0x60, 0x82};
constexpr auto svg = R"(<svg width="4" height="4"><rect width="4" height="4"/></svg>)";

void writeFile(const fs::path& path, std::span<const unsigned char> bytes) {
	std::ofstream stream(path, std::ios::binary);
	stream.write(reinterpret_cast<const char*>(bytes.data()),
				 static_cast<std::streamsize>(bytes.size()));
	stream.close();
	FLOWUI_RUNTIME_CHECK(stream);
}

[[nodiscard]] FontFamilyCreateInfo studioFamily() {
	return {.faces = {{.path = "fonts/Body.arfont", .name = "Body"},
					  {.path = "fonts/BodyBold.arfont", .weight = 700, .name = "Bold"},
					  {.path = "fonts/Italic.arfont", .style = FontStyle::Italic, .name = "Italic"},
					  {.path = "fonts/BoldItalic.arfont",
					   .weight = 700,
					   .style = FontStyle::Italic,
					   .name = "BoldItalic"}}};
}

struct Fixtures {
	const fs::path original = fs::current_path();
	const fs::path directory =
		original / ("manager-files-" +
					std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
	const fs::path assets = directory / "Studio assets";
	const fs::path working = directory / "working";
	const fs::path inter = fs::absolute(require(locate_resource("fonts/Inter.arfont")));
	const std::vector<unsigned char> bytes = require(read_file_bytes(inter));

	Fixtures() {
		FLOWUI_RUNTIME_CHECK(fs::create_directory(directory));
		for (const auto& parent : {assets, working}) {
			fs::create_directories(parent / "images");
			fs::create_directories(parent / "icons");
			fs::create_directories(parent / "fonts");
		}
		writeFile(assets / "images/hero.png", widePng);
		writeFile(assets / "images/logo.png", narrowPng);
		writeFile(working / "images/hero.png", narrowPng);
		writeFile(working / "images/missing.png", narrowPng);
		std::ofstream(assets / "images/empty.png");
		std::ofstream(assets / "images/bad.png") << "png";
		std::ofstream(assets / "icons/check.svg") << svg;
		std::ofstream(assets / "icons/bad.svg") << "invalid";
		std::ofstream(working / "icons/missing.svg") << svg;
		for (const auto& face : studioFamily().faces)
			writeFile(assets / face.path, bytes);
		writeFile(working / "fonts/missing.arfont", bytes);
		std::ofstream(assets / "fonts/empty.arfont");
		writeFile(assets / "fonts/bad.arfont", std::span(bytes).first(16));
		writeFile(assets / "fonts/Inter.arfont", bytes);
		fs::current_path(working);
	}

	~Fixtures() {
		std::error_code error;
		fs::current_path(original, error);
		fs::remove_all(directory, error);
	}

	[[nodiscard]] AppConfig config() const {
		AppConfig result;
		result.renderer.enableValidation = false;
		result.renderer.enableDebugUtils = false;
		result.prefer_baked_capacities = false;
		result.ui.fontAtlasSize = 768;
		result.resources.roots = {inter.parent_path().parent_path()};
		result.resources.use_platform_defaults = false;
		result.resources.use_build_directory = false;
		result.resources.applicationRoot = assets;
		result.errors.observer.mode = ErrorReportingMode::SinkOnly;
		result.errors.policy.defaultFont = DefaultFontFailurePolicy::FailAppImmediately;
		return result;
	}
};

void verifyImages(AppService& app, const Fixtures& files) {
	auto& images = require(app.images()).get();
	FLOWUI_RUNTIME_CHECK(require(images.registerImage("hero", "images/hero.png")));
	const auto hero = require(images.getTexture("hero"));
	FLOWUI_RUNTIME_CHECK(hero.handle && hero.sourceWidth == 2);
	FLOWUI_RUNTIME_CHECK(require(images.register_image_file("logo", "images/logo.png")));
	FLOWUI_RUNTIME_CHECK(require(images.getTexture("logo")).sourceWidth == 1);
	test::checkpoint("image.lookup");
	FLOWUI_RUNTIME_CHECK(!images.registerImage("hero", "images/missing.png"));
	expectError(images.registerImage("hero", "images"), ErrorCode::AssetNotFound);
#if !defined(_WIN32)
	const auto denied = files.assets / "images/denied.png";
	writeFile(denied, narrowPng);
	fs::permissions(denied, fs::perms::none);
	// Privileged test processes may retain read access regardless of file mode.
	if (!std::ifstream(denied))
		expectError(images.registerImage("hero", "images/denied.png"), ErrorCode::AssetOpenFailed);
#endif
	expectError(images.registerImage("hero", "images/bad.png"), ErrorCode::ImageDecodeFailed);
	expectError(images.registerImage("hero", "images/empty.png"), ErrorCode::ImageDecodeFailed);
	expectError(images.registerImage("hero", "../working/images/hero.png"),
				ErrorCode::AssetPathInvalid);
	expectError(images.registerImage({}, "../bad"), ErrorCode::InvalidResourceKey);
	FLOWUI_RUNTIME_CHECK(require(images.getTexture("hero")).handle == hero.handle);
	test::checkpoint("image.rollback");
	FLOWUI_RUNTIME_CHECK(
		!require(images.register_image_file("hero", files.working / "images/hero.png")));
	const auto replaced = require(images.getTexture("hero"));
	FLOWUI_RUNTIME_CHECK(replaced.handle == hero.handle && replaced.sourceWidth == 1);
	test::checkpoint("image.replace");
	FLOWUI_RUNTIME_CHECK(require(images.removeImage("hero")) && !require(images.contains("hero")));
	FLOWUI_RUNTIME_CHECK(require(images.registerImage("hero", "images/hero.png")));
	FLOWUI_RUNTIME_CHECK(require(images.getTexture("hero")).handle != hero.handle);
	test::checkpoint("image.recreate");
}

#if FLOWUI_CONFIG_ICON_MANAGER
void verifyIcons(AppService& app, const Fixtures& files) {
	auto& icons = require(app.icons()).get();
	FLOWUI_RUNTIME_CHECK(require(icons.registerFromFile("check", "icons/check.svg")));
	FLOWUI_RUNTIME_CHECK(!require(icons.register_file("check", "icons/check.svg")));
	test::checkpoint("icon.identity");
	FLOWUI_RUNTIME_CHECK(!icons.registerFromFile("missing", "icons/missing.svg"));
	FLOWUI_RUNTIME_CHECK(!icons.registerFromFile("bad", "icons/bad.svg"));
	FLOWUI_RUNTIME_CHECK(
		require(icons.register_file("direct", files.working / "icons/missing.svg")));
	FLOWUI_RUNTIME_CHECK(require(icons.registerSvg("inline", svg)));
	expectError(icons.registerFromFile("bad", "../working/icons/missing.svg"),
				ErrorCode::AssetPathInvalid);
	FLOWUI_RUNTIME_CHECK(require(icons.textureRef("check")).handle);
	test::checkpoint("icon.sources");
}
#endif

void verifyFonts(AppService& app, const Fixtures& files) {
	auto& fonts = require(app.fonts()).get();
	const auto family = studioFamily();
	for (const auto& face : family.faces) {
		const auto id = require(fonts.resolveFont("Default", face.weight, face.style));
		const auto* loaded = fonts.getFontById(id);
		FLOWUI_RUNTIME_CHECK(loaded && loaded->name == face.name &&
							 loaded->sourcePath == files.assets / face.path);
		FLOWUI_RUNTIME_CHECK(loaded->defaultVariant()->unicodeToGlyphIndex.contains('A'));
	}
	const auto initialAtlas = require(fonts.getAtlasResource());
	FLOWUI_RUNTIME_CHECK(initialAtlas.layersUsed == 4);
	test::checkpoint("font.variants");
	auto failed = family;
	failed.faces.back().path = "fonts/bad.arfont";
	FLOWUI_RUNTIME_CHECK(!fonts.createFamily("later", failed));
	FLOWUI_RUNTIME_CHECK(require(fonts.getFamilyId("later")) ==
						 std::numeric_limits<FontFamilyId>::max());
	FLOWUI_RUNTIME_CHECK(!fonts.getFontById(4));
	const auto recovered = require(fonts.getAtlasResource());
	// Successful growth may have republished a larger image containing the original layers.
	FLOWUI_RUNTIME_CHECK(recovered.layersUsed == initialAtlas.layersUsed &&
						 recovered.bindingRevision >= initialAtlas.bindingRevision);
	test::checkpoint("font.rollback");
	for (const auto& face : family.faces) {
		const auto id = require(fonts.resolveFont("Default", face.weight, face.style));
		FLOWUI_RUNTIME_CHECK(fonts.getFontById(id)->name == face.name);
	}
	const auto later = require(fonts.createFamily("later", {.faces = {family.faces.front()}}));
	FLOWUI_RUNTIME_CHECK(require(fonts.resolveFont(later)) == 4);
	FLOWUI_RUNTIME_CHECK(require(fonts.getAtlasResource()).layersUsed == 5);
	test::checkpoint("font.retry");
	FLOWUI_RUNTIME_CHECK(!fonts.addFamilyFace(later, {.path = "fonts/missing.arfont"}));
	FLOWUI_RUNTIME_CHECK(!fonts.addFamilyFace(later, {.path = "fonts/empty.arfont"}));
	FLOWUI_RUNTIME_CHECK(!fonts.addFamilyFace(later, {.path = "assets/fonts/Inter.arfont"}));
	expectError(fonts.addFamilyFace(later, {.path = "../working/fonts/missing.arfont"}),
				ErrorCode::AssetPathInvalid);
	const auto absolute = require(fonts.addFamilyFace(later, {.path = files.inter}));
	FLOWUI_RUNTIME_CHECK(fonts.getFontById(absolute)->sourcePath == files.inter);
	test::checkpoint("font.paths");
	const auto baked = std::as_bytes(std::span(files.bytes));
	const auto fromBytes =
		require(fonts.addFamilyFace(later, {.path = "../bad", .baked_data = baked}));
	FLOWUI_RUNTIME_CHECK(fonts.getFontById(fromBytes)->sourcePath.empty());
	FLOWUI_RUNTIME_CHECK(
		!fonts.addFamilyFace(later, {.path = "fonts/Body.arfont", .baked_data = baked.first(16)}));
	test::checkpoint("font.bytes");
#if FLOWUI_CONFIG_RUNTIME_FONT_BAKING
	if (const auto* font = std::getenv("FLOWUI_TEST_SOURCE_FONT")) {
		const auto source = files.assets / "fonts/source.ttf";
		fs::copy_file(font, source);
		const auto generated = require(fonts.addFamilyFace(later, {.path = "fonts/source.ttf"}));
		FLOWUI_RUNTIME_CHECK(fonts.getFontById(generated)->sourcePath == source);
		test::checkpoint("source_font");
	}
#else
	expectError(fonts.addFamilyFace(later, {.path = "fonts/source.ttf"}),
				ErrorCode::AssetFormatUnsupported);
#endif
}

#if FLOWUI_CONFIG_DEV_MODE
void verifyCatalogues(AppService& app, const Fixtures& files) {
	fs::current_path(files.original);
	struct Evidence {
		const Fixtures& files;
		unsigned fonts = 0;
		bool hero = false;
	} evidence{files};
	FLOWUI_RUNTIME_CHECK(require(
		require(app.images())
			.get()
			.visitDevImages(&evidence, [](void* context, const ImageManager::DevImageView& image) {
				auto& owner = *static_cast<Evidence*>(context);
				if (image.key.value == ResourceKey{"hero"}.value) {
					const auto path = require(path_from_utf8(image.sourcePath));
					FLOWUI_RUNTIME_CHECK(path == owner.files.assets / "images/hero.png");
					FLOWUI_RUNTIME_CHECK(
						std::ranges::equal(require(read_file_bytes(path)), widePng));
					owner.hero = true;
				}
				return true;
			})));
	FLOWUI_RUNTIME_CHECK(require(
		require(app.fonts())
			.get()
			.visitDevFonts(&evidence, [](void* context, const FontManager::DevFontView& font) {
				auto& owner = *static_cast<Evidence*>(context);
				if (font.fontId < 4) {
					FLOWUI_RUNTIME_CHECK(font.face && font.face->sourcePath.parent_path() ==
														  owner.files.assets / "fonts");
					FLOWUI_RUNTIME_CHECK(require(read_file_bytes(font.face->sourcePath)) ==
										 owner.files.bytes);
					++owner.fonts;
				}
				return true;
			})));
	FLOWUI_RUNTIME_CHECK(evidence.hero && evidence.fonts == 4);
	fs::current_path(files.working);
}
#endif

void verifyRegistrations(const Fixtures& files) {
	expectError(ImageManager{}.registerImage("test", "../file"), ErrorCode::ObjectNotInitialized);
	expectError(FontManager{}.createFamily("test", {}), ErrorCode::ObjectNotInitialized);
#if FLOWUI_CONFIG_ICON_MANAGER
	expectError(IconManager{}.registerFromFile("test", "../file"), ErrorCode::ObjectNotInitialized);
#else
	expectError(IconManager{}.registerFromFile("test", "../file"),
				ErrorCode::UnsupportedBuildFeature);
#endif
	auto config = files.config();
	config.ui.defaultFontFamily = studioFamily();
	const auto result = run(config, buildFixture, [&](AppService& app) {
		verifyImages(app, files);
		test::checkpoint("images");
#if FLOWUI_CONFIG_ICON_MANAGER
		verifyIcons(app, files);
		test::checkpoint("icons");
#endif
		verifyFonts(app, files);
		test::checkpoint("fonts");
#if FLOWUI_CONFIG_DEV_MODE
		verifyCatalogues(app, files);
#endif
		return app.requestStop();
	});
	FLOWUI_RUNTIME_CHECK(completed(result));
	config.resources.applicationRoot.reset();
	config.ui.defaultFontFamily.faces = {{.path = "fonts/missing.arfont"}};
	const auto legacy = run(config, buildFixture, [](AppService& app) {
		auto& images = require(app.images()).get();
		FLOWUI_RUNTIME_CHECK(require(images.registerImage("hero", "images/hero.png")));
		FLOWUI_RUNTIME_CHECK(require(images.getTexture("hero")).sourceWidth == 1);
		FLOWUI_RUNTIME_CHECK(require(app.fonts()).get().getFontById(0)->sourcePath ==
							 "fonts/missing.arfont");
#if FLOWUI_CONFIG_ICON_MANAGER
		FLOWUI_RUNTIME_CHECK(
			require(require(app.icons()).get().registerFromFile("test", "icons/missing.svg")));
#endif
		return app.requestStop();
	});
	FLOWUI_RUNTIME_CHECK(completed(legacy));
}

enum class Outcome { Readable, Emergency, Disabled, Failed };

void verifyStartup(AppConfig config, Outcome expected, const fs::path& expectedPath,
				   ErrorResolution resolution = ErrorResolution::None) {
	ErrorResolution observed = ErrorResolution::None;
	config.errors.observer.sink = {
		&observed, [](void* context, const ErrorEventView& event) noexcept {
			if (event.kind == ErrorEventKind::Resolved &&
				event.error.code == ErrorCode::DefaultFontUnavailable)
				*static_cast<ErrorResolution*>(context) = event.resolution;
		}};
	unsigned setupCalls = 0;
	const auto result = run(config, buildFixture, [&](AppService& app) {
		++setupCalls;
		const auto* face = require(app.fonts()).get().getFontById(0);
		if (expected == Outcome::Disabled) {
			FLOWUI_RUNTIME_CHECK(!face);
		} else {
			FLOWUI_RUNTIME_CHECK(face && face->sourcePath == expectedPath &&
								 face->defaultVariant());
			const auto& glyphs = face->defaultVariant()->unicodeToGlyphIndex;
			if (expected == Outcome::Emergency)
				FLOWUI_RUNTIME_CHECK(glyphs.size() == 1 && glyphs.contains(0xfffd));
			else
				FLOWUI_RUNTIME_CHECK(glyphs.contains('A'));
		}
		return app.requestStop();
	});
	const auto status = completed(result);
	if (expected == Outcome::Failed) {
		expectError(status, ErrorCode::DefaultFontUnavailable);
		FLOWUI_RUNTIME_CHECK(status.error().site == ErrorSite::FontManagerInitialize &&
							 !setupCalls);
	} else {
		FLOWUI_RUNTIME_CHECK(status && setupCalls == 1);
	}
	FLOWUI_RUNTIME_CHECK(observed == resolution);
}

void verifyPolicies(const Fixtures& files) {
	auto config = files.config();
	verifyStartup(config, Outcome::Readable, files.inter);
	auto& face = config.ui.defaultFontFamily.faces.front();
	face.path.clear();
	verifyStartup(config, Outcome::Readable, files.inter);
	face.path = "fonts/Inter.arfont";
	verifyStartup(config, Outcome::Readable, files.assets / face.path);
	test::checkpoint("default.discovery");
	face.path = "../bad";
	face.baked_data = std::as_bytes(std::span(files.bytes));
	verifyStartup(config, Outcome::Readable, {});
	face.path = "fonts/Inter.arfont";
	face.baked_data = face.baked_data.first(16);
	verifyStartup(config, Outcome::Failed, {});
	face = {.path = "fonts/bad.arfont"};
	verifyStartup(config, Outcome::Failed, {});
	test::checkpoint("default.rejection");
	for (const auto policy : {DefaultFontFailurePolicy::TryFallbackThenDisableText,
							  DefaultFontFailurePolicy::TryFallbackThenFailApp}) {
		auto recovery = config;
		recovery.errors.policy.defaultFont = policy;
		verifyStartup(recovery, Outcome::Readable, files.inter, ErrorResolution::UsedFallback);
		recovery.resources.roots.clear();
		verifyStartup(recovery, Outcome::Emergency, {}, ErrorResolution::UsedFallback);
		// Even the built-in 8 by 12 emergency atlas exceeds this page.
		recovery.ui.fontAtlasSize = 1;
		if (policy == DefaultFontFailurePolicy::TryFallbackThenDisableText)
			verifyStartup(recovery, Outcome::Disabled, {}, ErrorResolution::Skipped);
		else
			verifyStartup(recovery, Outcome::Failed, {});
	}
	test::checkpoint("default.fallback");
}
} // namespace

int main(int argumentCount, char** arguments) {
	if (argumentCount != 2)
		return EXIT_FAILURE;
	const std::string_view scenario = arguments[1];
	{
		const Fixtures files;
#if !FLOWUI_CONFIG_DEV_MODE
		if (scenario == "font_policy")
			verifyPolicies(files);
		else if (scenario == "registration")
#else
		if (scenario == "M15")
#endif
			verifyRegistrations(files);
		else
			return EXIT_FAILURE;
	}
	FlowUi::test::checkpoint(scenario);
	return FlowUi::test::finish();
}
