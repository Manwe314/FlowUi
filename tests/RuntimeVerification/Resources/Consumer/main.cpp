#include "FlowUi.hpp"
#include "FlowUi/Public/Core/BootStrap/Flow.hpp"

#if FLOWUI_CONFIG_PROVIDER_RENDERER_CUSTOM && __has_include("recording/RecordingRendererService.hpp")
#include "recording/RecordingRendererService.hpp"
#define RESOURCE_TEST_RECORDING_RENDERER 1
#endif

#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <source_location>
#include <string>
#include <string_view>
#include <utility>

#if defined(RESOURCE_TEST_LATE_WINDOW)
int exerciseLateWindow(const FlowUi::AppConfig& config, const std::filesystem::path& record);
#endif

namespace {
using namespace FlowUi;
namespace fs = std::filesystem;

void check(bool passed, std::string_view message,
		   std::source_location where = std::source_location::current()) {
	if (!passed) {
		std::fprintf(stderr, "%s:%u: %.*s\n", where.file_name(), where.line(),
					 static_cast<int>(message.size()), message.data());
		std::exit(EXIT_FAILURE);
	}
}

template <class Value>
[[nodiscard]] Value require(Result<Value> value,
							std::source_location where = std::source_location::current()) {
	if (!value)
		check(false, value.error().message(), where);
	return std::move(*value);
}

struct Preview {
	struct Parameters {
		TextureRef hero{};
	};
	static constexpr auto definitionId = DefinitionID("consumer/preview");

	static void buildElement(ElementBuildContext<Preview>& context) {
		Clay_TextElementConfig text{};
		text.fontSize = 24;
		text.textColor = {255, 255, 255, 255};
		CLAY_TEXT(CLAY_STRING("A"), CLAY_TEXT_CONFIG(text));
		if (context.params.hero.handle) {
			Clay_ElementDeclaration image{};
			image.layout.sizing = {.width = CLAY_SIZING_FIXED(100),
								   .height = CLAY_SIZING_FIXED(50)};
			image.image.imageData = context.uiManager.imageData(context.params.hero);
			CLAY(CLAY_ID("Hero"), image) {}
		}
	}
};

void verifyProjects(const ResourceRoot& application, ImageManager& images) {
	const auto first = require(ResourceRoot::fromAbsolute(fs::current_path() / "Project one"));
	const auto second = require(ResourceRoot::fromAbsolute(fs::current_path() / "Project two"));
	const auto shipped = require(application.resolve("images/hero.png"));
	const auto original = require(read_file_bytes(shipped));
	for (const auto* project : {&first, &second}) {
		for (const auto* directory : {"assets", "meta", "code"})
			check(fs::create_directories(require(project->resolve(directory))),
				  "project directory");
		check(fs::copy_file(shipped, require(project->resolve("assets/hero.png"))), "project copy");
	}
	const auto edited = require(first.resolve("assets/hero.png"));
	const auto other = require(second.resolve("assets/hero.png"));
	check(fs::copy_file(require(application.resolve("images/logo.png")), edited,
						fs::copy_options::overwrite_existing),
		  "edit failed");
	check(require(images.register_image_file("edited", edited)) &&
			  require(images.getTexture("edited")).sourceWidth == 1,
		  "wrong editor image");
	check(require(read_file_bytes(other)) == original &&
			  require(read_file_bytes(shipped)) == original &&
			  require(read_file_bytes(edited)) != original,
		  "project roots are not independent");
}

void verifyStudio(AppService& app, const fs::path& assets, const FontFamilyCreateInfo& family,
				  bool projects) {
	const auto& root = require(app.resources()).get();
	check(fs::equivalent(require(root.resolve(".")), assets), "wrong application origin");
	auto& fonts = require(app.fonts()).get();
	for (const auto& face : family.faces) {
		const auto id = require(fonts.resolveFont("Default", face.weight, face.style));
		const auto* loaded = fonts.getFontById(id);
		check(loaded && loaded->name == face.name &&
				  fs::equivalent(loaded->sourcePath, assets / face.path),
			  "wrong startup face");
		check(loaded->defaultVariant() &&
				  loaded->defaultVariant()->unicodeToGlyphIndex.contains('A'),
			  "startup face lacks A");
	}
	auto& images = require(app.images()).get();
	check(require(images.registerImage("hero", "images/hero.png")) &&
			  require(images.registerImage("logo", "images/logo.png")),
		  "image registration failed");
	if (projects)
		verifyProjects(root, images);
	const auto hero = require(images.getTexture("hero"));
	const auto logo = require(images.getTexture("logo"));
	check(hero.handle && logo.handle && hero.sourceWidth == 2 && logo.sourceWidth == 1,
		  "wrong shipped images");
#if FLOWUI_CONFIG_ICON_MANAGER
	auto& icons = require(app.icons()).get();
	check(require(icons.registerFromFile("check", "icons/check.svg")) &&
			  require(icons.textureRef("check")).handle,
		  "file icon unavailable");
#endif
}
} // namespace

int main(int argc, char** argv) {
	check(argc == 2, "expected one test case");
	const std::string_view scenario = argv[1];
	const bool viewer = scenario == "I02";
	std::ifstream expected("expected");
	std::string packName, assetsName;
	check(std::getline(expected, packName) && std::getline(expected, assetsName),
		  "missing expectations");
	const auto pack = require(path_from_utf8(packName));
	const auto assets = require(path_from_utf8(assetsName));

	AppConfig config;
	config.resources.use_build_directory = false;
	config.renderer.enableValidation = false;
    config.renderer.enableDebugUtils = false;
	config.prefer_baked_capacities = false;
	config.window.width = 320;
	config.window.height = 200;
	config.ui.fontAtlasSize = 768;
	config.errors.policy.defaultFont = DefaultFontFailurePolicy::FailAppImmediately;
	if (!viewer) {
		config.ui.defaultFontFamily.faces = {
			{.path = "fonts/Body.arfont", .name = "Body"},
			{.path = "fonts/BodyBold.arfont", .weight = 700, .name = "Bold"},
			{.path = "fonts/Italic.arfont", .style = FontStyle::Italic, .name = "Italic"},
			{.path = "fonts/BoldItalic.arfont",
			 .weight = 700,
			 .style = FontStyle::Italic,
			 .name = "BoldItalic"}};
	}
	const auto inter = pack / "fonts/Inter.arfont";
	check(fs::equivalent(require(locate_resource("fonts/Inter.arfont", config.resources)), inter),
		  "wrong framework font origin");
	if (fs::exists(pack / "shaders")) {
		for (const auto& shader : fs::recursive_directory_iterator(pack / "shaders")) {
			if (shader.is_regular_file())
				check(fs::equivalent(require(locate_resource(fs::relative(shader.path(), pack),
															 config.resources)),
									 shader.path()),
					  "wrong shader origin");
		}
	}

#if defined(RESOURCE_TEST_LATE_WINDOW)
	if (scenario == "I06") {
		std::string record;
		check(static_cast<bool>(std::getline(expected, record)), "missing record path");
		return exerciseLateWindow(config, require(path_from_utf8(record)));
	}
#endif
	const bool repeated = scenario == "I09";
	unsigned setups = 0;
	unsigned frames = 0;
	bool submitted = false;
	const auto setup = [&](AppService& app) {
		++setups;
		if (viewer) {
			auto resources = app.resources();
			check(!resources && resources.error().code == ErrorCode::ResourceNotFound,
				  "Viewer unexpectedly acquired application resources");
			const auto* loaded = require(app.fonts()).get().getFontById(0);
			check(loaded && fs::equivalent(loaded->sourcePath, inter) && loaded->defaultVariant() &&
					  loaded->defaultVariant()->unicodeToGlyphIndex.contains('A'),
				  "wrong Viewer font");
		} else {
			verifyStudio(app, assets, config.ui.defaultFontFamily, scenario == "I04");
		}
		return Status{};
	};
	const auto build = [&](AppService& app, UiManager& ui) {
		Preview::Parameters parameters;
		if (!viewer)
			parameters.hero = require(require(app.images()).get().getTexture("hero"));
		ui.createElement(Preview{}, LocalElementName("Preview")).setParameters(parameters).draw();
		++frames;
		const auto diagnostics = require(app.rendererDiagnostics());
		submitted = frames > 1 && diagnostics.acceptedSubmissionCount > 0;
		if (repeated) {
#if defined(RESOURCE_TEST_RECORDING_RENDERER)
			// The recording provider only releases frame slots on an explicit test tick.
			auto* service = test::recording_resources::RendererService::activeService();
			check(service != nullptr, "recording provider unavailable");
			service->advanceCompletions();
#endif
			if (frames == 2)
				std::ofstream("trace.steady");
			if (frames < 122)
				return Status{};
			std::ofstream("trace.stop");
		}
		if (submitted || frames >= 122)
			return app.requestStop();
		return Status{};
	};
	std::ptrdiff_t openDescriptors = 0;
	for (unsigned launch = 0; launch < (repeated ? 10u : 1u); ++launch) {
		frames = 0;
		submitted = false;
		if (repeated)
			std::ofstream("trace.start");
		const auto result = FlowUi::run(config, build, setup);
		const auto* completion = std::get_if<RunCompleted>(&result);
		check(completion, "expected blocking run to retire");
		const auto& status = completion->terminalStatus;
		if (scenario == "missing" || scenario == "empty" || scenario == "truncated") {
			const auto code =
				scenario == "missing" ? ErrorCode::ShaderUnavailable : ErrorCode::ShaderInvalid;
			check(!status && status.error().code == code &&
					  status.error().site == ErrorSite::RendererLoadShader && !setups && !frames,
				  "incorrect shader error or partial startup");
		} else {
			if (!status)
				check(false, status.error().message());
			check(setups == launch + 1 && submitted,
				  "expected one setup and an observed frame submission");
			if (repeated) {
#if defined(RESOURCE_TEST_RECORDING_RENDERER)
				check(!test::recording_resources::RendererService::activeService(),
					  "recording provider survived retirement");
#endif
				const auto count = std::distance(fs::directory_iterator("/proc/self/fd"),
												 fs::directory_iterator{});
				if (!launch)
					openDescriptors = count;
				check(count <= openDescriptors, "open file descriptors grew between launches");
			}
		}
	}
	return EXIT_SUCCESS;
}
