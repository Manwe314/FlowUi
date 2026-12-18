#pragma once

#include <string_view>

#include "FlowUi/Public/Core/UserInterface/elementSystem/ElementBuilder.hpp"

namespace FlowUi::FSEL {

/** @addtogroup flowui_fsel
 * @{
 */

/** @brief Choose the horizontal and vertical sizing rules for an empty layout node. */
struct SpacerParameters {
	/** Clay width and height sizing rules for the root element. */
	Clay_Sizing sizing = {
		.width = CLAY_SIZING_GROW(0),
		.height = CLAY_SIZING_GROW(0)
	};
};

/** @brief Build-only empty layout node that occupies the requested size. */
struct Spacer {
	/** @brief Per-invocation configuration copied into ElementBuilder. */
	using Parameters = SpacerParameters;
	/** @brief Frame-scoped context supplied to the element build hooks. */
	using BuildContext = ElementBuildContext<Spacer>;

	/** Stable definition identity used for registration, state and semantic parts. */
	static constexpr FlowDefinitionID definitionId = DefinitionID("FSEL.spacer");
	/** Human-readable element name used by development tools. */
	static constexpr std::string_view debugName = "FSEL Spacer";

	/**
	 * @brief Reserve the configured layout space with an empty Clay node.
	 * @param context Build data borrowed for this callback.
	 */
	static void buildElement(BuildContext& context) {
		Clay_ElementDeclaration root{};
		root.layout.sizing = context.params.sizing;
		CLAY(context.clayID(), root);
	}
};

/** @brief Pass this tag to UiManager::createElement() to build a Spacer. */
inline constexpr Spacer kSpacer{};
static_assert(validate_flow_element<Spacer>());

/** @} */

} // namespace FlowUi::FSEL
