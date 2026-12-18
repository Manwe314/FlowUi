#pragma once
#include "FlowUi/Private/Core/Runtime/input/InputService.hpp"
#include "FlowUi/Private/Core/Service/managers/storage/ResourceKeyNormalization.hpp"
#include "FlowUi/Private/Core/UserInterface/PointerInteraction.hpp"
#include "FlowUi/Private/Core/UserInterface/text/TextLineBreaker.hpp"
#include "Workloads/Utf8.hpp"
#include <string>

namespace bench {
/** Stable independently decoded bytes for the rotating sequence. */
class Decode {
public:
	bool prepare(unsigned count, std::string_view variant) {
		const auto& pattern = utf8::patterns[variant == "ascii" ? 0 : 1];
		storage_.reserve(count + utf8::phases * utf8::blockBytes);
		for (unsigned block = 0; block < count / utf8::blockBytes + utf8::phases; ++block) {
			storage_.append(pattern.bytes);
			storage_[block * utf8::blockBytes] = static_cast<char>('A' + block % utf8::phases);
		}
		for (unsigned phase = 0; phase < utf8::phases; ++phase) {
			inputs_[phase] = std::string_view(storage_).substr(phase * utf8::blockBytes, count);
			expected_[phase] = utf8::reference(pattern, phase, count);
		}
		return count % utf8::blockBytes == 0;
	}
	[[nodiscard]] std::uint64_t operator()(unsigned index) const noexcept {
		std::uint64_t digest = 0;
		return utf8::decode(inputs_[index % utf8::phases], digest) ? digest : 0;
	}
	[[nodiscard]] std::uint64_t reference(unsigned index) const noexcept {
		return expected_[index % utf8::phases];
	}

private:
	std::string storage_;
	std::array<std::string_view, utf8::phases> inputs_;
	std::array<std::uint64_t, utf8::phases> expected_;
};

/** Unit-advance clusters with two alternating widths. Includes output allocation. */
class Wrap {
public:
	bool prepare(unsigned count, std::string_view variant) {
		text_.assign(count, 'a');
		layout_.clusters.reserve(count);
		for (unsigned offset = 0; offset < count; ++offset)
			layout_.clusters.emplace_back(
				FlowUi::detail::text::TextLayoutCluster{.startByte = offset,
														.endByte = offset + 1u,
														.xStart = float(offset),
														.xEnd = float(offset + 1)});
		layout_.success = true;
		return variant == "clusters";
	}
	[[nodiscard]] std::uint64_t operator()(unsigned index) const {
		const auto lines =
			FlowUi::detail::text::breakVisualLines(text_, layout_, float(15 + index % 2));
		std::uint64_t digest = 1;
		for (const auto& line : lines)
			digest = combine(digest, line.startByte, line.endByte);
		return digest;
	}
	[[nodiscard]] std::uint64_t reference(unsigned index) const noexcept {
		std::uint64_t digest = 1;
		const unsigned width = 15 + index % 2;
		for (std::size_t offset = 0; offset < text_.size(); offset += width)
			digest = combine(digest, offset, std::min(offset + width, text_.size()));
		return digest;
	}

private:
	static std::uint64_t combine(std::uint64_t previous, std::size_t start,
								 std::size_t end) noexcept {
		return previous * 1099511628211ULL + (start << 16) + end;
	}
	FlowUi::detail::text::TextLayoutResult layout_;
	std::string text_;
};

/** Exercise both normalizations and the explicit wrong-domain path. */
class Keys {
public:
	bool prepare(unsigned count, std::string_view variant) {
		local_ = variant == "local";
		mismatch_ = variant == "mismatch";
		inputs_.reserve(count + 1);
		for (unsigned offset = 0; offset <= count; ++offset) {
			auto key = FlowUi::ResourceKey::fromName(std::to_string(offset));
			inputs_.emplace_back(mismatch_ ? key.withDomain(FlowUi::ResourceDomain::Icon) : key);
		}
		return true;
	}
	[[nodiscard]] std::uint64_t operator()(unsigned index) const noexcept {
		using namespace FlowUi;
		using namespace FlowUi::detail::managerStorage;
		std::uint64_t digest = 1;
		for (auto key : batch(index)) {
			const auto result = normalizeResourceKey(
				key, ResourceDomain::Image,
				local_ ? ResourceScope::WindowLocal : ResourceScope::AppShared, MainWindowId);
			if (!result) {
				if (!mismatch_ || result.error().code != ErrorCode::ResourceKindMismatch)
					return 0;
				digest = digest * 31 + 1;
			} else {
				if (mismatch_ || result->domain != internalDomain(ResourceDomain::Image) ||
					result->window != (local_ ? MainWindowId : InvalidWindowId))
					return 0;
				digest = digest * 31 + result->name;
			}
		}
		return digest;
	}
	[[nodiscard]] std::uint64_t reference(unsigned index) const noexcept {
		std::uint64_t digest = 1;
		for (auto key : batch(index))
			digest = digest * 31 + (mismatch_ ? 1 : key.value);
		return digest;
	}

private:
	[[nodiscard]] std::span<const FlowUi::ResourceKey> batch(unsigned index) const noexcept {
		return {inputs_.data() + index % 2, inputs_.size() - 1};
	}
	std::vector<FlowUi::ResourceKey> inputs_;
	bool local_ = false, mismatch_ = false;
};

/** One operation queues and consumes the entire ordered motion sequence. */
class Enqueue {
public:
	bool prepare(unsigned count, std::string_view variant) {
		inputs_.reserve(count + 1);
		for (unsigned offset = 0; offset <= count; ++offset)
			inputs_.emplace_back(FlowUi::PointerMoveEvent{
				.device = 42, .target = FlowUi::MainWindowId, .x = float(offset), .y = 23});
		return variant == "moves" && service_.initialize() &&
			   service_.registerTarget(FlowUi::MainWindowId, state_);
	}
	[[nodiscard]] std::uint64_t operator()(unsigned index) {
		service_.beginTick();
		for (std::size_t offset = 0; offset + 1 < inputs_.size(); ++offset)
			if (!state_.sink().pointerMove(inputs_[offset + index % 2]))
				return 0;
		if (!service_.poll(.01) || !service_.frameInput(state_, .01))
			return 0;
		std::uint64_t digest = 1;
		const auto events = service_.events(state_);
		if (events.size() + 1 != inputs_.size())
			return 0;
		for (const auto& event : events) {
			const auto* move = std::get_if<FlowUi::PointerMoveEvent>(&event);
			if (!move || move->device != 42 || move->target != FlowUi::MainWindowId ||
				move->y != 23)
				return 0;
			digest = digest * 31 + static_cast<unsigned>(move->x);
		}
		return digest;
	}
	[[nodiscard]] std::uint64_t reference(unsigned index) const noexcept {
		std::uint64_t digest = 1;
		for (unsigned offset = 0; offset + 1 < inputs_.size(); ++offset)
			digest = digest * 31 + offset + index % 2;
		return digest;
	}

private:
	FlowUi::detail::input::InputState state_;
	FlowUi::detail::input::InputService service_;
	std::vector<FlowUi::PointerMoveEvent> inputs_;
};

/** Construct a horizontal Clay forest once and probe alternating end regions. */
class Hits {
public:
	~Hits() { Clay_SetCurrentContext(previous_); }
	bool prepare(unsigned count, std::string_view variant) {
		count_ = count;
		ids_.reserve(count);
		storage_.resize(Clay_MinMemorySize());
		if (!Clay_Initialize(
				Clay_CreateArenaWithCapacityAndMemory(storage_.size(), storage_.data()),
				{float(count * 10), 10}, {}))
			return false;
		Clay_BeginLayout();
		Clay_ElementDeclaration bounds{};
		bounds.layout.sizing = {CLAY_SIZING_FIXED(10), CLAY_SIZING_FIXED(10)};
		for (unsigned child = 0; child < count; ++child) {
			const auto id = CLAY_IDI("probe", child);
			CLAY(id, bounds) {
				ids_.emplace_back(id.id);
			}
		}
		static_cast<void>(Clay_EndLayout(0));
		bool captured = false;
		if (!FlowUi::detail::manager_storage::collectPointerHits({5, 5}, traversal_, hits_,
																 captured) ||
			hits_.size() != 2 || hits_.front() != ids_.front())
			return false;
		root_ = hits_.back();
		return variant == "ends";
	}
	[[nodiscard]] std::uint64_t operator()(unsigned index) noexcept {
		bool captured = false;
		if (!FlowUi::detail::manager_storage::collectPointerHits(
				{float(5 + (index % 2) * (count_ - 1) * 10), 5}, traversal_, hits_, captured) ||
			hits_.size() != 2 || hits_.back() != root_)
			return 0;
		return hits_.front();
	}
	[[nodiscard]] std::uint64_t reference(unsigned index) const noexcept {
		return index % 2 ? ids_.back() : ids_.front();
	}

private:
	std::vector<std::byte> storage_;
	std::vector<std::int32_t> traversal_;
	std::vector<std::uint32_t> hits_, ids_;
	Clay_Context* previous_ = Clay_GetCurrentContext();
	unsigned count_ = 0, root_ = 0;
};
} // namespace bench
