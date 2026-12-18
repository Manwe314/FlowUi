#pragma once
#include "FlowUi/Private/Contracts/renderer/RenderPacket.hpp"
#include "FlowUi/Public/Core/Service/graphics/TextureRef.hpp"
#include <array>
#include <clay.h>
#include <cstdint>
#include <filesystem>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace FlowUi {
class UiManager;
class AppService;
} // namespace FlowUi
namespace bench {

/** Single-window benchmark scenes. State is private to one process and never shared by cases. */
class Scene final {
public:
	/** Select a compiled scene and one of its declared variants before preparation. */
	void bind(std::string_view name, std::string_view variant) noexcept;
	/** Stage deterministic sources only in the campaign's private output. */
	void setAssetDirectory(const std::filesystem::path& output) {
		assetDirectory_ = output / "inputs";
	}
	/** Inspect image binding state after a successful draw. */
	[[nodiscard]] FlowUi::Status afterDraw(FlowUi::AppService& app) noexcept;
	/** Maximum number of distinct non-fallback descriptors resolved in a batch. */
	[[nodiscard]] std::uint32_t peakBindings() const noexcept { return peakBindings_; }
	/** Number of retired logical texture generations still retained after the last draw. */
	[[nodiscard]] std::uint32_t pendingImages() const noexcept { return pendingImages_.size(); }
	/** Number of image payloads successfully registered and made ready. */
	[[nodiscard]] std::uint32_t uploadedImages() const noexcept { return uploaded_; }
	/** Count expected texture binding rejections independently of application failures. */
	[[nodiscard]] std::uint32_t capacityRejections() const noexcept { return rejected_; }
	/** Verify a new binding only after the old generation was physically retired. */
	[[nodiscard]] bool capacityRecovered() const noexcept { return recovered_; }
	/** Allocate immutable labels and initialize the model before launching. */
	[[nodiscard]] FlowUi::Status prepare(std::uint32_t seed) noexcept;
	/** Restore initial model state and choose a prefix. */
	[[nodiscard]] FlowUi::Status enterLevel(std::uint32_t load) noexcept;
	/** Emit one deterministic action into the real UI. */
	[[nodiscard]] FlowUi::Status build(FlowUi::UiManager& ui, std::uint32_t action) noexcept;
	/** Check post-layout geometry against the intended model. */
	[[nodiscard]] FlowUi::Status observe() noexcept;
	/** Offer the following action before the runtime's next input poll. */
	[[nodiscard]] FlowUi::Status inject(FlowUi::AppService& app, std::uint32_t action,
										bool last) noexcept;
	/** End input checks once the final release was consumed, before Agentic retires. */
	void finishInput() noexcept { pendingInput_ = checkRecipient_ = false; }
	/** Reconcile normalized input at the point where it is consumed. */
	[[nodiscard]] FlowUi::Status beforeBuild(FlowUi::AppService& app,
											 std::uint32_t action) noexcept;
#if BENCH_RECORDING
	/** Match a retained render packet to this scene's action and visible portion. */
	[[nodiscard]] FlowUi::Status
	verify(std::span<const FlowUi::detail::render::RenderPrimitive> primitives,
		   std::span<const FlowUi::detail::render::ClipInterval> clips,
		   std::uint32_t action) noexcept;
#endif
	/** Number of units whose model and layout checks succeeded. */
	[[nodiscard]] std::uint32_t constructed() const noexcept { return completed_; }
	/** Model entries handed to the scene builder for the last action. */
	[[nodiscard]] std::uint32_t declared() const noexcept { return declared_; }
	/** Visible portion in the scene's primary units. */
	[[nodiscard]] std::uint32_t visible() const noexcept { return visible_; }
	/** First visible model index in the last action. */
	[[nodiscard]] std::uint32_t first() const noexcept { return first_; }
	/** Model-only duration for the most recent ordered-row transformation. */
	[[nodiscard]] std::uint64_t modelNs() const noexcept { return modelNs_; }
	/** Ordered model digest, independent of presentation. */
	[[nodiscard]] std::uint64_t orderDigest() const noexcept { return orderDigest_; }
	/** Number of rows left after filtering. */
	[[nodiscard]] std::uint32_t matching() const noexcept { return order_.size(); }
	/** Verify that every viewport image was produced in the intended frame. */
	[[nodiscard]] bool producerComplete() const noexcept {
		return !name_.starts_with("viewport.") || productions_ == builds_;
	}
	/** Actual producer target size validated inside its recording callback. */
	[[nodiscard]] std::uint32_t outputSide() const noexcept { return outputSide_; }
	/** Number of production callbacks completed for this level. */
	[[nodiscard]] std::uint32_t productions() const noexcept { return productions_; }
	/** Number of verified target replacements since the starting action. */
	[[nodiscard]] std::uint32_t replacements() const noexcept { return replacements_; }
	/** Digest from observed geometry and action counters. */
	[[nodiscard]] std::uint64_t expectedDigest() const noexcept;
	/** Digest corroborated by the retained render packet. */
	[[nodiscard]] std::uint64_t actualDigest() const noexcept { return actualDigest_; }
	/** First failed work check. */
	[[nodiscard]] std::string_view failure() const noexcept { return failure_; }
	/** Release fixture data after retirement. */
	void retire() noexcept;

private:
	enum class Kind {
		unknown,
		empty,
		width,
		depth,
		clip,
		buttons,
		mixed,
		full,
		culled,
		scroll,
		hover,
		passthrough,
		drag,
		labels,
		wrap,
		glyphs,
		overdraw,
		filter,
		theme,
		viewport,
		resident,
		stream,
		capacity,
		pixels,
		nativePreview,
		resize
	};
	[[nodiscard]] FlowUi::Status reject(std::string_view reason) noexcept;
	[[nodiscard]] bool list() const noexcept;
	[[nodiscard]] bool pointer() const noexcept;
	void nested(FlowUi::UiManager& ui, std::uint32_t depth);
	void rows(FlowUi::UiManager& ui);
	void controls(FlowUi::UiManager& ui);
	void text(FlowUi::UiManager& ui);
	void regions(FlowUi::UiManager& ui);
	[[nodiscard]] FlowUi::Status viewport(FlowUi::AppService& app);
	[[nodiscard]] FlowUi::Status theme(FlowUi::AppService& app, std::uint32_t action);
	void filter();
	[[nodiscard]] FlowUi::Status images(FlowUi::AppService& app);
	[[nodiscard]] FlowUi::Status stageImages();
	struct Image {
		FlowUi::TextureRef texture{};
		std::uint32_t source{};
	};
	std::filesystem::path assetDirectory_;
	std::vector<std::string> paths_;
	std::vector<Image> sampled_;
	std::vector<FlowUi::TextureHandle> pendingImages_;
	Image replacement_{};
	std::uint32_t uploaded_{}, peakBindings_{}, nextImage_{}, rejected_{};
	std::uint32_t width_ = 1280, height_ = 840;
	bool recovered_{};
	std::uint64_t outputGeneration_{};
	std::uint32_t outputSide_{}, replacements_{};
	FlowUi::TextureRef preview_{};
	std::vector<std::uint32_t> order_;
	std::vector<std::array<char, 24>> labels_;
	std::vector<double> values_;
	std::string words_;
	std::string_view name_, variant_, failure_;
	std::array<char, 24> changing_{};
	Clay_ElementId firstButton_{}, lastButton_{};
	std::uint64_t actualDigest_{}, modelNs_{}, orderDigest_{};
	std::uint32_t seed_{}, load_{}, declared_{}, visible_{}, first_{}, action_{}, completed_{},
		builds_{}, activations_{}, productions_{};
	float priorX_{}, expectedX_{};
	Kind kind_ = Kind::unknown;
	bool pendingInput_{}, held_{}, themeReady_{}, viewportReady_{}, checkRecipient_{};
};
} // namespace bench
