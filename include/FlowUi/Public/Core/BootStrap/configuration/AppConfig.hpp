#pragma once

#include "FlowUi/Public/Core/BootStrap/configuration/BuildConfig.hpp"
#include "FlowUi/Public/Core/BootStrap/configuration/DevToolsConfig.hpp"
#include "FlowUi/Public/Core/BootStrap/configuration/ExecutionOptions.hpp"
#include "FlowUi/Public/Core/BootStrap/configuration/PlatformOptions.hpp"
#include "FlowUi/Public/Core/BootStrap/configuration/IconManagerConfig.hpp"
#include "FlowUi/Public/Core/BootStrap/configuration/MemoryCapacityProfile.hpp"
#include "FlowUi/Public/Core/BootStrap/configuration/RendererConfig.hpp"
#include "FlowUi/Public/Core/BootStrap/configuration/ResourceConfig.hpp"
#include "FlowUi/Public/Core/BootStrap/configuration/UiConfig.hpp"
#include "FlowUi/Public/Core/BootStrap/configuration/WindowConfig.hpp"
#include "FlowUi/Public/Core/Service/errorManagement/ErrorPolicy.hpp"
#if FLOWUI_CONFIG_AGENTIC_WORKFLOW
#include "devSystems/devAgenticWorkflow/AgenticTypes.hpp"
#endif

namespace FlowUi {

/** @addtogroup flowui_config
 * @{
 */

/**
 * @brief Startup configuration copied by run().
 *
 * Set these values before launch. Later edits to the caller's copy have no effect.
 * Secondary windows inherit renderer and UI defaults and supply their own window settings.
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

	/** Resolution and centralized reporting choices used for the managed run. */
	ErrorContract errors{};

	/**
	 * @brief Developer tooling and capture defaults.
	 *
	 * @see FlowUi::DevToolsConfig
	 */
	DevToolsConfig dev{};
#if FLOWUI_CONFIG_AGENTIC_WORKFLOW
	/** Explicit, dormant-by-default agentic evidence and local attachment policy. */
	devSystems::agentic::AgenticWorkflowConfig agentic_workflow{};
#endif
};

/** @} */

} // namespace FlowUi
