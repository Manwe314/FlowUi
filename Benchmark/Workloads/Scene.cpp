#include "Workloads/Scene.hpp"
#include "Workloads/PixelExtent.hpp"

#include "FlowUi/Private/Core/Runtime/access/RuntimeTestAccess.hpp"
#include "FlowUi/Private/Core/UserInterface/PointerInteraction.hpp"
#include "FlowUi/Public/Core/UserInterface/UiManager.hpp"
#if FLOWUI_CONFIG_VIEWPORT_INTEROP && FLOWUI_CONFIG_RENDERER_VULKAN
#include "FlowUi/Public/Providers/renderer/vulkan/Viewport.hpp"
#endif
#if FLOWUI_CONFIG_FSELI
#include "FSEL/Button.hpp"
#include "FSEL/Checkbox.hpp"
#include "FSEL/Label.hpp"
#include "FSEL/Slider.hpp"
#endif
#include "FlowUi/Public/Core/Service/managers/ImageManager.hpp"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <fstream>
#include <numeric>

namespace bench {
namespace {
using namespace FlowUi;
using namespace FlowUi::detail::render;
using Access = FlowUi::detail::RuntimeTestAccess;
constexpr InputDeviceId device = 0x464c4f57;
constexpr Clay_Color foreground{223, 233, 243, 255};
constexpr Clay_Color accent{67, 89, 101, 255};
[[nodiscard]] Clay_ElementDeclaration box(float width, float height,
										  Clay_Color color = {}) noexcept {
	Clay_ElementDeclaration value{};
	value.layout.sizing = {CLAY_SIZING_FIXED(width), CLAY_SIZING_FIXED(height)};
	value.backgroundColor = color;
	return value;
}
[[nodiscard]] bool located(Clay_ElementId id, float left, float top, float width,
						   float height) noexcept {
	const auto bounds = Clay_GetElementData(id).boundingBox;
	return detail::manager_storage::hasPointerElement(id.id) && bounds.x == left &&
		   bounds.y == top && bounds.width == width && bounds.height == height;
}
[[nodiscard]] Clay_Color background(std::uint32_t action) noexcept {
	return {float(16 + action % 16), float(24 + (action / 16) % 16),
			float(32 + (action / 256) % 16), 255};
}
void label(UiManager& ui, std::string_view value, std::uint16_t size, bool wrap = false) {
	Clay_TextElementConfig style{};
	style.textColor = foreground;
	style.fontSize = size;
	style.wrapMode = wrap ? CLAY_TEXT_WRAP_WORDS : CLAY_TEXT_WRAP_NONE;
	CLAY_TEXT(ui.toClayString(value), CLAY_TEXT_CONFIG(style));
}

[[nodiscard]] std::uint64_t digest(std::string_view name, std::string_view variant,
								   std::array<std::uint32_t, 6> values) noexcept {
	std::uint64_t result = 14695981039346656037ull;
	const auto append = [&](unsigned char byte) { result = (result ^ byte) * 1099511628211ull; };
	for (auto byte : name)
		append(byte);
	append('/');
	for (auto byte : variant)
		append(byte);
	for (auto word : values)
		for (unsigned shift = 0; shift < 32; shift += 8)
			append((word >> shift) & 255);
	return result;
}
} // namespace

void Scene::bind(std::string_view name, std::string_view variant) noexcept {
	name_ = name;
	variant_ = variant;
	static constexpr std::string_view names[] = {
		"frame.empty",		"layout.width",	  "layout.depth",	   "layout.clip",
		"controls.buttons", "controls.mixed", "list.full",		   "list.culled",
		"list.scroll",		"input.hover",	  "input.passthrough", "input.drag",
		"text.labels",		"text.wrap",	  "gpu.glyphs",		   "gpu.overdraw",
		"list.filter",		"theme.switch",	  "viewport.common",   "image.resident",
		"image.stream",		"image.capacity", "gpu.pixels",		   "viewport.native",
		"viewport.resize"};
	const auto found = std::ranges::find(names, name);
	kind_ = found == std::end(names)
				? Kind::unknown
				: static_cast<Kind>(1 + std::distance(std::begin(names), found));
}

Status Scene::reject(std::string_view reason) noexcept {
	if (failure_.empty())
		failure_ = reason;
	return unexpectedError(makeError(ErrorCode::RenderCommandInvalid, ErrorSite::AppFrameDispatch));
}

bool Scene::list() const noexcept {
	return kind_ == Kind::full || kind_ == Kind::culled || kind_ == Kind::scroll ||
		   kind_ == Kind::filter;
}

bool Scene::pointer() const noexcept {
	return kind_ == Kind::hover || kind_ == Kind::drag || kind_ == Kind::passthrough ||
		   kind_ == Kind::buttons;
}

Status Scene::prepare(std::uint32_t seed) noexcept try {
	if (kind_ == Kind::unknown)
		return reject("unknown_scene");
	seed_ = seed;
	if (kind_ == Kind::resident || kind_ == Kind::stream || kind_ == Kind::capacity)
		return stageImages();
	const unsigned labels = list()											 ? 100000
							: kind_ == Kind::labels							 ? 1024
							: kind_ == Kind::buttons						 ? 512
							: (kind_ == Kind::mixed || kind_ == Kind::theme) ? 128
																			 : 0;
	labels_.resize(labels);
	for (unsigned index = 0; index < labels; ++index) {
		auto& value = labels_[index];
		for (unsigned letter = 0; letter < value.size(); ++letter)
			value[letter] = char('a' + (seed % 26 + index + letter) % 26);
		for (unsigned digit = 0, number = index; digit < 5; ++digit, number /= 10)
			value[4 - digit] = char('0' + number % 10);
	}
	if (kind_ == Kind::mixed || kind_ == Kind::theme)
		values_.resize(128);
	if (kind_ == Kind::filter)
		order_.reserve(100000);
	if (kind_ == Kind::wrap) {
		words_.reserve(4096 * 5);
		for (unsigned index = 0; index < 4096; ++index)
			words_ += "word ";
	}
	if (kind_ == Kind::glyphs || (kind_ == Kind::pixels && variant_ == "glyphs"))
		words_.assign(64, 'M');
	return {};
} catch (...) {
	return unexpectedError(detail::currentExceptionError(ErrorSite::AppInitialize));
}

Status Scene::enterLevel(std::uint32_t load) noexcept {
	constexpr std::uint32_t maximum[] = {
		0,	  0,	4096, 128, 32,	   512, 128,  2048, 100000, 100000, 2048,	 64,   2048,
		1024, 4096, 4096, 64,  100000, 64,	2048, 255,	64,		256,	8294400, 2048, 32};
	if (kind_ == Kind::unknown || (!load && kind_ != Kind::empty) ||
		load > maximum[static_cast<unsigned>(kind_)] || (kind_ == Kind::scroll && load < 320))
		return reject("scene_load_out_of_bounds");
	if (kind_ == Kind::pixels) {
		std::tie(width_, height_) = pixelExtent(load);
		if (!width_ || (variant_ != "quads" && load != 2073600 && load != 8294400))
			return reject("unapproved_pixel_extent");
	}
	load_ = load;
	first_ = declared_ = visible_ = completed_ = action_ = builds_ = productions_ = 0;
	actualDigest_ = outputGeneration_ = outputSide_ = replacements_ = 0;
	priorX_ = expectedX_ = 0;
	peakBindings_ = uploaded_ = nextImage_ = 0;
	pendingInput_ = held_ = checkRecipient_ = false;
	std::ranges::fill(values_, 0.5);
	return {};
}

void Scene::nested(UiManager& ui, std::uint32_t depth) {
	if (depth == (kind_ == Kind::pixels ? 8 : load_)) {
		if (kind_ == Kind::clip) {
			for (unsigned row = 0; row < 16; ++row) {
				CLAY(CLAY_IDI("Scene.GridRow", row), box(512, 32)) {
					for (unsigned column = 0; column < 16; ++column) {
						CLAY(CLAY_IDI("Scene.Grid", row * 16 + column), box(30, 30, accent)) {}
					}
				}
			}
		} else if (kind_ == Kind::depth) {
			CLAY(CLAY_ID("Scene.Leaf"), box(128, 128, accent)) {}
		}
		return;
	}
	const auto side = kind_ == Kind::clip								   ? 512.0f - depth
					  : kind_ == Kind::depth							   ? 128.0f
					  : (kind_ == Kind::overdraw || kind_ == Kind::pixels) ? float(width_)
																		   : 160.0f;
	auto layer =
		box(side, (kind_ == Kind::overdraw || kind_ == Kind::pixels) ? float(height_) : side);
	layer.layout.layoutDirection = CLAY_TOP_TO_BOTTOM;
	if (kind_ == Kind::clip)
		layer.clip = {true, true, true, {}};
	if (kind_ == Kind::overdraw || kind_ == Kind::pixels || kind_ == Kind::passthrough)
		layer.backgroundColor = {float(64 + depth), 96, 162, variant_ == "alpha" ? 96.f : 255.f};
	const auto id = CLAY_IDI("Scene.Nested", depth);
	if (kind_ == Kind::passthrough)
		ui.setPointerPolicy(id, {PointerResponse::PassThrough, PointerResponse::PassThrough});
	CLAY(id, layer) {
		++declared_;
		nested(ui, depth + 1);
	}
}

void Scene::filter() {
	// Every adjacent pair is a reversible journey. Keep model work separate
	// from the visible list build and the full-order check.
	const auto start = std::chrono::steady_clock::now();
	if (variant_ == "reverse" && action_ && order_.size() == load_) {
		std::ranges::reverse(order_);
	} else {
		const bool filtered =
			variant_ == "apply" ? action_ % 2 : variant_ == "clear" && !(action_ % 2);
		order_.clear();
		for (unsigned index = 0; index < load_; ++index)
			if (!filtered || !(index % 2))
				order_.emplace_back(index);
	}
	modelNs_ = std::chrono::duration_cast<std::chrono::nanoseconds>(
				   std::chrono::steady_clock::now() - start)
				   .count();
	orderDigest_ = 14695981039346656037ull;
	for (const auto index : order_)
		orderDigest_ = (orderDigest_ ^ index) * 1099511628211ull;
}

void Scene::rows(UiManager& ui) {
	if (kind_ == Kind::filter)
		filter();
	const auto total = kind_ == Kind::filter ? static_cast<unsigned>(order_.size()) : load_;
	auto viewport = box(640, 560);
	viewport.layout.layoutDirection = CLAY_TOP_TO_BOTTOM;
	const auto point = kind_ == Kind::scroll ? action_ % 600 : 0;
	first_ = std::min(point, 600 - point);
	viewport.clip = {false, true, true, {0, -28.f * first_}};
	const auto begin = kind_ == Kind::full ? 0 : std::max(3u, first_) - 3;
	const auto end = kind_ == Kind::full ? total : std::min(first_ + 23, total);
	CLAY(CLAY_ID("Scene.List"), viewport) {
		if (begin) {
			CLAY(CLAY_ID("Scene.Leading"), box(640, 28.f * begin)) {}
		}
		for (unsigned offset = begin; offset < end; ++offset) {
			const auto index = kind_ == Kind::filter ? order_[offset] : offset;
			CLAY(CLAY_IDI("Scene.Record", index),
				 box(640, 28, index % 2 ? accent : Clay_Color{55, 66, 77, 255})) {
				label(ui, {labels_[index].data(), 24}, 16);
				++declared_;
			}
		}
		if (end < total) {
			CLAY(CLAY_ID("Scene.Trailing"), box(640, 28.f * (total - end))) {}
		}
	}
}

#if FLOWUI_CONFIG_FSELI
void Scene::controls(UiManager& ui) {
	static constexpr auto increment = UiAction("bench.control", [](unsigned& count) { ++count; });
	auto binding = ui.actions().uiActions().make(increment, activations_);
	if (!binding) {
		ui.recordFrameError(binding.error());
		return;
	}
	const ActionCall action{*binding};
	const bool mixed = kind_ != Kind::buttons;
	const unsigned columns = mixed ? 1 : 16;
	const unsigned height = mixed ? 28 : 26;
	while (declared_ < load_) {
		CLAY(CLAY_IDI("Scene.ControlRow", declared_ / columns), box(1280, height)) {
			for (unsigned column = 0; column < columns && declared_ < load_; ++column) {
				const auto index = declared_++;
				const auto generation = variant_ == "rolling" ? (action_ + 7 - index % 8) / 8 : 0;
				const auto identity = std::uint64_t(generation) * 512 + index;
				const auto name = std::string_view{labels_[index].data(), 5};
				if (mixed) {
					ui.createElement(FSEL::kLabel, Indexed("label", identity))
						.setParameters({.text = name,
										.sizing = {CLAY_SIZING_FIXED(100), CLAY_SIZING_FIXED(28)}})
						.draw();
					ui.createElement(FSEL::kCheckbox, Indexed("checkbox", identity))
						.setParameters({.onToggle = action, .isChecked = index % 2 == 1})
						.draw();
					if (variant_ == "changing" && index == action_ % load_)
						values_[index] = double((action_ / load_) % 10) / 10;
					ui.createElement(FSEL::kSlider, Indexed("slider", identity))
						.setParameters(
							{.value = &values_[index], .length = 180, .hitThickness = 26})
						.draw();
				}
				const auto id = FlowElementID{.value = Indexed("button", identity).token};
				if (!index)
					firstButton_ = ui.toClayEID(id);
				if (index + 1 == load_)
					lastButton_ = ui.toClayEID(id);
				ui.createElement(FSEL::kButton, id)
					.setParameters({.onActivate = action,
									.text = name,
									.sizing = {CLAY_SIZING_FIXED(80), CLAY_SIZING_FIXED(26)},
									.contentMode = FSEL::ButtonContentMode::TextOnly,
									.padding = CLAY_PADDING_ALL(1),
									.labelFontSize = 12,
									.enabled = variant_ != "disabled"})
					.draw();
			}
		}
	}
}
#endif

void Scene::text(UiManager& ui) {
	if (kind_ == Kind::wrap) {
		const unsigned width = variant_ == "alternating" && action_ % 2 ? 320 : 480;
		auto area = box(width, 840);
		area.layout.sizing.height = CLAY_SIZING_FIT(0);
		CLAY(CLAY_ID("Scene.Words"), area) {
			const auto view = std::string_view{words_}.substr(0, load_ * 5 - 1);
			label(ui, view, 16, true);
			declared_ = (view.size() + 1) / 5;
		}
	} else if (kind_ == Kind::glyphs || kind_ == Kind::pixels) {
		const unsigned glyphCount = kind_ == Kind::pixels ? 4096 : load_;
		while (declared_ < glyphCount) {
			const auto count = std::min(64u, glyphCount - declared_);
			CLAY(CLAY_IDI("Scene.GlyphRow", declared_ / 64), box(1280, 13)) {
				label(ui, std::string_view{words_}.substr(0, count), 10);
				declared_ += count;
			}
		}
	} else {
		while (declared_ < load_) {
			CLAY(CLAY_IDI("Scene.LabelRow", declared_ / 10), box(1280, 14)) {
				for (unsigned column = 0; column < 10 && declared_ < load_; ++column) {
					const auto index = declared_++;
					auto* value = &labels_[variant_ == "repeated" ? 0 : index];
					if (variant_ == "changing" && !index) {
						changing_ = *value;
						changing_.back() = char('a' + action_ % 26);
						value = &changing_;
					}
					CLAY(CLAY_IDI("Scene.Label", index), box(128, 14)) {
						label(ui, {value->data(), value->size()}, 7);
					}
				}
			}
		}
	}
}

void Scene::regions(UiManager& ui) {
	if (kind_ == Kind::drag) {
		const auto id = CLAY_ID("Scene.Track");
		ui.setPointerPolicy(id, {});
		CLAY(id, box(640, 64, accent)) {
			const auto& input = ui.getCurrentFrameInput();
			const auto width = std::clamp(input.mouseX, 1.f, 640.f);
			CLAY(CLAY_ID("Scene.Position"), box(width, 64, foreground)) {}
			declared_ = load_;
		}
	} else {
		while (declared_ < load_) {
			CLAY(CLAY_IDI("Scene.RegionRow", declared_ / 64), box(1280, 24)) {
				for (unsigned column = 0; column < 64 && declared_ < load_; ++column) {
					const auto id = CLAY_IDI("Scene.Region", declared_);
					ui.setPointerPolicy(id, {});
					CLAY(id, box(20, 24, accent)) {
						++declared_;
					}
				}
			}
		}
	}
}

Status Scene::build(UiManager& ui, std::uint32_t action) noexcept try {
	if (!Clay_GetCurrentContext())
		return reject("no_layout");
	++builds_;
	action_ = action;
	if (!action && kind_ == Kind::mixed && variant_ == "changing")
		std::ranges::fill(values_, 0.5);
	completed_ = declared_ = 0;
	visible_ = load_;
	auto root = box(width_, height_, background(action));
	root.layout.layoutDirection = CLAY_TOP_TO_BOTTOM;
	root.clip = {true, true, true, {}};
	CLAY(CLAY_ID("Scene.Root"), root) {
		switch (kind_) {
		case Kind::empty:
			break;
		case Kind::width:
			CLAY(CLAY_ID("Scene.Strip"), box(float(load_ * 16), 24)) {
				for (unsigned index = 0; index < load_; ++index) {
					CLAY(CLAY_IDI("Scene.Child", index), box(16, 24, accent)) {
						++declared_;
					}
				}
			}
			visible_ = std::min(80u, load_);
			break;
		case Kind::depth:
		case Kind::clip:
		case Kind::overdraw:
		case Kind::passthrough:
			nested(ui, 0);
			break;
		case Kind::pixels:
			if (variant_ == "glyphs")
				text(ui);
			else if (variant_ == "tiles") {
				for (unsigned row = 0; row < 64; ++row) {
					CLAY(CLAY_IDI("Scene.PixelRow", row), box(1280, 13)) {
						for (unsigned column = 0; column < 64; ++column) {
							const auto color =
								Clay_Color{float(64 + column), float(80 + row), 156, 255};
							CLAY(CLAY_IDI("Scene.PixelTile", declared_), box(20, 13, color)) {
								++declared_;
							}
						}
					}
				}
			} else
				nested(ui, 0);
			break;
		case Kind::hover:
		case Kind::drag:
			regions(ui);
			break;
		case Kind::full:
		case Kind::culled:
		case Kind::scroll:
		case Kind::filter:
			rows(ui);
			visible_ = std::min(20u, (kind_ == Kind::filter ? matching() : load_) - first_);
			break;
#if FLOWUI_CONFIG_FSELI
		case Kind::mixed:
		case Kind::buttons:
		case Kind::theme:
			controls(ui);
			if (kind_ != Kind::buttons)
				visible_ = std::min(load_, 30u);
			break;
#endif
		case Kind::stream:
		case Kind::resident:
		case Kind::capacity:
			visible_ = sampled_.size();
			while (declared_ < sampled_.size()) {
				CLAY(CLAY_IDI("Scene.ImageRow", declared_ / 16), box(1280, 48)) {
					for (unsigned column = 0; column < 16 && declared_ < sampled_.size();
						 ++column) {
						auto panel = box(48, 48);
						panel.image.imageData = ui.imageData(sampled_[declared_].texture);
						CLAY(CLAY_IDI("Scene.Image", declared_), panel) {
							++declared_;
						}
					}
				}
			}
			break;
		case Kind::nativePreview:
		case Kind::resize:
		case Kind::viewport: {
			const auto side = kind_ == Kind::resize ? (action_ % 2 ? 1024.f : 512.f) : 128.f;
			auto preview = box(side, side);
			preview.image.imageData = ui.imageData(preview_);
			CLAY(CLAY_ID("Scene.Preview"), preview) {
				declared_ = load_;
			}
			break;
		}
		case Kind::labels:
		case Kind::wrap:
		case Kind::glyphs:
			text(ui);
			if (kind_ == Kind::labels)
				visible_ = std::min(load_, 600u);
			break;
		default:
			break;
		}
	}
	if (checkRecipient_) {
		const auto& interaction = ui.getPreviousFramesInteraction();
		if (kind_ == Kind::hover &&
			!interaction.isHovered(CLAY_IDI("Scene.Region", priorX_ > 20 ? 1 : 0)))
			return reject("wrong_hover_target");
		if (kind_ == Kind::buttons && interaction.isHovered(firstButton_) != (variant_ == "active"))
			return reject("wrong_button_hover");
		if (kind_ == Kind::drag && !(builds_ == 3 ? interaction.isPressed(CLAY_ID("Scene.Track"))
												  : interaction.isHeld(CLAY_ID("Scene.Track"))))
			return reject("lost_drag_capture");
		if (kind_ == Kind::passthrough) {
			const auto& hits = interaction.hoveredElementIds;
			if (hits.size() < load_)
				return reject("passthrough_count");
			for (unsigned index = 0; index < load_; ++index)
				if (hits[index] != CLAY_IDI("Scene.Nested", load_ - 1 - index).id)
					return reject("passthrough_order");
		}
	}
	return ui.frameStatus();
} catch (...) {
	return unexpectedError(detail::currentExceptionError(ErrorSite::AppFrameDispatch));
}

Status Scene::observe() noexcept {
	if (!Clay_GetCurrentContext() || !located(CLAY_ID("Scene.Root"), 0, 0, width_, height_))
		return reject("scene_surface");
	if (list()) {
		const unsigned begin = kind_ == Kind::full ? 0 : std::max(3u, first_) - 3;
		const unsigned total = kind_ == Kind::filter ? matching() : load_;
		const unsigned end = kind_ == Kind::full ? total : std::min(total, first_ + 23);
		const auto row = [&](unsigned index) {
			return CLAY_IDI("Scene.Record", kind_ == Kind::filter ? order_[index] : index);
		};
		if (declared_ != end - begin || !located(CLAY_ID("Scene.List"), 0, 0, 640, 560) ||
			!located(row(first_), 0, 0, 640, 28) ||
			!located(row(first_ + visible_ - 1), 0, 28.f * (visible_ - 1), 640, 28) ||
			!located(row(end - 1), 0, 28.f * (end - first_ - 1), 640, 28) ||
			(begin && !located(CLAY_ID("Scene.Leading"), 0, -28.f * first_, 640, 28.f * begin)) ||
			(end < total && !located(CLAY_ID("Scene.Trailing"), 0, 28.f * (end - first_), 640,
									 28.f * (total - end))))
			return reject("wrong_row_range");
	} else if (kind_ == Kind::pixels) {
		if (variant_ == "tiles") {
			if (declared_ != 4096 || !located(CLAY_IDI("Scene.PixelTile", 4095), 1260, 819, 20, 13))
				return reject("pixel_tiles");
		} else if (variant_ == "glyphs") {
			if (declared_ != 4096 || !located(CLAY_IDI("Scene.GlyphRow", 63), 0, 819, 1280, 13))
				return reject("pixel_glyphs");
		} else if (declared_ != 8 || !located(CLAY_IDI("Scene.Nested", 7), 0, 0, width_, height_))
			return reject("pixel_layers");
		declared_ = width_ * height_;
	} else if (kind_ == Kind::capacity) {
		if (!declared_ || declared_ != sampled_.size() ||
			(builds_ >= 10 && load_ == 256 && !recovered_))
			return reject("capacity_recovery_timeout");
	} else if (declared_ != load_)
		return reject("missing_declaration");
	if (kind_ == Kind::width &&
		!located(CLAY_IDI("Scene.Child", load_ - 1), 16.f * (load_ - 1), 0, 16, 24))
		return reject("strip_end");
	if (kind_ == Kind::depth && !located(CLAY_ID("Scene.Leaf"), 0, 0, 128, 128))
		return reject("missing_leaf");
	if (kind_ == Kind::clip &&
		(!located(CLAY_IDI("Scene.Grid", 255), 450, 480, 30, 30) ||
		 !located(CLAY_IDI("Scene.Nested", load_ - 1), 0, 0, 513 - load_, 513 - load_)))
		return reject("clip_end");
	if (kind_ == Kind::overdraw && !located(CLAY_IDI("Scene.Nested", load_ - 1), 0, 0, 1280, 840))
		return reject("missing_layer");
	if (kind_ == Kind::hover && !located(CLAY_IDI("Scene.Region", load_ - 1),
										 20 * ((load_ - 1) % 64), 24 * ((load_ - 1) / 64), 20, 24))
		return reject("missing_region");
	if (kind_ == Kind::buttons &&
		(!located(firstButton_, 0, 0, 80, 26) ||
		 !located(lastButton_, 80 * ((load_ - 1) % 16), 26 * ((load_ - 1) / 16), 80, 26)))
		return reject("button_geometry");
	if ((kind_ == Kind::mixed || kind_ == Kind::theme) &&
		(!detail::manager_storage::hasPointerElement(lastButton_.id) ||
		 !located(CLAY_IDI("Scene.ControlRow", load_ - 1), 0, 28.f * (load_ - 1), 1280, 28)))
		return reject("mixed_geometry");
	if (kind_ == Kind::labels &&
		!located(CLAY_IDI("Scene.Label", load_ - 1), 128 * ((load_ - 1) % 10),
				 14 * ((load_ - 1) / 10), 128, 14))
		return reject("label_geometry");
	if (kind_ == Kind::wrap) {
		const auto area = Clay_GetElementData(CLAY_ID("Scene.Words"));
		if (!area.found ||
			area.boundingBox.width != (variant_ == "alternating" && action_ % 2 ? 320 : 480) ||
			area.boundingBox.height <= 0)
			return reject("text_extent");
	}
	if (kind_ == Kind::glyphs && !located(CLAY_IDI("Scene.GlyphRow", (load_ - 1) / 64), 0,
										  13 * ((load_ - 1) / 64), 1280, 13))
		return reject("glyph_extent");
	const auto previewSide = kind_ == Kind::resize ? (action_ % 2 ? 1024.f : 512.f) : 128.f;
	if (name_.starts_with("viewport.") &&
		!located(CLAY_ID("Scene.Preview"), 0, 0, previewSide, previewSide))
		return reject("preview_bounds");
	if ((kind_ == Kind::stream || kind_ == Kind::resident || kind_ == Kind::capacity) &&
		!located(CLAY_IDI("Scene.Image", declared_ - 1), 48 * ((declared_ - 1) % 16),
				 48 * ((declared_ - 1) / 16), 48, 48))
		return reject("image_bounds");
	if (activations_)
		return reject("unexpected_activation");
	completed_ = load_;
	return {};
}

Status Scene::inject(AppService& app, std::uint32_t action, bool last) noexcept {
	if (!pointer())
		return {};
	auto* record = Access::record(Access::runtime(app), app.mainWindowId());
	if (!record)
		return reject("missing_window");
	auto& sink = record->inputState.sink();
	// A virtual press requires a focused input target, even on a desktop that
	// keeps focus in the terminal. Set up that precondition once before warmup.
	// A focus loss during the gesture must still cancel it and fail verification.
	if (kind_ == Kind::drag && !pendingInput_ && !record->inputState.focused()) {
		if (auto status = sink.focus({.target = app.mainWindowId(), .focused = true}); !status)
			return status;
	}
	priorX_ = record->frameInput.mouseX;
	checkRecipient_ = pendingInput_;
	expectedX_ = kind_ == Kind::hover && variant_ == "moving" && load_ > 1 && action % 2 ? 30.f
				 : kind_ == Kind::drag							  ? (action % 2 ? 620.f : 20.f)
				 : kind_ == Kind::buttons && variant_ != "active" ? 1278.f
																  : 10.f;
	const auto count = kind_ == Kind::drag ? load_ : 1;
	const float top = kind_ == Kind::buttons && variant_ != "active" ? 839.f : 10.f;
	for (unsigned index = 1; index <= count; ++index) {
		const float left = priorX_ + (expectedX_ - priorX_) * float(index) / count;
		if (auto status = sink.pointerMove({.device = device,
											.target = app.mainWindowId(),
											.kind = PointerKind::Virtual,
											.x = left,
											.y = top});
			!status)
			return status;
	}
	if (kind_ == Kind::drag && (!held_ || last)) {
		if (auto status = sink.pointerButton({.device = device,
											  .target = app.mainWindowId(),
											  .kind = PointerKind::Virtual,
											  .pressed = !last,
											  .phase = last ? InputPhase::End : InputPhase::Begin});
			!status)
			return status;
		held_ = !last;
	}
	pendingInput_ = true;
	return {};
}

Status Scene::stageImages() {
	if (assetDirectory_.empty())
		assetDirectory_ = "bench-image-inputs";
	if (!std::filesystem::create_directory(assetDirectory_))
		return reject("existing_image_directory");
	const auto base = std::filesystem::absolute(assetDirectory_);
	paths_.reserve(256);
	sampled_.reserve(256);
	pendingImages_.reserve(512);
	std::array<unsigned char, 128 * 128 * 3> rgb{};
	for (unsigned index = 0; index < 256; ++index) {
		const auto name = "bench-" + std::to_string(index) + ".ppm";
		const auto path = base / name;
		std::ofstream output(path, std::ios::binary);
		output << "P6\n128 128\n255\n";
		for (unsigned offset = 0; offset < rgb.size(); offset += 3) {
			rgb[offset] = index;
			rgb[offset + 1] = (seed_ + index * 17) % 256;
			rgb[offset + 2] = (seed_ + index * 73) % 256;
		}
		output.write(reinterpret_cast<const char*>(rgb.data()), rgb.size());
		output.close();
		if (!output)
			return reject("image_fixture_write");
		paths_.emplace_back(path.generic_string());
	}
	return {};
}

Status Scene::images(AppService& app) {
	if (kind_ == Kind::resident && builds_)
		return {};
	auto access = app.images();
	if (!access)
		return unexpectedError(access.error());
	auto& manager = access->get();
	auto& runtime = Access::runtime(app);
	auto& storage = Access::storageSystem(runtime);
	const auto key = [&](unsigned index) {
		const auto path = std::string_view(paths_[index]);
		return ResourceKey::fromName(path.substr(path.rfind('/') + 1));
	};
	if (kind_ == Kind::capacity && builds_) {
		if (!rejected_ || recovered_)
			return {};
		if (builds_ == 1) {
			auto& released = sampled_.back();
			const auto removed = manager.removeImage(key(released.source));
			if (!removed)
				return unexpectedError(removed.error());
			if (!*removed)
				return reject("capacity_release_failed");
			pendingImages_.emplace_back(released.texture.handle);
			sampled_.pop_back();
		}
		if (!pendingImages_.empty() && !storage.textureRetirementComplete(pendingImages_.front()))
			return {};
		pendingImages_.clear();
		const auto* record = Access::record(runtime, app.mainWindowId());
		if (!record || !record->storageFrame)
			return reject("missing_recovery_frame");
		const auto binding =
			storage.resolveTexture(record->storageFrame, replacement_.texture.handle);
		if (!binding.descriptorIndex || binding.state != detail::storage::ResourceState::Ready)
			return reject("capacity_recovery_failed");
		sampled_.emplace_back(replacement_);
		recovered_ = true;
		return {};
	}
	const auto keep = kind_ == Kind::stream ? 0u : load_;
	while (sampled_.size() > keep) {
		const auto& image = sampled_.back();
		const auto removed = manager.removeImage(key(image.source));
		if (!removed)
			return unexpectedError(removed.error());
		if (!*removed)
			return reject("missing_image_registration");
		if (pendingImages_.size() >= 512)
			return reject("retirement_backlog");
		pendingImages_.emplace_back(image.texture.handle);
		sampled_.pop_back();
	}
	std::erase_if(pendingImages_,
				  [&](auto handle) { return storage.textureRetirementComplete(handle); });
	const auto initial = sampled_.size();
	for (unsigned offset = initial; offset < load_; ++offset) {
		const auto index = kind_ == Kind::resident ? offset : nextImage_++ % 256;
		const auto inserted = manager.registerImage(key(index), paths_[index]);
		if (!inserted)
			return unexpectedError(inserted.error());
		if (!*inserted)
			return reject("unexpected_replacement");
		const auto texture = manager.getTexture(key(index));
		if (!texture)
			return unexpectedError(texture.error());
		if (!texture->handle || texture->sourceWidth != 128 || texture->sourceHeight != 128 ||
			std::ranges::any_of(
				sampled_,
				[&](const auto& item) { return item.texture.handle == texture->handle; }) ||
			std::ranges::find(pendingImages_, texture->handle) != pendingImages_.end())
			return reject("image_identity");
		sampled_.emplace_back(*texture, index);
	}
	// Include decode and synchronous upload in the batch. Never time a
	// fallback rectangle as if the requested image had been sampled.
	if (auto status = Access::renderer(runtime).drainTransfers(); !status)
		return status;
	// The Release provider compiles out windowSnapshot.liveBindings. Resolve
	// explicitly in the current frame to verify distinct non-fallback slots.
	const auto* record = Access::record(runtime, app.mainWindowId());
	if (!record || !record->storageFrame)
		return reject("no_window_frame");
	std::array<bool, 256> bound{};
	unsigned resolved = 0;
	for (const auto& item : sampled_) {
		const auto metadata = storage.textureMetadata(item.texture.handle);
		if (metadata.state != detail::storage::ResourceState::Ready ||
			metadata.sourceWidth != 128 || metadata.sourceHeight != 128)
			return reject("image_not_ready");
		if (kind_ == Kind::capacity && resolved == 255) {
			try {
				const auto excess =
					storage.resolveTexture(record->storageFrame, item.texture.handle);
				return reject(excess.descriptorIndex ? "unexpected_extra_binding"
													 : "unexpected_fallback");
			} catch (const FlowUiException& exception) {
				const auto error = exception.error();
				if (error.code != ErrorCode::StorageCapacityExceeded ||
					error.site != ErrorSite::ResourceResolveTexture)
					return unexpectedError(error);
				++rejected_;
				replacement_ = item;
				break;
			}
		}
		const auto binding = storage.resolveTexture(record->storageFrame, item.texture.handle);
		const auto slot = binding.descriptorIndex;
		if (!slot || slot >= bound.size() || bound[slot] ||
			binding.state != detail::storage::ResourceState::Ready)
			return reject("non_unique_image_binding");
		bound[slot] = true;
		++resolved;
	}
	peakBindings_ = std::max(peakBindings_, resolved);
	uploaded_ += static_cast<unsigned>(sampled_.size() - initial);
	if (rejected_)
		sampled_.pop_back();
	return {};
}

Status Scene::afterDraw(AppService& app) noexcept try {
	if (kind_ != Kind::stream && kind_ != Kind::resident && kind_ != Kind::capacity)
		return {};
	auto& storage = Access::storageSystem(Access::runtime(app));
	std::erase_if(pendingImages_,
				  [&](auto handle) { return storage.textureRetirementComplete(handle); });
#if FLOWUI_CONFIG_DEV_MODE
	const auto snapshot = storage.windowSnapshot(app.mainWindowId());
	if (snapshot.bindingCapacity < load_ + 1 || snapshot.liveBindings < load_)
		return reject("insufficient_bindings");
#endif
	return {};
} catch (...) {
	return unexpectedError(detail::currentExceptionError(ErrorSite::AppFrameDispatch));
}

Status Scene::viewport(AppService& app) {
	auto access = app.viewPorts(app.mainWindowId());
	if (!access)
		return unexpectedError(access.error());
	auto& manager = access->get();
	if (!builds_) {
		if (viewportReady_) {
			auto removed = manager.remove("bench.preview");
			if (!removed)
				return unexpectedError(removed.error());
			if (!*removed)
				return reject("lost_producer");
		}
#if FLOWUI_CONFIG_VIEWPORT_INTEROP && FLOWUI_CONFIG_RENDERER_VULKAN
		if (kind_ == Kind::nativePreview || kind_ == Kind::resize) {
			NativeViewportUiSettings settings{};
			if (kind_ == Kind::nativePreview) {
				settings.pixelExtent = {load_, load_};
				settings.sizingPolicy = ViewportSizingPolicy::FixedPixels;
			}
			const auto created = vulkan::createNativeViewport(
				manager, "bench.preview", settings, {},
				[this](const vulkan::InPassContext& context) noexcept -> Status {
					const auto extent = context.target.extent;
					const auto side = kind_ == Kind::resize ? (action_ % 2 ? 1024u : 512u) : load_;
					if (extent.width != side || extent.height != side ||
						productions_ + 1 != builds_ || !context.commandBuffer ||
						!context.target.generation)
						return reject("native_producer_extent_or_count");
					if (!action_)
						replacements_ = 0;
					if (kind_ == Kind::resize && action_) {
						if (outputSide_ == side || context.target.generation == outputGeneration_)
							return reject("stale_viewport_target");
						++replacements_;
					}
					outputSide_ = side;
					outputGeneration_ = context.target.generation;
					++productions_;
					VkClearAttachment fill{};
					fill.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
					fill.clearValue.color = {{64.f / 255, 48.f / 255, 32.f / 255, 1}};
					VkClearRect rectangle{.rect = {.extent = extent}, .layerCount = 1};
					vkCmdClearAttachments(context.commandBuffer, 1, &fill, 1, &rectangle);
					fill.clearValue.color = {{float(action_ & 255) / 255,
											  float((action_ >> 8) & 255) / 255, 64.f / 255, 1}};
					rectangle.rect = {{int(side / 16), int(side / 16)}, {side / 2, side / 2}};
					vkCmdClearAttachments(context.commandBuffer, 1, &fill, 1, &rectangle);
					return {};
				});
			if (!created)
				return unexpectedError(created.error());
			if (!*created)
				return reject("duplicate_native_producer");
			viewportReady_ = true;
		} else
#endif
		{
			ViewPortCreateInfo info{};
			info.pixelExtent = {load_, load_};
			info.sizingPolicy = ViewportSizingPolicy::FixedPixels;
			info.logicalExtent = {128, 128};
			auto created = manager.create(
				"bench.preview", info, [this](CommonViewportContext& context) noexcept -> Status {
					if (context.metrics().pixelExtent != PixelExtent{load_, load_} ||
						productions_ + 1 != builds_)
						return reject("producer_extent_or_count");
					++productions_;
					outputSide_ = context.metrics().pixelExtent.width;
					const std::array<ViewportCommand, 2> commands{
						ViewportRectangle{.bounds = {0, 0, 128, 128}, .colorRgba8 = 0xff203040u},
						ViewportRectangle{.bounds = {8, 8, 64, 64},
										  .colorRgba8 = 0xff400000u + (action_ & 65535u)}};
					return context.draw(commands);
				});
			if (!created)
				return unexpectedError(created.error());
			if (!*created)
				return reject("duplicate_producer");
			viewportReady_ = true;
		}
	}
	auto texture = manager.getTexture("bench.preview");
	if (!texture)
		return unexpectedError(texture.error());
	preview_ = *texture;
	return {};
}

#if FLOWUI_CONFIG_FSELI
Status Scene::theme(AppService& app, std::uint32_t action) {
	auto themes = app.themes();
	if (!themes)
		return unexpectedError(themes.error());
	auto& manager = themes->get();
	constexpr Clay_Color base{40, 64, 96, 255}, alternate{180, 75, 27, 255};
	using Theme = FSEL::FSELTheme;
	if (!themeReady_) {
		Theme original{};
		original.buttonTheme.idle.backgroundColor = base;
		auto other = original;
		other.buttonTheme.idle.backgroundColor = alternate;
		if (variant_ == "swap") {
			other.buttonTheme.idle.borderColor = foreground;
			other.labelTheme.textColor = alternate;
			other.buttonTheme.idle.labelColor = base;
		}
		if (auto status = manager.registerTheme<Theme>("bench.base", original); !status)
			return status;
		if (auto status = manager.registerTheme<Theme>("bench.other", other, false); !status)
			return status;
		themeReady_ = true;
	}
	const bool changed = variant_ != "same" && action % 2;
	if (auto status = manager.setActiveVariant<Theme>(
			changed ? ResourceKey::fromName("bench.other") : ResourceKey::fromName("bench.base"));
		!status)
		return status;
	const auto resolved = manager.getActiveTheme<Theme>();
	if (!resolved)
		return unexpectedError(resolved.error());
	if (resolved->get().buttonTheme.idle.backgroundColor.r != (changed ? alternate.r : base.r))
		return reject("wrong_theme_token");
	return {};
}
#endif

Status Scene::beforeBuild(AppService& app, std::uint32_t action) noexcept try {
	if (kind_ == Kind::stream || kind_ == Kind::resident || kind_ == Kind::capacity)
		return images(app);
	if (name_.starts_with("viewport."))
		return viewport(app);
#if FLOWUI_CONFIG_FSELI
	if (kind_ == Kind::theme)
		return theme(app, action);
#endif
	if (!pendingInput_)
		return {};
	const auto* record = Access::record(Access::runtime(app), app.mainWindowId());
	if (!record)
		return reject("missing_window");
	unsigned moves = 0;
	for (const auto& event : record->inputState.events()) {
		if (const auto* move = std::get_if<PointerMoveEvent>(&event)) {
			if (move->device != device)
				return reject("external_input");
			++moves;
		}
	}
	// FlowUi coalesces unchanged coordinates. The first injection of a new level
	// can also coincide with the previous level's final resting pointer.
	const auto expectedMoves = priorX_ == expectedX_ ? 0u : kind_ == Kind::drag ? load_ : 1u;
	if (moves != expectedMoves && (checkRecipient_ || moves > 1))
		return reject("wrong_move_count");
	if (record->frameInput.mouseX != expectedX_)
		return reject("wrong_pointer_position");
	if (record->frameInput.mouseDown[0] != held_)
		return reject(record->inputState.focused() ? "wrong_pointer_button" : "input_focus_lost");
	return {};
} catch (...) {
	return unexpectedError(detail::currentExceptionError(ErrorSite::AppFrameDispatch));
}

std::uint64_t Scene::expectedDigest() const noexcept {
	return digest(name_, variant_, {seed_, completed_, action_, declared_, visible_, first_});
}

#if BENCH_RECORDING
Status Scene::verify(std::span<const RenderPrimitive> primitives,
					 std::span<const ClipInterval> clips, std::uint32_t action) noexcept {
	actualDigest_ = 0;
	if (primitives.empty() || primitives.front().kind != PrimitiveKind::Shape)
		return reject("missing_root");
	const auto& root = primitives.front();
	const auto color = background(action);
	const auto rgba =
		0xff000000u | unsigned(color.b) << 16 | unsigned(color.g) << 8 | unsigned(color.r);
	if (root.colorRgba8 != rgba || root.bounds.x != 0 || root.bounds.y != 0 ||
		root.bounds.width != 1280 || root.bounds.height != 840)
		return reject("wrong_frame_marker");
	unsigned covered = 0;
	for (const auto& clip : clips) {
		if (!clip.primitiveCount || clip.firstPrimitive != covered || clip.clip.width <= 0 ||
			clip.clip.height <= 0)
			return reject("broken_clip");
		covered += clip.primitiveCount;
	}
	if (covered != primitives.size())
		return reject("missing_clips");
	const auto glyphs =
		std::ranges::count(primitives, PrimitiveKind::Glyph, &RenderPrimitive::kind);
	if (kind_ == Kind::empty && primitives.size() != 1)
		return reject("nonempty_frame");
	if (kind_ != Kind::empty && primitives.size() <= 1)
		return reject("blank_scene");
	if (kind_ == Kind::depth && (primitives.size() != 2 || primitives.back().bounds.width != 128))
		return reject("leaf_bounds");
	if (kind_ == Kind::clip && (primitives.size() != 257 || clips.back().clip.width != 513 - load_))
		return reject("clipped_tile_count");
	if (kind_ == Kind::width && primitives.size() < visible_ + 1)
		return reject("missing_children");
	if (kind_ == Kind::hover && primitives.size() != load_ + 1)
		return reject("missing_hover_regions");
	if (kind_ == Kind::drag &&
		(primitives.size() != 3 || primitives.back().bounds.width != (action % 2 ? 620.f : 20.f)))
		return reject("wrong_drag_position");
	if (kind_ == Kind::buttons && glyphs != 5 * load_)
		return reject("button_labels");
	if (kind_ == Kind::labels && glyphs < 24 * visible_)
		return reject("label_glyphs");
	if (kind_ == Kind::wrap && glyphs < 4)
		return reject("wrapped_words");
	if ((kind_ == Kind::mixed || kind_ == Kind::theme) && glyphs < 10 * visible_)
		return reject("control_labels");
	if (kind_ == Kind::theme) {
		const auto expectedColor = variant_ != "same" && action % 2 ? 0xff1b4bb4u : 0xff604028u;
		if (std::ranges::none_of(primitives, [&](const auto& primitive) {
				return primitive.kind == PrimitiveKind::Shape &&
					   primitive.colorRgba8 == expectedColor;
			}))
			return reject("theme_color");
	}
	if (kind_ == Kind::viewport &&
		(primitives.size() != 2 || primitives.back().kind != PrimitiveKind::Image ||
		 primitives.back().resourceIndex == noPacketResource))
		return reject("missing_preview");
	if (list() && glyphs < visible_ * 24)
		return reject("list_labels");
	const auto marker = (root.colorRgba8 & 15u) | ((root.colorRgba8 >> 8) - 24u & 15u) << 4 |
						((root.colorRgba8 >> 16) - 32u & 15u) << 8;
	actualDigest_ =
		digest(name_, variant_, {seed_, completed_, marker, declared_, visible_, first_});
	return {};
}
#endif

void Scene::retire() noexcept {
	labels_.clear();
	words_.clear();
	values_.clear();
}
} // namespace bench
