#include "FlowUi/Public/Core/application/Run.hpp"

#include <atomic>

#include "FlowUi/Private/Contracts/application/BootstrapContract.hpp"
#include "FlowUi/Private/Contracts/renderer/RendererConfigurationValidation.hpp"
#include "FlowUi/Private/Core/application/AppRuntime.hpp"
#include "FlowUi/Private/Core/providerSelection/application/OrchestratorSelection.hpp"
#if FLOWUI_RENDERER_VULKAN
#include "FlowUi/Private/Providers/renderer/vulkan/VulkanOptionValidation.hpp"
#endif

namespace FlowUi::detail {
namespace {

std::atomic_flag managedLaunchInUse{};

void resolveMemoryCapacity(AppConfig& config) {
	const bool use_baked = config.prefer_baked_capacities && baked::has_baked_memory_capacity();
	auto resolved = FlowUi::detail::resolve_memory_capacity_profile(
		config.memoryCapacityProfile, use_baked ? baked::baked_memory_capacity_settings()
											 : std::span<const MemoryCapacitySetting>{});
	if (!resolved)
		throw FlowUiException(resolved.error());
	config.memoryCapacityProfile = std::move(*resolved);
#if FLOW_UI_HAS_BAKED_CHANGES && __has_include("FlowUi/Private/Core/application/baking/BakedChanges.hpp")
	if (use_baked)
		baked::apply_baked_memory_policy(config.memoryCapacityProfile);
#endif
#if FLOW_UI_DEV_MODE
	for (const auto& setting : config.memoryCapacityProfile.settings) {
		const auto* definition = FlowUi::detail::find_initial_capacity(setting.target);
		const auto value = setting.value ? setting.value : definition->default_value;
		switch (definition->target) {
		case FlowUi::detail::InitialCapacityTarget::development_tree_flow_nodes:
			config.dev.tooling.treeCapture.flowNodeReserve = static_cast<uint32_t>(value);
			break;
		case FlowUi::detail::InitialCapacityTarget::development_tree_strings:
			config.dev.tooling.treeCapture.stringByteReserve =
				static_cast<uint32_t>(value);
			break;
		case FlowUi::detail::InitialCapacityTarget::development_tree_diagnostics:
			config.dev.tooling.treeCapture.diagnosticReserve =
				static_cast<uint32_t>(value);
			break;
		default:
			break;
		}
	}
#endif
}

} // namespace

Result<RunAdmission> reserveManagedLaunch() noexcept {
	if (managedLaunchInUse.test_and_set(std::memory_order_acquire))
		return unexpectedError(makeError(ErrorCode::ObjectAlreadyInitialized, ErrorSite::AppConstruct));
	return RunAdmission{};
}

RunAdmission::~RunAdmission() noexcept {
	if (held_)
		managedLaunchInUse.clear(std::memory_order_release);
}

Status validateManagedWindowConfig(const WindowConfig& config) noexcept {
	if (config.width <= 0 || config.height <= 0 || config.input.cursorMode > CursorMode::Disabled)
		return unexpectedError(
			makeError(ErrorCode::InvalidWindowConfiguration, ErrorSite::AppCreateWindow));
	return {};
}

Result<std::unique_ptr<AppRuntime>> prepare(OwnedLaunch&& launch) noexcept try {
	if (!launch.admission || !launch.initialBuild)
		return unexpectedError(makeError(ErrorCode::AppUnavailable, ErrorSite::AppConstruct));
	constexpr auto supported = renderer::ActiveRendererManifest::initializationModel;
	auto& model = launch.config.renderer.initializationModel;
	if (model == RendererInitializationModel::ProviderDefault)
		model = supported;
	if (model != supported)
		return unexpectedError(
			makeError(ErrorCode::RendererConfigurationInvalid, ErrorSite::AppInitialize));
	const auto rendererConfig = renderer::validateRendererConfiguration(launch.config.renderer);
	if (!rendererConfig)
		return unexpectedError(rendererConfig.error());
	const auto windowConfig = validateManagedWindowConfig(launch.config.window);
	if (!windowConfig)
		return unexpectedError(windowConfig.error());

	resolveMemoryCapacity(launch.config);
	if (!launch.rendererOverride)
		launch.rendererOverride = std::make_unique<renderer::RendererInitializationConfig>();
#if FLOWUI_RENDERER_VULKAN
	const auto options = renderer::validateVulkanOptions(launch.rendererOverride->options);
	if (!options)
		return unexpectedError(options.error());
#endif

	auto& faces = launch.config.ui.defaultFontFamily.faces;
	launch.startupFontBytes.reserve(faces.size());
	for (auto& face : faces) {
		if (face.baked_data.empty())
			continue;
		auto& bytes = launch.startupFontBytes.emplace_back(
			face.baked_data.begin(), face.baked_data.end());
		face.baked_data = bytes;
	}
	return std::make_unique<AppRuntime>(std::move(launch));
} catch (...) {
	return unexpectedError(currentExceptionError(ErrorSite::AppConstruct));
}

Status attach(std::unique_ptr<AppRuntime> runtime) noexcept {
	if (!runtime)
		return unexpectedError(makeError(ErrorCode::AppUnavailable, ErrorSite::AppInitialize));
	const auto bound = runtime->bindOwnerThread();
	if (!bound)
		return bound;
	return ActiveOrchestrator::drive(std::move(runtime));
}

Status startOwnedLaunch(OwnedLaunch&& launch) noexcept {
	auto admission = reserveManagedLaunch();
	if (!admission)
		return unexpectedError(admission.error());
	launch.admission.emplace(std::move(*admission));
	auto runtime = prepare(std::move(launch));
	if (!runtime) {
		reportLaunchError(launch.config.errors.observer, runtime.error());
		return unexpectedError(runtime.error());
	}
	return attach(std::move(*runtime));
}

Status submitRun(const AppConfig& config, WindowBuild build, AppSetup setup) noexcept try {
	OwnedLaunch launch{.admission = {}, .config = config,
					   .initialBuild = std::move(build), .setup = std::move(setup),
					   .rendererOverride = {}, .startupFontBytes = {}};
	return startOwnedLaunch(std::move(launch));
} catch (...) {
	const auto error = currentExceptionError(ErrorSite::AppConstruct);
	reportLaunchError(config.errors.observer, error);
	return unexpectedError(error);
}

#if FLOWUI_RENDERER_VULKAN
Status submitRunWithRendererOptions(const AppConfig& config, WindowBuild build, AppSetup setup,
									const renderer::RendererInitializationConfig& initialization) noexcept try {
	OwnedLaunch launch{.admission = {}, .config = config,
					   .initialBuild = std::move(build), .setup = std::move(setup),
					   .rendererOverride = std::make_unique<renderer::RendererInitializationConfig>(initialization),
					   .startupFontBytes = {}};
	return startOwnedLaunch(std::move(launch));
} catch (...) {
	const auto error = currentExceptionError(ErrorSite::AppConstruct);
	reportLaunchError(config.errors.observer, error);
	return unexpectedError(error);
}

#endif

} // namespace FlowUi::detail
