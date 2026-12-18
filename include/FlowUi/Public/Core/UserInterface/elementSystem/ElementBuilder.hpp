#pragma once
#include "FlowUi/Private/Core/Service/errorManagement/ApiBoundary.hpp"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <source_location>
#include <stdexcept>
#include <string_view>
#include <type_traits>
#include <utility>

#include "FlowUi/Public/Core/Service/AppService.hpp"
#include "FlowUi/Public/Core/BootStrap/configuration/BuildConfig.hpp"
#include "FlowUi/Public/Contracts/elementSystem/ElementContexts.hpp"
#include "FlowUi/Public/Core/Service/managers/ActionManager.hpp"
#include "FlowUi/Public/Core/Service/managers/ElementManager.hpp"
#include "FlowUi/Public/Core/UserInterface/UiManager.hpp"
#include "clay.h"
#include "devSystems/devMonitoringAndReporting/timing/DevTimingZone.hpp"
#include "devSystems/devTooling/bake/DevBakedChanges.hpp"
#if FLOWUI_CONFIG_DEV_MODE
#include "FlowUi/Private/Core/Service/utility/TypeOperations.hpp"
#include "FlowUi/Private/Core/UserInterface/elementSystem/FlowUiElementBridge.hpp"
#endif

namespace FlowUi {

/** @addtogroup flowui_element_system
 * @{
 */

template <typename Element>
Clay_ElementId ElementBuildContext<Element>::clayID() const {
	return uiManager.toClayEID(id);
}

#if FLOWUI_CONFIG_DEV_MODE
template <typename Element>
devSystems::DevTimingRecorder* ElementBuildContext<Element>::devTimingRecorder() const noexcept {
	return uiManager.devTimingRecorder();
}
#endif

template <typename Element>
Result<FlowElementID> ElementBuildContext<Element>::childID(LocalElementName name) const noexcept try {
	return uiManager.resolveLocalElementID(id, ElementType::definitionId, name);
} catch (...) {
	return unexpectedError(detail::currentExceptionError(ErrorSite::UiManagerDefineElement));
}

template <typename Element>
Result<FlowElementID> ElementBuildContext<Element>::childID(RuntimeElementName name) const noexcept try {
	return uiManager.resolveLocalElementID(id, ElementType::definitionId, name);
} catch (...) {
	return unexpectedError(detail::currentExceptionError(ErrorSite::UiManagerDefineElement));
}

template <typename Element>
Result<FlowElementID> ElementBuildContext<Element>::childID(IndexedElementName name) const noexcept try {
	return uiManager.resolveIndexedElementID(id, ElementType::definitionId, name);
} catch (...) {
	return unexpectedError(detail::currentExceptionError(ErrorSite::UiManagerDefineElement));
}

template <typename Element>
Result<Clay_ElementId> ElementBuildContext<Element>::clayID(LocalElementName name) const noexcept try {
	auto child = childID(name);
	if (!child) return unexpectedError(child.error());
	return uiManager.toClayEID(*child);
} catch (...) {
	return unexpectedError(detail::currentExceptionError(ErrorSite::UiManagerDefineElement));
}

template <typename Element>
Result<Clay_ElementId> ElementBuildContext<Element>::clayID(RuntimeElementName name) const noexcept try {
	auto child = childID(name);
	if (!child) return unexpectedError(child.error());
	return uiManager.toClayEID(*child);
} catch (...) {
	return unexpectedError(detail::currentExceptionError(ErrorSite::UiManagerDefineElement));
}

template <typename Element>
Result<Clay_ElementId> ElementBuildContext<Element>::clayID(IndexedElementName name) const noexcept try {
	auto child = childID(name);
	if (!child) return unexpectedError(child.error());
	return uiManager.toClayEID(*child);
} catch (...) {
	return unexpectedError(detail::currentExceptionError(ErrorSite::UiManagerDefineElement));
}

template <typename Element>
Result<FlowElementPartID> ElementBuildContext<Element>::part(FlowElementPart declaration) const noexcept try {
	return uiManager.resolveElementPartID(ElementType::definitionId, id, declaration);
} catch (...) {
	return unexpectedError(detail::currentExceptionError(ErrorSite::UiManagerDefineElement));
}

template <typename Element>
template <FlowElement PartElement>
ElementBuilder<PartElement> ElementBuildContext<Element>::createPart(
	const PartElement& element,
	FlowElementPart declaration) const {
	return uiManager.createElement(element, detail::requireApiValue(part(declaration)));
}

template <typename Element>
ActionInvocationStatus ElementInteractionContext<Element>::invoke(ActionCall call) {
	return uiManager.actions().invoke(call, ActionInvocationSource{
		.kind = actionInvocationSourceKind_,
		.window = uiManager.windowId(),
		.element = id,
	});
}

template <typename Element>
Result<ActionAvailability> ElementInteractionContext<Element>::actionAvailability(
	ActionCall call) const noexcept try {
	return uiManager.actions().availability(call);
} catch (...) {
	return unexpectedError(detail::currentExceptionError(ErrorSite::UiManagerDefineElement));
}

template <typename Element>
Clay_ElementId ElementInteractionContext<Element>::clayID() const {
	return uiManager.toClayEID(id);
}

template <typename Element>
Result<FlowElementID> ElementInteractionContext<Element>::childID(LocalElementName name) const noexcept try {
	return uiManager.resolveLocalElementID(id, ElementType::definitionId, name);
} catch (...) {
	return unexpectedError(detail::currentExceptionError(ErrorSite::UiManagerDefineElement));
}

template <typename Element>
Result<FlowElementID> ElementInteractionContext<Element>::childID(RuntimeElementName name) const noexcept try {
	return uiManager.resolveLocalElementID(id, ElementType::definitionId, name);
} catch (...) {
	return unexpectedError(detail::currentExceptionError(ErrorSite::UiManagerDefineElement));
}

template <typename Element>
Result<FlowElementID> ElementInteractionContext<Element>::childID(IndexedElementName name) const noexcept try {
	return uiManager.resolveIndexedElementID(id, ElementType::definitionId, name);
} catch (...) {
	return unexpectedError(detail::currentExceptionError(ErrorSite::UiManagerDefineElement));
}

template <typename Element>
Result<Clay_ElementId> ElementInteractionContext<Element>::clayID(LocalElementName name) const noexcept try {
	auto child = childID(name);
	if (!child) return unexpectedError(child.error());
	return uiManager.toClayEID(*child);
} catch (...) {
	return unexpectedError(detail::currentExceptionError(ErrorSite::UiManagerDefineElement));
}

template <typename Element>
Result<Clay_ElementId> ElementInteractionContext<Element>::clayID(RuntimeElementName name) const noexcept try {
	auto child = childID(name);
	if (!child) return unexpectedError(child.error());
	return uiManager.toClayEID(*child);
} catch (...) {
	return unexpectedError(detail::currentExceptionError(ErrorSite::UiManagerDefineElement));
}

template <typename Element>
Result<Clay_ElementId> ElementInteractionContext<Element>::clayID(IndexedElementName name) const noexcept try {
	auto child = childID(name);
	if (!child) return unexpectedError(child.error());
	return uiManager.toClayEID(*child);
} catch (...) {
	return unexpectedError(detail::currentExceptionError(ErrorSite::UiManagerDefineElement));
}

template <typename Element>
Result<FlowElementPartID> ElementInteractionContext<Element>::part(FlowElementPart declaration) const noexcept try {
	return uiManager.resolveElementPartID(ElementType::definitionId, id, declaration);
} catch (...) {
	return unexpectedError(detail::currentExceptionError(ErrorSite::UiManagerDefineElement));
}

template <typename Element>
template <FlowElement PartElement>
ElementBuilder<PartElement> ElementInteractionContext<Element>::createPart(
	const PartElement& element,
	FlowElementPart declaration) const {
	return uiManager.createElement(element, detail::requireApiValue(part(declaration)));
}

/**
 * @brief Prepare a single typed element invocation with UiManager::createElement().
 *
 * The builder owns a parameter draft and the resolved element identity.
 * It captures the parent for later name changes. The tag selects the
 * behavior at compile time. Use the builder only in this window's active
 * build. Setters return this builder by reference. Views, pointers and models
 * inside the draft remain borrowed and must stay valid through rendering.
 *
 * draw() and construct() run hooks synchronously. Validation failures throw
 * FlowUiException. Exceptions from application assignments, mutators, resource
 * construction and callbacks propagate unchanged. A failure latches a frame
 * error. Leave the builder and propagate the failure to managed dispatch,
 * which cancels the frame. Scope cleanup preserves application mutations.
 *
 * @tparam Element Complete empty tag satisfying FlowElement.
 */
template <FlowElement Element>
class ElementBuilder {
public:
	/** @brief Complete element definition type selected at compile time. */
	using ElementType = std::remove_cvref_t<Element>;
	/** @brief Builder-owned parameter payload, or NoElementParameters when omitted. */
	using ParametersType = ParametersOf<ElementType>;
	/** @brief Context supplied to buildElement() and constructElement(). */
	using BuildContext = ElementBuildContext<ElementType>;
	/** @brief Context supplied to pointer event hooks and runLogic(). */
	using InteractionContext = ElementInteractionContext<ElementType>;

private:
	friend class UiManager;
	/**
	 * @brief Bind a pending invocation to the window and its borrowed managers.
	 *
	 * UiManager::createElement() resolves the nonzero identity and captures
	 * the parent used for later name changes. Developer builds also record
	 * the call site and whether the identity came from AutoID().
	 */
	ElementBuilder(UiManager& uiManager, ElementManager& elementManager, WindowId window,
				   FlowElementID parentId, FlowElementID elementId
#if FLOWUI_CONFIG_DEV_MODE
				   ,
				   std::source_location sourceLocation = std::source_location::current(),
				   bool automaticIdentity = false
#endif
				   )
		: uiManager_(uiManager), elementManager_(elementManager), window_(window),
		  parentId_(parentId), elementId_(elementId)
#if FLOWUI_CONFIG_DEV_MODE
		  ,
		  captureAsDevInternal_(detail::element::isDevInternal<ElementType>()),
		  sourceLocation_(sourceLocation), automaticIdentity_(automaticIdentity)
#endif
	{}

public:
	/**
	 * @brief Override both pointer responses for this invocation.
	 *
	 * A definition can provide a static pointerPolicy. Otherwise, a press,
	 * hold or release hook consumes both channels. A hover-only definition
	 * consumes hover and ignores primary gestures. A definition with no pointer
	 * hooks ignores both. Set the policy before draw() or construct() to
	 * replace those defaults. Hooks read the previous completed snapshot.
	 *
	 * @return This builder for chaining.
	 */
	[[nodiscard]] ElementBuilder& setPointerPolicy(PointerPolicy policy) noexcept {
		pointerPolicy_ = policy;
		pointerDeclaration_ = detail::manager_storage::PointerDeclaration::Element;
		return *this;
	}

	/**
	 * @brief Copy a complete parameter draft into the builder. Nested views remain borrowed.
	 *
	 * @par Example
	 * The @ref md_docs_2api_2elements "Element API" opens with the
	 * `Counter` definition and its `counter` instance.
	 * @code{.cpp}
	 * auto builder = ui.createElement(counter, "counter");
	 * Counter::Parameters parameters{.width = 160.0f};
	 * builder.setParameters(parameters).draw();
	 * @endcode
	 */
	[[nodiscard]] ElementBuilder& setParameters(const ParametersType& parameters) try {
		params_ = parameters;
		return *this;
	} catch (...) {
		uiManager_.recordFrameError(detail::currentExceptionError(ErrorSite::UiManagerInvokeElement));
		throw;
	}

	/**
	 * @brief Move a complete parameter draft into the builder. Nested views remain borrowed.
	 *
	 * @par Example
	 * The @ref md_docs_2api_2elements "Element API" opens with the
	 * `Counter` definition and its `counter` instance.
	 * @code{.cpp}
	 * auto builder = ui.createElement(counter, "counter");
	 * Counter::Parameters parameters{.width = 160.0f};
	 * builder.setParameters(std::move(parameters)).draw();
	 * @endcode
	 */
	[[nodiscard]] ElementBuilder& setParameters(ParametersType&& parameters) try {
		params_ = std::move(parameters);
		return *this;
	} catch (...) {
		uiManager_.recordFrameError(detail::currentExceptionError(ErrorSite::UiManagerInvokeElement));
		throw;
	}

	/**
	 * @brief Mutate the owned draft immediately without retaining the mutator.
	 *
	 * @par Example
	 * The @ref md_docs_2api_2elements "Element API" opens with the
	 * `Counter` definition and its `counter` instance.
	 * @code{.cpp}
	 * auto builder = ui.createElement(counter, "counter");
	 * builder.mergeParams([](Counter::Parameters& parameters) { parameters.width = 160.0f; }).draw();
	 * @endcode
	 */
	template <typename MergeFn>
	[[nodiscard]] ElementBuilder& mergeParams(MergeFn&& mergeFn) try {
		static_assert(
			std::is_invocable_v<MergeFn, ParametersType&>,
			"FlowUi: mergeParams expects a callable invocable with ParametersType&.");
		std::forward<MergeFn>(mergeFn)(params_);
		return *this;
	} catch (...) {
		uiManager_.recordFrameError(detail::currentExceptionError(ErrorSite::UiManagerInvokeElement));
		throw;
	}

	/**
	 * @brief Resolve a replacement local name under the parent captured at creation.
	 *
	 * @par Example
	 * The @ref md_docs_2api_2elements "Element API" opens with the
	 * `Counter` definition and its `counter` instance.
	 * @code{.cpp}
	 * auto builder = ui.createElement(counter, "counter");
	 * builder.withID("renamed").draw();
	 * @endcode
	 */
	[[nodiscard]] ElementBuilder& withID(LocalElementName name) try {
		elementId_ = uiManager_.resolveLocalElementID(
			parentId_, ElementType::definitionId, name);
#if FLOWUI_CONFIG_DEV_MODE
		automaticIdentity_ = false;
#endif
		return *this;
	} catch (...) {
		const auto error = detail::currentExceptionError(ErrorSite::UiManagerInvokeElement);
		uiManager_.recordFrameError(error);
		throw;
	}

	/**
	 * @brief Resolve a runtime name under the captured parent while the spelling is live.
	 *
	 * @par Example
	 * The @ref md_docs_2api_2elements "Element API" opens with the
	 * `Counter` definition and its `counter` instance.
	 * @code{.cpp}
	 * auto builder = ui.createElement(counter, "counter");
	 * builder.withID(FlowUi::RuntimeName("renamed")).draw();
	 * @endcode
	 */
	[[nodiscard]] ElementBuilder& withID(RuntimeElementName name) try {
		elementId_ = uiManager_.resolveLocalElementID(
			parentId_, ElementType::definitionId, name);
#if FLOWUI_CONFIG_DEV_MODE
		automaticIdentity_ = false;
#endif
		return *this;
	} catch (...) {
		const auto error = detail::currentExceptionError(ErrorSite::UiManagerInvokeElement);
		uiManager_.recordFrameError(error);
		throw;
	}

	/**
	 * @brief Resolve an indexed or keyed name under the captured parent.
	 *
	 * @par Example
	 * The @ref md_docs_2api_2elements "Element API" opens with the
	 * `Counter` definition and its `counter` instance.
	 * @code{.cpp}
	 * auto builder = ui.createElement(counter, "counter");
	 * builder.withID(FlowUi::Indexed("row", 1)).draw();
	 * @endcode
	 */
	[[nodiscard]] ElementBuilder& withID(IndexedElementName name) try {
		elementId_ = uiManager_.resolveIndexedElementID(
			parentId_, ElementType::definitionId, name);
#if FLOWUI_CONFIG_DEV_MODE
		automaticIdentity_ = false;
#endif
		return *this;
	} catch (...) {
		const auto error = detail::currentExceptionError(ErrorSite::UiManagerInvokeElement);
		uiManager_.recordFrameError(error);
		throw;
	}

	/**
	 * @brief Resolve a source-location identity under the captured parent.
	 *
	 * @par Example
	 * The @ref md_docs_2api_2elements "Element API" opens with the
	 * `Counter` definition and its `counter` instance.
	 * @code{.cpp}
	 * auto builder = ui.createElement(counter, "counter");
	 * builder.withID(FlowUi::AutoID()).draw();
	 * @endcode
	 */
	[[nodiscard]] ElementBuilder& withID(AutoElementName name) try {
		elementId_ = uiManager_.resolveAutomaticElementID(
			parentId_, ElementType::definitionId, name);
#if FLOWUI_CONFIG_DEV_MODE
		automaticIdentity_ = true;
#endif
		return *this;
	} catch (...) {
		const auto error = detail::currentExceptionError(ErrorSite::UiManagerInvokeElement);
		uiManager_.recordFrameError(error);
		throw;
	}

	/**
	 * @brief Use the supplied nonzero FlowElementID directly as the instance identity.
	 *
	 * @par Example
	 * The @ref md_docs_2api_2elements "Element API" opens with the
	 * `Counter` definition and its `counter` instance.
	 * @code{.cpp}
	 * auto builder = ui.createElement(counter, "counter");
	 * builder.withID(id).draw();
	 * @endcode
	 */
	[[nodiscard]] ElementBuilder& withID(FlowElementID id) try {
		if (!id) throw FlowUiException(makeError(ErrorCode::InvalidElementId, ErrorSite::UiManagerDefineElement));
		elementId_ = id;
#if FLOWUI_CONFIG_DEV_MODE
		automaticIdentity_ = false;
#endif
		return *this;
	} catch (...) {
		const auto error = detail::currentExceptionError(ErrorSite::UiManagerInvokeElement);
		uiManager_.recordFrameError(error);
		throw;
	}

	/**
	 * @brief Use a nonzero global ID without resolving it against the captured parent.
	 *
	 * @par Example
	 * The @ref md_docs_2api_2elements "Element API" opens with the
	 * `Counter` definition and its `counter` instance.
	 * @code{.cpp}
	 * auto builder = ui.createElement(counter, "counter");
	 * builder.withID(FlowUi::Global<counter>("toolbar/counter")).draw();
	 * @endcode
	 */
	[[nodiscard]] ElementBuilder& withID(GlobalFlowID id) try {
		if (!id) throw FlowUiException(makeError(ErrorCode::InvalidElementId, ErrorSite::UiManagerDefineElement));
		elementId_ = uiManager_.normalizeGlobalElementID(id);
#if FLOWUI_CONFIG_DEV_MODE
		automaticIdentity_ = false;
#endif
		return *this;
	} catch (...) {
		const auto error = detail::currentExceptionError(ErrorSite::UiManagerInvokeElement);
		uiManager_.recordFrameError(error);
		throw;
	}

	/**
	 * @brief Use a nonzero semantic part ID at its original owner.
	 *
	 * @par Example
	 * The @ref md_docs_2api_2elements "Element API" opens with the
	 * `Counter` definition and its `counter` instance.
	 * @code{.cpp}
	 * auto builder = ui.createElement(counter, "counter");
	 * constexpr auto owner = FlowUi::Global<counter>("toolbar/counter");
	 * const auto part = FlowUi::PartID(counter, owner, FlowUi::Part("label"));
	 * builder.withID(part).draw();
	 * @endcode
	 */
	[[nodiscard]] ElementBuilder& withID(FlowElementPartID id) try {
		if (!id) throw FlowUiException(makeError(ErrorCode::InvalidElementId, ErrorSite::UiManagerDefineElement));
		elementId_ = uiManager_.normalizePartElementID(id);
#if FLOWUI_CONFIG_DEV_MODE
		automaticIdentity_ = false;
#endif
		return *this;
	} catch (...) {
		const auto error = detail::currentExceptionError(ErrorSite::UiManagerInvokeElement);
		uiManager_.recordFrameError(error);
		throw;
	}

	/**
	 * @brief Mark this invocation as internal UI for developer capture.
	 * The setting has no effect in builds without developer support.
	 */
	ElementBuilder& setDevInternalCapture(bool isDevInternal = true) noexcept {
#if FLOWUI_CONFIG_DEV_MODE
		captureAsDevInternal_ = isDevInternal;
#else
		(void)isDevInternal;
#endif
		return *this;
	}

	/**
	 * @brief Run enabled events and logic, then open the root returned by constructElement().
	 *
	 * Requires ConstructibleFlowElement. After a successful call, emit the
	 * children and call UiManager::drawConstructed() once. SkipBuildCallback
	 * does not suppress constructElement().
	 *
	 * @par Example
	 * The @ref md_docs_2api_2elements "Element API" opens with the
	 * `Counter` definition and its `counter` instance.
	 * @code{.cpp}
	 * auto builder = ui.createElement(counter, "counter");
	 * builder.construct();
	 * ui.createElement(counter, "child").draw();
	 * ui.drawConstructed();
	 * @endcode
	 */
	void construct(ElementDrawOptions options = ElementDrawOptions::Default)
		requires ConstructibleFlowElement<ElementType> try {
		detail::requireApiSuccess(uiManager_.frameStatus());
		invoke<OutputMode::Construct>(options);

		detail::requireApiSuccess(uiManager_.frameStatus());
	} catch (...) {
		uiManager_.recordFrameError(detail::currentExceptionError(ErrorSite::UiManagerInvokeElement));
		throw;
	}

	/**
	 * @brief Run enabled events, logic and buildElement() synchronously.
	 *
	 * Requires DrawableFlowElement. SkipEventCallbacks suppresses pointer
	 * callbacks. Logic and drawing have their own skip flags.
	 *
	 * @par Example
	 * The @ref md_docs_2api_2elements "Element API" opens with the
	 * `Counter` definition and its `counter` instance.
	 * @code{.cpp}
	 * auto builder = ui.createElement(counter, "counter");
	 * builder.draw(FlowUi::ElementDrawOptions::SkipEventCallbacks);
	 * @endcode
	 */
	void draw(ElementDrawOptions options = ElementDrawOptions::Default)
		requires DrawableFlowElement<ElementType> try {
		detail::requireApiSuccess(uiManager_.frameStatus());
		invoke<OutputMode::Draw>(options);

		detail::requireApiSuccess(uiManager_.frameStatus());
	} catch (...) {
		uiManager_.recordFrameError(detail::currentExceptionError(ErrorSite::UiManagerInvokeElement));
		throw;
	}

private:
	enum class OutputMode : uint8_t {
		Draw,
		Construct,
	};

	struct FlowScopeGuard {
		UiManager* uiManager = nullptr;
		size_t priorDepth = 0;
		bool active = true;

		FlowScopeGuard(UiManager& ui, FlowElementID id)
			: uiManager(&ui), priorDepth(ui.pushFlowScope(id)) {}

		~FlowScopeGuard() {
			if (active && uiManager) uiManager->restoreFlowScope(priorDepth);
		}

		void release() noexcept { active = false; }
	};

	struct ConstructedDepthGuard {
		UiManager* uiManager = nullptr;
		size_t baseline = 0;
		bool active = true;

		explicit ConstructedDepthGuard(UiManager& ui)
			: uiManager(&ui), baseline(ui.constructedElementDepth()) {}

		~ConstructedDepthGuard() {
			if (active && uiManager) uiManager->closeConstructedToDepth(baseline, true);
		}

		void release() noexcept { active = false; }
	};

	static constexpr bool hasEventHooks =
		detail::element::HasOnHoveredHook<ElementType> ||
		detail::element::HasOnPressedHook<ElementType> ||
		detail::element::HasOnHeldHook<ElementType> ||
		detail::element::HasOnReleasedHook<ElementType>;

	[[nodiscard]] static constexpr PointerPolicy defaultPointerPolicy() {
		if constexpr (requires { ElementType::pointerPolicy; })
			return ElementType::pointerPolicy;
		if constexpr (detail::element::HasOnPressedHook<ElementType> ||
					  detail::element::HasOnHeldHook<ElementType> ||
					  detail::element::HasOnReleasedHook<ElementType>)
			return {};
		return {detail::element::HasOnHoveredHook<ElementType> ? PointerResponse::Consume
															   : PointerResponse::Ignore,
				PointerResponse::Ignore};
	}

	static constexpr bool hasInteractionHooks =
		hasEventHooks || detail::element::HasRunLogicHook<ElementType>;

#if FLOWUI_CONFIG_DEV_MODE
	struct DevCaptureScope {
		UiManager* uiManager = nullptr;
		devSystems::tooling::DevTreeCapture::Token token{};
		bool closeOnDestruction = true;

		~DevCaptureScope() {
			if (closeOnDestruction && uiManager) {
				detail::dev_tooling_bridge::endCapturedFlowElement(*uiManager, token);
			}
		}

		void leaveOpen() noexcept { closeOnDestruction = false; }
	};

	struct DevInternalScopeGuard {
		UiManager* uiManager = nullptr;
		bool active = false;

		DevInternalScopeGuard(UiManager& ui, bool enter) noexcept
			: uiManager(&ui), active(enter) {
			if (active) {
				uiManager->enterDevInternalScope();
			}
		}

		~DevInternalScopeGuard() {
			if (active && uiManager) {
				uiManager->leaveDevInternalScope();
			}
		}

		void release() noexcept { active = false; }
	};
#endif

	template <OutputMode Mode>
	void invoke(ElementDrawOptions options) {
		FlowScopeGuard flowScope{uiManager_, elementId_};

#if FLOWUI_CONFIG_DEV_MODE
		if (uiManager_.isDevPassivePreview())
			options = options | ElementDrawOptions::SkipEventCallbacks |
					  ElementDrawOptions::SkipLogicCallback;
		if constexpr (!detail::element::isDevInternal<ElementType>())
			if (auto* registry = uiManager_.devSchemaRegistry())
				registry->template registerElementPreview<ElementType>();
		// Route header-only builder capture through the internal runtime bridge.
		detail::claimFlowRootForDev(
			uiManager_,
			elementId_,
			ElementType::definitionId,
			sourceLocation_.file_name(),
			static_cast<uint32_t>(sourceLocation_.line()),
			static_cast<uint32_t>(sourceLocation_.column()),
			sourceLocation_.function_name(),
			automaticIdentity_);
#endif

#if FLOWUI_CONFIG_DEV_MODE && FLOWUI_CONFIG_DEV_TIMING_LEVEL >= 1
		devSystems::ElementTimingZone invocationTiming(
			uiManager_.devTimingRecorder(), ElementType::definitionId, elementId_);
#endif
		auto invocation = [&]() {
#if FLOWUI_CONFIG_DEV_MODE
			FLOWUI_DEV_TIMING_ZONE_DEEP_IF(
				uiManager_.devTimingRecorder(), devSystems::TimingCategory::Element,
				devSystems::TimingZoneRole::Work, "flowui.element.registration_state");
#endif
			return detail::element::ElementInvocation<ElementType>::begin(
				elementManager_, uiManager_, window_, elementId_);
		}();

#if FLOWUI_CONFIG_DEV_MODE
		const bool isDevInternal =
			captureAsDevInternal_ || uiManager_.isDevInternalScope();
		DevInternalScopeGuard devInternalGuard{uiManager_, isDevInternal};
		auto* overrides = uiManager_.devOverrideEngine();
		auto authored_parameters = !isDevInternal && overrides
			? overrides->captureAuthoredParameters(ElementType::definitionId, std::addressof(params_))
			: devSystems::tooling::DevAuthoredElementCapture{};
#endif

#if FLOWUI_CONFIG_BAKED_CHANGES
#if FLOWUI_CONFIG_DEV_MODE
		if (!isDevInternal)
#endif
			baked::applyBakedElementDefaults<ElementType>(
				detail::element::toInstanceKey(elementId_), params_);
#endif

#if FLOWUI_CONFIG_DEV_MODE
		if (!isDevInternal && overrides) {
			overrides->applyElement(ElementType::definitionId, window_,
				detail::element::toInstanceKey(elementId_), std::addressof(params_),
				uiManager_.devTimingRecorder());
		}
#endif

		Clay_ElementId rootElementId{};
		if constexpr (Mode == OutputMode::Construct) {
			rootElementId = uiManager_.toClayEID(elementId_);
		}

		uiManager_.registerPointerPolicy(
			FlowIDToClayID(elementId_), elementId_.value, pointerPolicy_, pointerDeclaration_,
			elementDrawOptionsHas(options, ElementDrawOptions::SkipEventCallbacks));
		ConstructedDepthGuard constructedDepth{uiManager_};

		{
#if FLOWUI_CONFIG_DEV_MODE
			FLOWUI_DEV_TIMING_ZONE_BALANCED_IF(
				uiManager_.devTimingRecorder(), devSystems::TimingCategory::Element,
				devSystems::TimingZoneRole::Work, "flowui.element.interaction_hooks");
#endif
			invokeInteractionHooks(invocation, elementId_, options);
		}

		if constexpr (Mode == OutputMode::Draw) {
			if (elementDrawOptionsHas(options, ElementDrawOptions::SkipBuildCallback)) {
#if FLOWUI_CONFIG_DEV_MODE && FLOWUI_CONFIG_DEV_TIMING_LEVEL >= 1
				invocationTiming.end();
#endif
				return;
			}
		}
		BuildContext buildContext{invocation, params_};
#if FLOWUI_CONFIG_DEV_MODE
		const auto treeToken = detail::dev_tooling_bridge::beginCapturedFlowElement(
			uiManager_, ElementType::definitionId, detail::element::debugName<ElementType>(),
			detail::typeToken<ElementType>(), elementId_, isDevInternal,
			Mode == OutputMode::Construct, sourceLocation_.file_name(),
			static_cast<uint32_t>(sourceLocation_.line()),
			static_cast<uint32_t>(sourceLocation_.column()), sourceLocation_.function_name());
		DevCaptureScope devCapture{&uiManager_, treeToken};
#endif
		if constexpr (Mode == OutputMode::Draw) {
			{
#if FLOWUI_CONFIG_DEV_MODE
				FLOWUI_DEV_TIMING_ZONE_BALANCED_IF(
					uiManager_.devTimingRecorder(), devSystems::TimingCategory::Element,
					devSystems::TimingZoneRole::Work, "flowui.element.build_callback");
#endif
				ElementType::buildElement(buildContext);
			}
#if FLOWUI_CONFIG_DEV_MODE
			captureEffectiveParameters(treeToken, invocation, std::move(authored_parameters));
#endif
		} else {
			Clay_ElementDeclaration declaration{};
			{
#if FLOWUI_CONFIG_DEV_MODE
				FLOWUI_DEV_TIMING_ZONE_BALANCED_IF(
					uiManager_.devTimingRecorder(), devSystems::TimingCategory::Element,
					devSystems::TimingZoneRole::Work, "flowui.element.construct_callback");
#endif
				declaration = ElementType::constructElement(buildContext);
			}
#if FLOWUI_CONFIG_DEV_MODE
			captureEffectiveParameters(treeToken, invocation, std::move(authored_parameters));
#endif
			if (uiManager_.constructedElementDepth() != constructedDepth.baseline) {
				detail::terminateForFatalError(makeError(ErrorCode::InternalInvariantBroken, ErrorSite::ElementInvoke));
			}
#if FLOWUI_CONFIG_DEV_MODE && FLOWUI_CONFIG_DEV_TIMING_LEVEL >= 1
			invocationTiming.end();
#endif
			uiManager_.retainConstructedElement(
				rootElementId, elementId_, flowScope.priorDepth
#if FLOWUI_CONFIG_DEV_MODE
				, treeToken
				, isDevInternal
#endif
#if FLOWUI_CONFIG_DEV_MODE && FLOWUI_CONFIG_DEV_TIMING_LEVEL >= 2
				, ElementType::definitionId
#endif
			);
			Clay__OpenElementWithId(rootElementId);
			Clay__ConfigureOpenElement(declaration);
			constructedDepth.release();
			flowScope.release();
#if FLOWUI_CONFIG_DEV_MODE
			devCapture.leaveOpen();
#endif
		}
#if FLOWUI_CONFIG_DEV_MODE && FLOWUI_CONFIG_DEV_TIMING_LEVEL >= 1
		if constexpr (Mode == OutputMode::Draw) invocationTiming.end();
#endif
	}

#if FLOWUI_CONFIG_DEV_MODE
	void captureEffectiveParameters(
		devSystems::tooling::DevTreeCapture::Token treeToken,
		const detail::element::ElementInvocation<ElementType>& invocation,
		devSystems::tooling::DevAuthoredElementCapture authored_parameters) noexcept {
		if (!treeToken || treeToken.node == devSystems::tooling::InvalidFlowNode) return;
		if (auto* overrides = uiManager_.devOverrideEngine()) {
			overrides->captureElement(
				ElementType::definitionId,
				window_,
				detail::element::toInstanceKey(elementId_),
				treeToken.node,
				std::addressof(params_),
				uiManager_.devTimingRecorder(), std::move(authored_parameters),
				invocation.capturedStatePayload(), invocation.capturedResourcesPayload(),
				uiManager_.isDevInternalScope());
		}
	}
#endif

	void invokeInteractionHooks(
		detail::element::ElementInvocation<ElementType>& invocation,
		FlowElementID elementId,
		ElementDrawOptions options) {
		if constexpr (!hasInteractionHooks) {
			(void)invocation;
			(void)elementId;
			(void)options;
			return;
		} else {
			bool invokeEvents = false;
			bool invokeLogic = false;
			if constexpr (hasEventHooks) {
				invokeEvents = !elementDrawOptionsHas(
					options, ElementDrawOptions::SkipEventCallbacks);
			}
			if constexpr (detail::element::HasRunLogicHook<ElementType>) {
				invokeLogic = !elementDrawOptionsHas(
					options, ElementDrawOptions::SkipLogicCallback);
			}
			if (!invokeEvents && !invokeLogic) return;

			const InteractionSnapshot& previousInteraction =
				uiManager_.getPreviousFramesInteraction();
			InteractionContext context{
				invocation, params_, previousInteraction};

			if (invokeEvents) {
				if constexpr (detail::element::HasOnHoveredHook<ElementType>) {
					if (previousInteraction.isHovered(elementId)) {
						FLOWUI_DEV_TIMING_ZONE_DEEP_IF(
							uiManager_.devTimingRecorder(), devSystems::TimingCategory::Element,
							devSystems::TimingZoneRole::Work, "flowui.element.on_hovered");
						context.setActionInvocationSourceKind(
							ActionInvocationSourceKind::ElementHovered);
						ElementType::onHovered(context);
					}
				}
				if constexpr (detail::element::HasOnPressedHook<ElementType>) {
					if (previousInteraction.isPressed(elementId)) {
						FLOWUI_DEV_TIMING_ZONE_DEEP_IF(
							uiManager_.devTimingRecorder(), devSystems::TimingCategory::Element,
							devSystems::TimingZoneRole::Work, "flowui.element.on_pressed");
						context.setActionInvocationSourceKind(
							ActionInvocationSourceKind::ElementPressed);
						ElementType::onPressed(context);
					}
				}
				if constexpr (detail::element::HasOnHeldHook<ElementType>) {
					if (previousInteraction.isHeld(elementId)) {
						FLOWUI_DEV_TIMING_ZONE_DEEP_IF(
							uiManager_.devTimingRecorder(), devSystems::TimingCategory::Element,
							devSystems::TimingZoneRole::Work, "flowui.element.on_held");
						context.setActionInvocationSourceKind(
							ActionInvocationSourceKind::ElementHeld);
						ElementType::onHeld(context);
					}
				}
				if constexpr (detail::element::HasOnReleasedHook<ElementType>) {
					if (previousInteraction.isReleased(elementId)) {
						FLOWUI_DEV_TIMING_ZONE_DEEP_IF(
							uiManager_.devTimingRecorder(), devSystems::TimingCategory::Element,
							devSystems::TimingZoneRole::Work, "flowui.element.on_released");
						context.setActionInvocationSourceKind(
							ActionInvocationSourceKind::ElementReleased);
						ElementType::onReleased(context);
					}
				}
			}

			if constexpr (detail::element::HasRunLogicHook<ElementType>) {
				if (invokeLogic) {
					FLOWUI_DEV_TIMING_ZONE_DEEP_IF(
						uiManager_.devTimingRecorder(), devSystems::TimingCategory::Element,
						devSystems::TimingZoneRole::Work, "flowui.element.run_logic");
					context.setActionInvocationSourceKind(
						ActionInvocationSourceKind::ElementLogic);
					ElementType::runLogic(context);
				}
			}
		}
	}

	UiManager& uiManager_;
	ElementManager& elementManager_;
	WindowId window_ = InvalidWindowId;
	FlowElementID parentId_{};
	FlowElementID elementId_{};
	ParametersType params_{};
	PointerPolicy pointerPolicy_ = defaultPointerPolicy();
	detail::manager_storage::PointerDeclaration pointerDeclaration_ =
		requires { ElementType::pointerPolicy; }
			? detail::manager_storage::PointerDeclaration::Element
			: detail::manager_storage::PointerDeclaration::Inferred;
#if FLOWUI_CONFIG_DEV_MODE
	bool captureAsDevInternal_ = detail::element::isDevInternal<ElementType>();
	std::source_location sourceLocation_{};
	bool automaticIdentity_ = false;
#endif
};

/** @} */

} // namespace FlowUi

#if FLOWUI_CONFIG_DEV_MODE
namespace FlowUi::devSystems::tooling {
template <FlowElement Element>
void DevSchemaRegistry::registerElementPreview(std::string_view set_name, bool admitted) {
	const auto found =
		std::ranges::find(element_previews_, Element::definitionId, &ElementPreview::definition);
	if (found != element_previews_.end()) {
		if (admitted && !found->admitted) {
			found->admitted = true;
			++preview_revision_;
		}
		if (!set_name.empty() && found->set_name != set_name) {
			found->set_name = set_name;
			++preview_revision_;
		}
		return;
	}
	element_previews_.emplace_back(ElementPreview{
		std::string(set_name), Element::definitionId,
		+[](UiManager& ui, uint64_t specimen, bool construct) {
			const UiManager::DevPassivePreviewScope passive(ui);
			const auto identity = FlowElementID{specimen};
			auto builder = ui.createElement(Element{}, identity);
			builder.setDevInternalCapture(true);
			if constexpr (ConstructibleFlowElement<Element>) {
				if (construct || !DrawableFlowElement<Element>) {
					builder.construct();
					ui.drawConstructed();
					return;
				}
			}
			if constexpr (DrawableFlowElement<Element>)
				builder.draw();
		},
		admitted, DrawableFlowElement<Element>, ConstructibleFlowElement<Element>});
	++preview_revision_;
}
} // namespace FlowUi::devSystems::tooling
#endif
