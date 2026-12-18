#include "FlowUi/Public/Core/BootStrap/Run.hpp"

#include <atomic>

#include "FlowUi/Private/Contracts/application/BootstrapContract.hpp"
#include "FlowUi/Private/Contracts/renderer/RendererConfigurationValidation.hpp"
#include "FlowUi/Private/Core/Runtime/AppRuntime.hpp"
#include "FlowUi/Private/Core/BootStrap/providerSelection/application/OrchestratorSelection.hpp"
#if FLOWUI_CONFIG_RENDERER_VULKAN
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
#if FLOWUI_CONFIG_BAKED_CHANGES && __has_include("FlowUi/Private/Core/BootStrap/baking/BakedChanges.hpp")
	if (use_baked)
		baked::apply_baked_memory_policy(config.memoryCapacityProfile);
#endif
#if FLOWUI_CONFIG_DEV_MODE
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
	const auto execution = ActiveExecutionManifest::validate(launch.config.execution);
	if (!execution)
		return unexpectedError(execution.error());
	const auto host =
		platform::ActivePlatformProviderService::validateOptions(launch.config.platform);
	if (!host)
		return unexpectedError(host.error());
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
#if FLOWUI_CONFIG_RENDERER_VULKAN
	const auto options = renderer::validateVulkanOptions(launch.rendererOverride->options);
	if (!options)
		return unexpectedError(options.error());
#endif

#if FLOWUI_CONFIG_DEV_MODE
	auto& name = launch.config.ui.defaultFontFamilyKey.debugName;
	if (name.empty()) {
		name = {};
	} else {
		launch.startupFontName.assign(name.begin(), name.end());
		name = {launch.startupFontName.data(), launch.startupFontName.size()};
	}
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

RunResult attach(std::unique_ptr<AppRuntime> runtime) noexcept {
	if (!runtime)
		return RunRejected{makeError(ErrorCode::AppUnavailable, ErrorSite::AppInitialize)};
	const auto bound = runtime->bindOwnerThread();
	if (!bound)
		return RunRejected{bound.error()};
	return ActiveOrchestrator::drive(std::move(runtime));
}

RunResult startOwnedLaunch(OwnedLaunch&& launch) noexcept {
	const auto observer = launch.config.errors.observer;
	auto runtime = prepare(std::move(launch));
	if (!runtime) {
		reportLaunchError(observer, runtime.error());
		return RunRejected{runtime.error()};
	}
	auto result = attach(std::move(*runtime));
	if (const auto* rejected = std::get_if<RunRejected>(&result))
		reportLaunchError(observer, rejected->error);
	return result;
}

RunResult submitRun(SelectedRunAbi, RunAdmission&& admission, const AppConfig& config,
					WindowBuild&& build, AppSetup&& setup) noexcept try {
	OwnedLaunch launch{.admission = {}, .config = config,
					   .initialBuild = std::move(build), .setup = std::move(setup),
					   .rendererOverride = {}, .startupFontBytes = {}};
	launch.admission.emplace(std::move(admission));
	return startOwnedLaunch(std::move(launch));
} catch (...) {
	const auto error = currentExceptionError(ErrorSite::AppConstruct);
	reportLaunchError(config.errors.observer, error);
	return RunRejected{error};
}

#if FLOWUI_CONFIG_RENDERER_VULKAN
RunResult
submitRunWithRendererOptions(RunAdmission&& admission, const AppConfig& config, WindowBuild&& build,
							 AppSetup&& setup,
							 renderer::RendererInitializationConfig&& initialization) noexcept try {
	OwnedLaunch launch{.admission = {},
					   .config = config,
					   .initialBuild = std::move(build),
					   .setup = std::move(setup),
					   .rendererOverride = std::make_unique<renderer::RendererInitializationConfig>(
						   std::move(initialization)),
					   .startupFontBytes = {}};
	launch.admission.emplace(std::move(admission));
	launch.config.renderer.enableValidation = launch.rendererOverride->options.enableValidation;
	launch.config.renderer.enableDebugUtils = launch.rendererOverride->options.enableDebugUtils;
	return startOwnedLaunch(std::move(launch));
} catch (...) {
	const auto error = currentExceptionError(ErrorSite::AppConstruct);
	reportLaunchError(config.errors.observer, error);
	return RunRejected{error};
}
#endif

} // namespace FlowUi::detail
