#pragma once

#include "FlowUi/Private/Core/Runtime/access/RuntimeTestAccess.hpp"
#include "FlowUi/Public/Core/BootStrap/Run.hpp"
#include "FlowUi/Public/Core/Service/managers/FontManager.hpp"
#include "FlowUi/Public/Core/UserInterface/UiManager.hpp"
#if FLOWUI_CONFIG_ICON_MANAGER
#include "FlowUi/Private/Core/Service/managers/icons/IconManagerAccess.hpp"
#endif
#include "Profiles/Operation.hpp"
#include "bench/Plan.hpp"
#include <algorithm>
#include <chrono>
#include <fstream>
#include <iostream>

namespace bench::FirstUse {
using namespace FlowUi;
using Access = FlowUi::detail::RuntimeTestAccess;
using Clock = std::chrono::steady_clock;

[[nodiscard]] inline Status invalid() noexcept {
	return unexpectedError(
		makeError(ErrorCode::InternalInvariantBroken, ErrorSite::AppFrameDispatch));
}

struct Frame {
	std::uint64_t buildNs, presentationNs, serial, binding;
};

/** Measure first display and retained reuse of a deterministic resource set. */
[[nodiscard]] inline int run(const Plan& plan, std::string_view mode) {
	const auto count = plan.levels.front().load;
	const bool icons = mode == "16px" || mode == "48px";
	const unsigned pixels = mode == "16px" ? 16 : 48;
	if (!count || count > (icons ? 64u : 128u) || (!icons && mode != "cold" && mode != "reuse"))
		return 2;
#if !FLOWUI_CONFIG_ICON_MANAGER
	if (icons)
		return 3;
#endif
	std::vector<Frame> samples;
	samples.reserve(17);
	std::vector<ResourceKey> keys;
	std::vector<TextureHandle> bindings;
	std::vector<std::string> input;
	keys.reserve(count);
	bindings.reserve(count);
	input.reserve(count);
	std::uint64_t preparationNs{}, buildNs{}, binding{}, initialEntries{};
	auto before = Clock::now();
	const auto elapsed = [](auto point) {
		return static_cast<std::uint64_t>(
			std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now() - point).count());
	};
	if (icons) {
		for (unsigned i = 0; i < count; ++i) {
			input.emplace_back("flowui-bench-icon-" + std::to_string(i));
			keys.emplace_back(ResourceKey::fromName(input.back()));
		}
	}
	AppConfig config;
	config.window.width = 1280;
	config.window.height = 840;
	config.window.resizable = false;
	config.prefer_baked_capacities = false;
	applyRenderer(config, plan.profile);
	auto setup = [&](AppService& app) noexcept -> Status {
		try {
			const auto began = Clock::now();
			if (icons) {
#if FLOWUI_CONFIG_ICON_MANAGER
				auto manager = app.icons();
				if (!manager)
					return unexpectedError(manager.error());
				auto& registry = manager->get();
				initialEntries = FlowUi::detail::icon::IconManagerAccess::controller(registry)
									 .variantsByKeyAndSize.size();
				for (unsigned i = 0; i < count; ++i) {
					const auto svg =
						std::string{"<svg xmlns=\"http://www.w3.org/2000/svg\" viewBox=\"0 0 16 "
									"16\"><rect width=\"16\" height=\"16\" fill=\"rgb("} +
						std::to_string(i + 64) + ",80,128)\"/></svg>";
					auto status = registry.registerSvg(keys[i], svg);
					if (!status || !*status)
						return invalid();
				}
#endif
			} else {
				auto manager = app.fonts();
				if (!manager)
					return unexpectedError(manager.error());
				auto& fonts = manager->get();
				const auto* face = fonts.getFontById(0);
				const auto* font = face ? face->defaultVariant() : nullptr;
				const auto atlas = fonts.getAtlasResource();
				if (!font || !atlas || !atlas->width || !atlas->height)
					return invalid();
				binding = atlas->bindingRevision;
				for (unsigned code = 33; code < 2048 && input.size() < count; ++code) {
					if (code >= 127 && code <= 160)
						continue;
					const auto found = font->unicodeToGlyphIndex.find(code);
					if (found == font->unicodeToGlyphIndex.end() ||
						found->second == font->fallbackGlyphIndex)
						continue;
					auto glyph = fonts.managedGlyph(0, found->second);
					if (!glyph || glyph->metrics.codepoint != code)
						return invalid();
					if (code < 128)
						input.emplace_back(1, static_cast<char>(code));
					else
						input.emplace_back(std::string{static_cast<char>(0xc0 | (code >> 6)),
													   static_cast<char>(0x80 | (code & 63))});
				}
				if (input.size() != count) {
					std::cerr << "Only " << input.size() << " supported glyphs\n";
					return invalid();
				}
			}
			preparationNs = elapsed(began);
			return Access::setFrameObservers(
				app,
				[&](AppService&, WindowId) noexcept -> Status {
					const auto bounds = Clay_GetElementData(CLAY_IDI("Asset", count - 1));
					const float size = icons ? float(pixels) : 32.f;
					return bounds.found && bounds.boundingBox.width == size &&
								   bounds.boundingBox.height == size
							   ? Status{}
							   : invalid();
				},
				[&](AppService& current, WindowId window) noexcept -> Status {
					try {
						const auto duration = elapsed(before);
						auto& runtime = Access::runtime(current);
						const auto* record = Access::record(runtime, window);
						if (!record || record->presentedVisibleFrames != samples.size() + 1 ||
							!matchesRenderer(
								plan.profile,
								Access::renderer(runtime).presentationMode(record->graphics),
								Access::renderer(runtime)
									.targetSnapshot(record->graphics)
									.framesInFlight) ||
							Access::renderer(runtime)
									.targetSnapshot(record->graphics)
									.activeExtent != PixelExtent{1280, 840})
							return invalid();
						const auto commands = record->renderCommands;
						unsigned observed = 0;
						for (int i = 0; i < commands.length; ++i) {
							const auto& command = commands.internalArray[i];
							if (!icons && command.commandType == CLAY_RENDER_COMMAND_TYPE_TEXT) {
								const auto slice = command.renderData.text.stringContents;
								if (observed >= count || !slice.chars || slice.length <= 0 ||
									std::string_view(slice.chars,
													 static_cast<std::size_t>(slice.length)) !=
										input[observed])
									return invalid();
								++observed;
							}
							if (icons && command.commandType == CLAY_RENDER_COMMAND_TYPE_IMAGE &&
								command.renderData.image.imageData)
								++observed;
						}
						if (observed != count)
							return invalid();
						if (icons) {
#if FLOWUI_CONFIG_ICON_MANAGER
							auto manager = current.icons();
							if (!manager)
								return invalid();
							auto& registry = manager->get();
							using IconAccess = FlowUi::detail::icon::IconManagerAccess;
							const auto& variants =
								IconAccess::controller(registry).variantsByKeyAndSize;
							if (variants.size() != initialEntries + count)
								return invalid();
							if (samples.empty() || samples.size() == 16) {
								for (unsigned i = 0; i < count; ++i) {
									const auto position =
										std::ranges::find_if(variants, [&](const auto& pair) {
											return pair.first.nameKey == keys[i].value;
										});
									if (position == variants.end())
										return invalid();
									const auto& entry = position->second;
									if (!entry.texture || entry.sourceWidth != pixels ||
										entry.sourceHeight != pixels)
										return invalid();
									if (samples.empty())
										bindings.emplace_back(entry.texture);
									else {
										if (entry.texture != bindings[i])
											return invalid();
										const auto raster =
											IconAccess::raster(registry, keys[i], pixels, pixels);
										const auto& rgba = raster.image.pixels;
										const auto center = 4 * (pixels / 2 * pixels + pixels / 2);
										if (rgba.size() != pixels * pixels * 4 ||
											std::to_integer<unsigned>(rgba[center]) != i + 64 ||
											std::to_integer<int>(rgba[center + 3]) != 255)
											return invalid();
									}
								}
							}
							binding = variants.size() - initialEntries;
#endif
						} else {
							auto manager = current.fonts();
							if (!manager)
								return invalid();
							const auto atlas = manager->get().getAtlasResource();
							if (!atlas || atlas->bindingRevision != binding)
								return invalid();
						}
						samples.emplace_back(buildNs, duration, record->lastSubmissionSerial,
											 binding);
						return samples.size() == 17 ? current.requestStop() : Status{};
					} catch (...) {
						return invalid();
					}
				});
		} catch (...) {
			return invalid();
		}
	};
	auto build = [&](AppService& app, UiManager& ui) noexcept -> Status {
		try {
			before = Clock::now();
			Clay_ElementDeclaration root{};
			root.layout.sizing = {CLAY_SIZING_FIXED(1280), CLAY_SIZING_FIXED(840)};
			root.layout.layoutDirection = CLAY_TOP_TO_BOTTOM;
			root.backgroundColor = {16, 24, 32, 255};
			const float size = icons ? float(pixels) : 32.f;
			Clay_ElementDeclaration row{};
			row.layout.sizing = {CLAY_SIZING_FIXED(1280), CLAY_SIZING_FIXED(size)};
			Clay_ElementDeclaration cell{};
			cell.layout.sizing = {CLAY_SIZING_FIXED(size), CLAY_SIZING_FIXED(size)};
			Clay_TextElementConfig style{};
			style.fontSize = 14;
			style.wrapMode = CLAY_TEXT_WRAP_NONE;
			style.textColor = {240, 248, 255, 255};
			unsigned actual = 0;
			CLAY(CLAY_ID("Assets"), root) {
				for (unsigned start = 0; start < count; start += 16) {
					CLAY(CLAY_IDI("Row", start), row) {
						for (unsigned i = start; i < std::min(start + 16, count); ++i) {
#if FLOWUI_CONFIG_ICON_MANAGER
							if (icons) {
								auto manager = app.icons();
								if (!manager)
									return invalid();
								auto texture = manager->get().textureRef(keys[i]);
								if (!texture)
									return invalid();
								cell.image.imageData = ui.imageData(*texture);
							}
#endif
							CLAY(CLAY_IDI("Asset", i), cell) {
								if (!icons)
									CLAY_TEXT(ui.toClayString(input[i]), CLAY_TEXT_CONFIG(style));
							}
							++actual;
						}
					}
				}
			}
			buildNs = elapsed(before);
			return actual == count ? Status{} : invalid();
		} catch (...) {
			return invalid();
		}
	};
	const auto result = FlowUi::run(config, build, setup);
	const auto* completed = std::get_if<RunCompleted>(&result);
	if (!completed || !completed->terminalStatus || samples.size() != 17) {
		std::cerr << "Resource operation stopped after " << samples.size() << " presentations\n";
		return 4;
	}
	std::ofstream out("operations.csv");
	out << "prepareNs,buildNs,postDrawNs,submissionSerial,bindingOrEntries,payloadBytes,"
		   "completedUnits\n";
	for (const auto& item : samples)
		out << preparationNs << ',' << item.buildNs << ',' << item.presentationNs << ','
			<< item.serial << ',' << item.binding << ','
			<< (icons ? count * 4 * pixels * pixels : 0) << ',' << count << '\n';
	out.close();
	return out ? 0 : 4;
}
} // namespace bench::FirstUse
