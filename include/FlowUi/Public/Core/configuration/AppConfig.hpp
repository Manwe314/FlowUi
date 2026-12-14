#pragma once

#include "FlowUi/Public/Core/configuration/BuildConfig.hpp"
#include "FlowUi/Public/Core/configuration/DevToolsConfig.hpp"
#include "FlowUi/Public/Core/configuration/ExecutionOptions.hpp"
#include "FlowUi/Public/Core/configuration/PlatformOptions.hpp"
#include "FlowUi/Public/Core/configuration/IconManagerConfig.hpp"
#include "FlowUi/Public/Core/configuration/MemoryCapacityProfile.hpp"
#include "FlowUi/Public/Core/configuration/RendererConfig.hpp"
#include "FlowUi/Public/Core/configuration/ResourceConfig.hpp"
#include "FlowUi/Public/Core/configuration/UiConfig.hpp"
#include "FlowUi/Public/Core/configuration/WindowConfig.hpp"
#include "FlowUi/Public/Core/errorManagement/ErrorPolicy.hpp"
#if FLOW_UI_AGENTIC_WORKFLOW
#include "devSystems/devAgenticWorkflow/AgenticTypes.hpp"
#endif

namespace FlowUi {

/**
 * Startup configuration copied by run(). Change these values before app creation;
 * editing the caller's copy later does not reconfigure a running app. Secondary windows inherit
 * the app's renderer and UI defaults and supply their own native-window settings.
 */
struct AppConfig {
	/** Scheduling options owned by this launch, validated before admission to the driver. */
	[[no_unique_address]] ExecutionOptions execution{};
	/** Host target or resolver policy retained through platform shutdown. */
	[[no_unique_address]] PlatformOptions platform{};
	/** Packaged shader/font and application resource lookup policy. */
	ResourceConfig resources{};
	/**
	 * @brief Initial native-window configuration for the semantic main window.
	 *
	 * @see FlowUi::WindowConfig
	 */
	WindowConfig window{};
	/** Stop the run when the main window closes; false allows independent main retirement. */
	bool stopOnMainWindowClose = true;

	/**
	 * @brief Graphics device, presentation, and frame scheduling defaults.
	 *
	 * @see FlowUi::RendererConfig
	 */
	RendererConfig renderer{};

	/**
	 * @brief Layout, text, and UI resource defaults.
	 *
	 * @see FlowUi::UiConfig
	 */
	UiConfig ui{};

	/**
	 * @brief SVG icon rasterization and atlas cache defaults.
	 *
	 * @see FlowUi::IconManagerConfig
	 */
	IconManagerConfig iconManager{};

	/** Startup storage/container reserves and storage growth policy; may be handwritten or profiled. */
	MemoryCapacityProfile memoryCapacityProfile{};
	/** Let available baked capacities override caller hints before storage and managers are created. */
	bool prefer_baked_capacities = true;

	/** Resolution and centralized reporting choices used for the App lifetime. */
	ErrorContract errors{};

	/**
	 * @brief Developer tooling and capture defaults.
	 *
	 * @see FlowUi::DevToolsConfig
	 */
	DevToolsConfig dev{};
#if FLOW_UI_AGENTIC_WORKFLOW
	/** Explicit, dormant-by-default agentic evidence and local attachment policy. */
	devSystems::agentic::AgenticWorkflowConfig agentic_workflow{};
#endif
};

} // namespace FlowUi
