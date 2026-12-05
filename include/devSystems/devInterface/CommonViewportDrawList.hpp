#pragma once

#include "FlowUi/Public/Contracts/renderer/ViewportTypes.hpp"
#include "clay.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <vector>

namespace FlowUi::devSystems::interface_elements {

/** Preserve authored sRGB color bytes and opacity until floating-point shader conversion. */
[[nodiscard]] inline uint32_t commonViewportColor(Clay_Color color) noexcept {
	const auto byte = [](float value) noexcept {
		return uint32_t(std::clamp(std::round(value), 0.0f, 255.0f));
	};
	return byte(color.r) | (byte(color.g) << 8) | (byte(color.b) << 16) | (byte(color.a) << 24);
}

/** Owned semantic geometry cache. Glyph placements retain catalogue identities rather than atlas
 * UVs. */
class CommonViewportDrawList {
public:
	CommonViewportDrawList() = default;
	CommonViewportDrawList(const CommonViewportDrawList&) = delete;
	CommonViewportDrawList& operator=(const CommonViewportDrawList&) = delete;
	CommonViewportDrawList(CommonViewportDrawList&&) noexcept = default;
	CommonViewportDrawList& operator=(CommonViewportDrawList&&) noexcept = default;
	void clear() noexcept {
		operations_.clear();
		glyphs_.clear();
		primitives_ = 0;
	}
	void reserve(size_t operations, size_t glyphs = 0) {
		operations_.reserve(operations);
		glyphs_.reserve(glyphs);
	}
	void rectangle(ViewportRect bounds, Clay_Color color) {
		operations_.emplace_back(
			ViewportRectangle{.bounds = bounds, .colorRgba8 = commonViewportColor(color)});
		++primitives_;
	}
	void pushClip(ViewportRect bounds) { operations_.emplace_back(ViewportPushClip{bounds}); }
	void popClip() { operations_.emplace_back(ViewportPopClip{}); }
	void glyph(ManagedGlyphReference reference, ViewportRect bounds) {
		glyphs_.emplace_back(PositionedGlyph{reference, bounds});
	}
	/** Finish the glyph interval appended since firstGlyph. */
	void glyphRun(size_t firstGlyph, Clay_Color color) {
		if (glyphs_.size() > firstGlyph) {
			operations_.emplace_back(
				GlyphInterval{firstGlyph, glyphs_.size() - firstGlyph, commonViewportColor(color)});
			primitives_ += glyphs_.size() - firstGlyph;
		}
	}
	[[nodiscard]] size_t glyphCount() const noexcept { return glyphs_.size(); }
	[[nodiscard]] size_t primitiveCount() const noexcept { return primitives_; }
	[[nodiscard]] size_t commandCount() const noexcept { return operations_.size(); }
	[[nodiscard]] uint64_t preparedBytes() const noexcept {
		return operations_.size() * sizeof(Operation) + glyphs_.size() * sizeof(PositionedGlyph);
	}
	[[nodiscard]] uint64_t capacityBytes() const noexcept {
		return operations_.capacity() * sizeof(Operation) +
			   glyphs_.capacity() * sizeof(PositionedGlyph) +
			   emitted_.capacity() * sizeof(ViewportCommand);
	}
	/** Resolve current atlas publications and copy commands into the preparation attempt. */
	[[nodiscard]] Status draw(CommonViewportContext& context) noexcept {
		try {
			emitted_.clear();
			emitted_.reserve(operations_.size());
			for (const auto& operation : operations_) {
				if (const auto* rectangle = std::get_if<ViewportRectangle>(&operation))
					emitted_.emplace_back(*rectangle);
				else if (const auto* clip = std::get_if<ViewportPushClip>(&operation))
					emitted_.emplace_back(*clip);
				else if (std::holds_alternative<ViewportPopClip>(operation))
					emitted_.emplace_back(ViewportPopClip{});
				else {
					const auto& interval = std::get<GlyphInterval>(operation);
					auto use = context.resources().useGlyphRun(
						{std::span<const PositionedGlyph>(glyphs_).subspan(interval.first,
																		   interval.count),
						 interval.color});
					if (!use)
						return unexpectedError(use.error());
					emitted_.emplace_back(*use);
				}
			}
			return context.draw(emitted_);
		} catch (...) {
			return unexpectedError(
				makeError(ErrorCode::ViewportRecordingFailed, ErrorSite::ViewportRecord));
		}
	}

private:
	struct GlyphInterval {
		size_t first = 0;
		size_t count = 0;
		uint32_t color = 0;
	};
	using Operation =
		std::variant<ViewportRectangle, ViewportPushClip, ViewportPopClip, GlyphInterval>;
	std::vector<Operation> operations_{};
	std::vector<PositionedGlyph> glyphs_{};
	std::vector<ViewportCommand> emitted_{};
	size_t primitives_ = 0;
};
} // namespace FlowUi::devSystems::interface_elements
