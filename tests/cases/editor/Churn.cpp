#include "adapters/Recording.hpp"
#include "apps/editor/Editor.hpp"
#include "support/Checks.hpp"

#include <chrono>
#include <cstdio>

namespace verification::editor {
namespace {
using namespace FlowUi::test;
using namespace FlowUi::test::recording_resources;

struct Thumbnails {
	// Leave exactly one usable slot by pinning the other ordinary slots to live thumbnails.
	static constexpr unsigned capacity = kUiTextureDescriptorCapacity;
	static constexpr unsigned first = capacity - 2;
	static constexpr unsigned second = capacity - 1;
	std::array<TextureRef, capacity> textures{};
	std::filesystem::path files;
	WindowId preview = InvalidWindowId;
	unsigned presented = 0;
	unsigned previewFrames = 0;
	unsigned fallbacks = 0;
	unsigned allocated = 0;
	unsigned freed = 0;
	unsigned released = 0;
	unsigned firstSlot = 0;
	bool hold = false;
	bool verified = false;

	[[nodiscard]] static ResourceKey key(unsigned index) noexcept {
		return ResourceKey::fromValue(9000 + index, ResourceKeyFormatVersion);
	}

	static void count(void* context, const LifecycleEvent& event) noexcept {
		auto& fixture = *static_cast<Thumbnails*>(context);
		if (event.kind == LifecycleEventKind::NativePayloadCreated)
			++fixture.allocated;
		if (event.kind == LifecycleEventKind::NativePayloadDestroyed)
			++fixture.freed;
		if (event.kind == LifecycleEventKind::HostReleased)
			++fixture.released;
	}

	static void observe(void* context, const ErrorEventView& event) noexcept {
		if (event.error.site == ErrorSite::ResourceColorBindingCapacity &&
			event.error.subject == MainWindowId && event.error.auxiliary == 1 &&
			event.resolution == ErrorResolution::UsedFallback)
			++static_cast<Thumbnails*>(context)->fallbacks;
	}

	static void write(const std::filesystem::path& path, std::array<unsigned char, 6> colors) {
		std::ofstream image(path, std::ios::binary);
		image << "P6\n2 1\n255\n";
		image.write(reinterpret_cast<const char*>(colors.data()), colors.size());
		image.close();
		FLOWUI_CHECK(image);
	}

	[[nodiscard]] Status setup(AppService& app) {
		auto manager = app.images();
		if (!manager)
			return unexpectedError(manager.error());
		auto& images = manager->get();
		for (unsigned index = 0; index < capacity; ++index) {
			auto inserted = images.register_image_file(
				key(index), files / (index == second ? "B.ppm" : "A.ppm"));
			if (!inserted)
				return unexpectedError(inserted.error());
			auto image = images.getTexture(key(index));
			if (!image)
				return unexpectedError(image.error());
			textures[index] = *image;
		}
		auto& renderer = Access::renderer(Access::runtime(app));
		if (auto drained = renderer.drainTransfers(); !drained)
			return drained;
		auto window = app.requestWindow(WindowConfig{.width = 320, .height = 200},
										[this](AppService&, UiManager& ui) { draw(ui, second); });
		if (!window)
			return unexpectedError(window.error());
		preview = *window;
		checkpoint("ready");
		return Access::setFrameObservers(
			app, {}, [this](AppService& service, WindowId id) { return inspect(service, id); });
	}

	void draw(UiManager& ui, unsigned index) const {
		Clay_ElementDeclaration tile{};
		tile.layout.sizing = {CLAY_SIZING_FIXED(3), CLAY_SIZING_FIXED(2)};
		tile.image.imageData = ui.imageData(textures[index]);
		CLAY_AUTO_ID(tile) {}
	}

	[[nodiscard]] Status build(AppService& app, UiManager& ui) {
		if (presented == 1) {
			auto manager = app.images();
			if (!manager)
				return unexpectedError(manager.error());
			auto removed = manager->get().removeImage(key(first));
			if (!removed)
				return unexpectedError(removed.error());
			if (!expect(*removed, "thumbnail.unpublish"))
				return app.requestStop();
		}
		if (!presented) {
			for (unsigned index = 0; index <= first; ++index)
				draw(ui, index);
		} else {
			draw(ui, second);
			draw(ui, second);
		}
		return {};
	}

	[[nodiscard]] Status inspect(AppService& app, WindowId id) {
		auto& runtime = Access::runtime(app);
		auto& renderer = Access::renderer(runtime);
		auto* window = renderer.windowForTesting(id);
		const auto traces = renderer.traces();
		const auto found =
			std::ranges::find_if(traces.rbegin(), traces.rend(), [id](const auto& trace) {
				return trace->window == id && trace->presented && !trace->offscreen;
			});
		if (!expect(window && found != traces.rend(), "thumbnail.presented"))
			return app.requestStop();
		const auto& trace = **found;
		const auto& bindings = window->bindings[trace.receipt.frameSlot];
		const auto handle = textures[id == preview || presented ? second : first].handle;
		auto source = Access::storageSystem(runtime).nativeTextureSource(handle);
		if (!expect(source.has_value(), "thumbnail.source"))
			return app.requestStop();
		const auto pixels = source->nativeAccess.bytes;
		const bool imageA = handle == textures[first].handle;
		if (!expect(pixels.size() == 8 && pixels[imageA ? 0 : 2] == std::byte{255} &&
						pixels[imageA ? 2 : 0] == std::byte{} && pixels[5] == std::byte{255},
					"thumbnail.pattern"))
			return app.requestStop();
		const auto slot = handle.index < bindings.size() &&
								  bindings[handle.index].textureGeneration == handle.generation
							  ? bindings[handle.index].descriptorIndex
							  : 0;
		std::printf("[event] window=%llu frame=%u slot=%u fallback=%u\n",
					static_cast<unsigned long long>(id), presented, slot, fallbacks);
		if (slot && !expect(bindings[handle.index].nativeImageView.resource &&
								bindings[handle.index].nativeImageView.resource->parentIdentity ==
									source->nativeAccess.resource->identity,
							"thumbnail.binding"))
			return app.requestStop();
		if (id == preview) {
			if (!expect(slot == 1, "thumbnail.other_window"))
				return app.requestStop();
			++previewFrames;
			return {};
		}
		++presented;
		if (presented == 1) {
			if (!expect(slot && !trace.completed, "thumbnail.pending_A"))
				return app.requestStop();
			firstSlot = slot;
			hold = true;
		} else if (presented == 2) {
			hold = false;
			if (!expect(!slot && fallbacks == 1, "thumbnail.capacity_fallback"))
				return app.requestStop();
			checkpoint("fallback");
		} else if (presented >= 4) {
			if (expect(slot == firstSlot && fallbacks == 1 && previewFrames > 0,
					   "thumbnail.reassigned") &&
				expect(!Access::storageSystem(runtime).nativeTextureSource(textures[first].handle),
					   "thumbnail.retired_A")) {
				verified = true;
				checkpoint("verified");
			}
			return app.requestStop();
		}
		return {};
	}
};
} // namespace

[[nodiscard]] int churn() {
	Thumbnails fixture;
	fixture.files = std::filesystem::current_path() /
					("editor-tiles-" +
					 std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
	FLOWUI_CHECK(std::filesystem::create_directory(fixture.files));
	Thumbnails::write(fixture.files / "A.ppm", {255, 0, 0, 255, 255, 0});
	Thumbnails::write(fixture.files / "B.ppm", {0, 0, 255, 0, 255, 0});
	AppConfig config;
	config.renderer.enableValidation = false;
	config.prefer_baked_capacities = false;
	config.errors.observer.sink = {&fixture, Thumbnails::observe};
	lifecycleEventSink = {&fixture, Thumbnails::count};
	auto result = runHost(
		config, [&](AppService& app, UiManager& ui) { return fixture.build(app, ui); },
		[&](AppService& app) { return fixture.setup(app); }, &fixture.hold);
	lifecycleEventSink = {};
	FLOWUI_CHECK(std::filesystem::remove(fixture.files / "A.ppm"));
	FLOWUI_CHECK(std::filesystem::remove(fixture.files / "B.ppm"));
	FLOWUI_CHECK(std::filesystem::remove(fixture.files));
	if (!result) {
		const auto message = result.error().message();
		std::fprintf(stderr, "thumbnail error %.*s (site %u)\n", int(message.size()),
					 message.data(), unsigned(result.error().site));
	}
	FLOWUI_CHECK(result && fixture.verified);
	FLOWUI_CHECK(fixture.allocated && fixture.allocated == fixture.freed && fixture.released == 2);
	checkpoint("retired");
	return finish();
}
} // namespace verification::editor

int main() {
	return verification::editor::churn();
}
