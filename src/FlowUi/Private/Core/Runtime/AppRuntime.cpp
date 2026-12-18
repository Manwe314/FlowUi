#include "devSystems/devInterface/Memory/Workbench/DevMemoryHistoryViewport.hpp"
#include "devSystems/devInterface/Performance/Workbench/DevTimelineViewport.hpp"
#define FLOWUI_INTERNAL_VIEWPORT_MANAGER 1
#include "FlowUi/Private/Core/Runtime/memory/capacity/InitialMemoryCapacity.hpp"
#include "FlowUi/Private/Core/Runtime/memory/capacity/MemoryCapacityProfile.hpp"
#include "FlowUi/Private/Core/Runtime/memory/capacity/MemoryDemandPeaks.hpp"
#include "FlowUi/Public/Core/Service/AppService.hpp"
#include "FlowUi/Public/Core/Service/resources/Resources.hpp"
#if FLOWUI_CONFIG_DEV_MODE
#include "devSystems/devMonitoringAndReporting/memory/DevContainerMemory.hpp"
#endif
#include "FlowUi/Public/Core/BootStrap/configuration/BuildConfig.hpp"
#include "FlowUi/Public/Core/Service/defaults/FlowUiTheme.hpp"
#include "FlowUi/Public/Core/Service/graphics/TextureRef.hpp"
#include "FlowUi/Public/Core/BootStrap/configuration/AppConfig.hpp"
#include "FlowUi/Public/Core/Service/errorManagement/Error.hpp"
#include "FlowUi/Public/Core/Service/managers/ActionManager.hpp"
#include "FlowUi/Public/Core/Service/managers/ElementManager.hpp"
#include "FlowUi/Public/Core/Service/managers/FontManager.hpp"
#include "FlowUi/Private/Core/Service/managers/storage/ResourceKeyDiagnostics.hpp"
#include "FlowUi/Public/Core/Service/managers/ImageManager.hpp"
#include "FlowUi/Public/Core/Service/managers/ThemeManager.hpp"
#include "devSystems/devTooling/bake/DevBakedChanges.hpp"
#if FLOWUI_CONFIG_FSELI
#include "FSEL/StandardIcons.hpp"
#include "FSEL/Theme.hpp"
#endif
#if FLOWUI_CONFIG_ICON_MANAGER
#include "FlowUi/Public/Core/Service/managers/IconManager.hpp"
#include "FlowUi/Private/Core/Service/managers/icons/IconManagerAccess.hpp"
#endif
#include "FlowUi/Public/Core/UserInterface/UiManager.hpp"
#include "FlowUi/Public/Core/Service/managers/ViewPortManager.hpp"
#include "devSystems/devMonitoringAndReporting/timing/DevTimingZone.hpp"
#if FLOWUI_CONFIG_AGENTIC_WORKFLOW
#include "devSystems/devAgenticWorkflow/AgenticBuildInfo.hpp"
#include "devSystems/devAgenticWorkflow/AgenticService.hpp"
#include "devSystems/devAgenticWorkflow/frameCapture/AgenticFrameCaptureTypes.hpp"
#endif
#if FLOWUI_CONFIG_DEV_MODE
#include "devSystems/devInterface/Permanents/Backend/DevInterface.hpp"
#include "devSystems/devMonitoringAndReporting/DevMonitoringAndReporting.hpp"
#include "devSystems/devMonitoringAndReporting/errors/DevError.hpp"
#include "devSystems/devMonitoringAndReporting/memory/DevMemory.hpp"
#include "devSystems/devMonitoringAndReporting/memory/DevMemoryProbe.hpp"
#include "devSystems/devMonitoringAndReporting/memory/DevMemorySources.hpp"
#include "devSystems/devMonitoringAndReporting/reporting/DevErrorReporting.hpp"
#include "devSystems/devMonitoringAndReporting/reporting/DevMemoryReporting.hpp"
#include "devSystems/devMonitoringAndReporting/reporting/DevPerformanceCapture.hpp"
#include "devSystems/devMonitoringAndReporting/reporting/DevTimingReporting.hpp"
#include "devSystems/devMonitoringAndReporting/timing/DevGpuTiming.hpp"
#include "devSystems/devMonitoringAndReporting/timing/DevTiming.hpp"
#include "devSystems/devTooling/DevTooling.hpp"
#endif
#include "FlowUi/Private/Core/BootStrap/providerSelection/platform/PlatformProviderService.hpp"
#include "FlowUi/Private/Core/Service/managers/fonts/FontCatalogController.hpp"
#include "FlowUi/Private/Contracts/storage/StorageConfigurationValidation.hpp"
#include "FlowUi/Public/Contracts/input/Key.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <cctype>
#include <chrono>
#include <cstdio>
#include <exception>
#include <filesystem>
#include <limits>
#include <memory>
#include <mutex>
#include <new>
#include <stdexcept>
#include <string>
#include <thread>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#if FLOWUI_CONFIG_DEV_MODE
#include "FlowUi/Private/Core/Runtime/access/DevAppAccess.hpp"
#endif
#include "FlowUi/Private/Core/Runtime/AppRuntime.hpp"
#include "FlowUi/Private/Core/UserInterface/inputFields/InputFieldRenderOverrides.hpp"
#include "FlowUi/Private/Contracts/renderer/RendererConfigurationValidation.hpp"
#include "FlowUi/Private/Core/Service/managers/viewports/ViewportManagerAccess.hpp"
#include "FlowUi/Public/Core/Service/defaults/FontDefaults.hpp"
#include "FlowUi/Public/Core/Service/defaults/TextureDefaults.hpp"

namespace {

#if FLOWUI_CONFIG_DEV_MODE && FLOWUI_CONFIG_DEV_TIMING_LEVEL >= 1
constexpr auto kShutdownPrepareTiming = FlowUi::devSystems::makeTimingDescriptor(
	FlowUi::devSystems::TimingCategory::Lifecycle, FlowUi::devSystems::TimingZoneRole::Work,
	"flowui.app.shutdown_prepare");
constexpr auto kShutdownDisposeTiming = FlowUi::devSystems::makeTimingDescriptor(
	FlowUi::devSystems::TimingCategory::Lifecycle, FlowUi::devSystems::TimingZoneRole::Work,
	"flowui.app.shutdown_dispose");
#if FLOWUI_CONFIG_DEV_TIMING_LEVEL >= 2
constexpr auto kDeliverRendererReportsTiming = FlowUi::devSystems::makeTimingDescriptor(
	FlowUi::devSystems::TimingCategory::RendererCpu, FlowUi::devSystems::TimingZoneRole::Work,
	"flowui.renderer.deliver_reports", FlowUi::devSystems::TimingSourceLocation::current(),
	FlowUi::devSystems::CpuTimingLevel::Balanced);
#endif
#endif

/** A runtime callback cannot destroy the enclosing operation's borrowed implementation. */
class RuntimeOperationScope final {
public:
	explicit RuntimeOperationScope(uint32_t& depth) noexcept : depth_(depth) {
		if (depth_ == std::numeric_limits<uint32_t>::max())
			FlowUi::detail::terminateForFatalError(FlowUi::makeError(
				FlowUi::ErrorCode::FramePhaseViolation, FlowUi::ErrorSite::AppDestroyWindow));
		++depth_;
	}
	~RuntimeOperationScope() noexcept { --depth_; }
	RuntimeOperationScope(const RuntimeOperationScope&) = delete;
	RuntimeOperationScope& operator=(const RuntimeOperationScope&) = delete;

private:
	uint32_t& depth_;
};

#if FLOWUI_CONFIG_DEV_MODE
inline constexpr auto kDevFrameBegin =
	FlowUi::devSystems::makeDevErrorBreadcrumb("flowui.frame.begin");
inline constexpr auto kDevFrameComplete =
	FlowUi::devSystems::makeDevErrorBreadcrumb("flowui.frame.complete");
inline constexpr auto kDevFrameCancel =
	FlowUi::devSystems::makeDevErrorBreadcrumb("flowui.frame.cancel");
inline constexpr auto kDevStorageFrameBegin =
	FlowUi::devSystems::makeDevErrorBreadcrumb("flowui.storage.frame.begin");
inline constexpr auto kDevStorageFrameSeal =
	FlowUi::devSystems::makeDevErrorBreadcrumb("flowui.storage.frame.seal");
inline constexpr auto kDevStorageFrameCancel =
	FlowUi::devSystems::makeDevErrorBreadcrumb("flowui.storage.frame.cancel");
#endif

const char* errorEventKindName(FlowUi::ErrorEventKind kind) noexcept {
	switch (kind) {
	case FlowUi::ErrorEventKind::Resolved:
		return "resolved";
	case FlowUi::ErrorEventKind::Reported:
		return "reported";
	case FlowUi::ErrorEventKind::Fatal:
		return "fatal";
	case FlowUi::ErrorEventKind::BackendDiagnostic:
		return "backend";
	}
	return "unknown";
}

const char* errorResolutionName(FlowUi::ErrorResolution resolution) noexcept {
	switch (resolution) {
	case FlowUi::ErrorResolution::None:
		return "None";
	case FlowUi::ErrorResolution::Rejected:
		return "Rejected";
	case FlowUi::ErrorResolution::Ignored:
		return "Ignored";
	case FlowUi::ErrorResolution::Retried:
		return "Retried";
	case FlowUi::ErrorResolution::UsedFallback:
		return "UsedFallback";
	case FlowUi::ErrorResolution::Skipped:
		return "Skipped";
	case FlowUi::ErrorResolution::GrewCapacity:
		return "GrewCapacity";
	case FlowUi::ErrorResolution::EvictedAndRetried:
		return "EvictedAndRetried";
	case FlowUi::ErrorResolution::CanceledOperation:
		return "CanceledOperation";
	case FlowUi::ErrorResolution::CanceledFrame:
		return "CanceledFrame";
	case FlowUi::ErrorResolution::RecreatedWindow:
		return "RecreatedWindow";
	case FlowUi::ErrorResolution::ClosedWindow:
		return "ClosedWindow";
	case FlowUi::ErrorResolution::RecreatedApp:
		return "RecreatedApp";
	case FlowUi::ErrorResolution::Propagated:
		return "Propagated";
	case FlowUi::ErrorResolution::Halted:
		return "Halted";
	case FlowUi::ErrorResolution::Terminated:
		return "Terminated";
	}
	return "Unknown";
}

template <typename... Args>
void appendErrorFormat(char* buffer, std::size_t capacity, std::size_t& used, const char* format,
					   Args... args) noexcept {
	if (used >= capacity - 1u)
		return;
	const int written = std::snprintf(buffer + used, capacity - used, format, args...);
	if (written <= 0)
		return;
	used = std::min<std::size_t>(used + static_cast<std::size_t>(written), capacity - 1u);
}

void writeDefaultErrorEvent(std::FILE* output, const FlowUi::ErrorEventView& event) noexcept {
	if (!output)
		return;

	char buffer[1024]{};
	const std::string_view site = FlowUi::errorSiteName(event.error.site);
	std::size_t used = 0u;
	if (event.kind == FlowUi::ErrorEventKind::BackendDiagnostic) {
		const int messageLength =
			static_cast<int>(std::min<std::size_t>(event.nativeMessage.size(), 768u));
		appendErrorFormat(buffer, sizeof(buffer), used, "[FlowUi][backend] %.*s",
						  static_cast<int>(site.size()), site.data());
		if (event.error.nativeCode != 0u) {
			appendErrorFormat(buffer, sizeof(buffer), used, " native=%u", event.error.nativeCode);
		}
		if (event.nativeCategory != 0u) {
			appendErrorFormat(buffer, sizeof(buffer), used, " category=0x%x", event.nativeCategory);
		}
		if (messageLength > 0) {
			appendErrorFormat(buffer, sizeof(buffer), used, ": %.*s", messageLength,
							  event.nativeMessage.data());
		}
	} else {
		const std::string_view code = FlowUi::errorName(event.error.code);
		const int messageLength =
			static_cast<int>(std::min<std::size_t>(event.nativeMessage.size(), 512u));
		appendErrorFormat(buffer, sizeof(buffer), used, "[FlowUi][%s] %.*s @ %.*s",
						  errorEventKindName(event.kind), static_cast<int>(code.size()),
						  code.data(), static_cast<int>(site.size()), site.data());
		if (event.error.subject != 0u) {
			appendErrorFormat(buffer, sizeof(buffer), used, " subject=0x%llx",
							  static_cast<unsigned long long>(event.error.subject));
		}
		if (event.error.auxiliary != 0u) {
			appendErrorFormat(buffer, sizeof(buffer), used, " auxiliary=0x%llx",
							  static_cast<unsigned long long>(event.error.auxiliary));
		}
		if (event.error.nativeCode != 0u) {
			appendErrorFormat(buffer, sizeof(buffer), used, " native=%u", event.error.nativeCode);
		}
		if (event.resolution != FlowUi::ErrorResolution::None) {
			appendErrorFormat(buffer, sizeof(buffer), used, " resolution=%s",
							  errorResolutionName(event.resolution));
		}
		if (messageLength > 0) {
			appendErrorFormat(buffer, sizeof(buffer), used, ": %.*s", messageLength,
							  event.nativeMessage.data());
		}
	}
	if (used < sizeof(buffer) - 1u)
		buffer[used++] = '\n';
	if (used > 0u)
		(void)std::fwrite(buffer, 1u, used, output);
	if (event.kind == FlowUi::ErrorEventKind::Fatal) {
		(void)std::fflush(output);
	}
}

thread_local bool reportingErrorEvent = false;


std::string toLowerAscii(std::string value) {
	for (char& c : value) {
		c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
	}
	return value;
}

bool isArfontPath(const std::filesystem::path& path) {
	return !path.empty() && toLowerAscii(path.extension().string()) == ".arfont";
}

} // namespace

namespace FlowUi::detail::app_runtime {

AppErrorObserver::AppErrorObserver(FlowUi::ErrorObserverConfig config
#if FLOWUI_CONFIG_DEV_MODE
								   ,
								   FlowUi::devSystems::DevErrorMonitoring* devErrors
#endif
								   ) noexcept
	: config_(config)
#if FLOWUI_CONFIG_DEV_MODE
	  ,
	  devErrors_(devErrors)
#endif
{
	active_.store(this, std::memory_order_release);
}

AppErrorObserver::~AppErrorObserver() {
	const AppErrorObserver* expected = this;
	(void)active_.compare_exchange_strong(expected, nullptr, std::memory_order_acq_rel);
}

void routeConfiguredError(const FlowUi::ErrorObserverConfig& config,
						  const FlowUi::ErrorEventView& event) noexcept {
	switch (config.mode) {
	case FlowUi::ErrorReportingMode::SinkAndDefault:
		writeDefaultErrorEvent(config.output, event);
		config.sink.notify(event);
		break;
	case FlowUi::ErrorReportingMode::SinkOrDefault:
		if (config.sink)
			config.sink.notify(event);
		else
			writeDefaultErrorEvent(config.output, event);
		break;
	case FlowUi::ErrorReportingMode::SinkOnly:
		config.sink.notify(event);
		break;
	case FlowUi::ErrorReportingMode::DefaultOnly:
		writeDefaultErrorEvent(config.output, event);
		break;
	}
}

void AppErrorObserver::report(const FlowUi::ErrorEventView& event) const noexcept {
	routeConfiguredError(config_, event);
}

#if FLOWUI_CONFIG_DEV_MODE
void AppErrorObserver::observeForDev(
	const FlowUi::ErrorEventView& event,
	const FlowUi::devSystems::DevErrorSourceDescriptor& source,
									 uint64_t occurrence) const noexcept {
	if (devErrors_)
		devErrors_->recordProductionEvent(occurrence, event, source);
}
#endif

const AppErrorObserver* AppErrorObserver::active() noexcept {
	return active_.load(std::memory_order_acquire);
}

std::atomic<const AppErrorObserver*> AppErrorObserver::active_{nullptr};

} // namespace FlowUi::detail::app_runtime

namespace FlowUi {

namespace {
/** @brief Stop all windows only when the renderer confirms domain loss.
 * Preserve the first shared failure. A callback exception alone cannot establish loss. */
template <typename Application>
void observeRendererFailure(Application& application, FlowUiError error) noexcept {
	if (application.rendererService.runtimeSnapshot().state !=
		detail::renderer::RendererDomainState::Lost)
		return;
	if (!application.sharedGraphicsFailure)
		application.sharedGraphicsFailure = error;
	for (auto& windowEntry : application.windows)
		application.stopWindowRendering(*windowEntry.second);
}
template <typename Application>
void requireRendererSuccess(Application& application, Status status) {
	if (!status) {
		observeRendererFailure(application, status.error());
		throw FlowUiException(status.error());
	}
}
template <typename Application, typename Value>
[[nodiscard]] Value requireRendererValue(Application& application, Result<Value> result) {
	if (!result) {
		observeRendererFailure(application, result.error());
		throw FlowUiException(result.error());
	}
	return std::move(*result);
}
} // namespace

#if FLOWUI_CONFIG_DEV_MODE
/** Shared lifetime guard for immutable replay publications that can outlive a source window. */
struct DevReplayStorageContext {
	std::mutex mutex{};
	storage::ActiveStorageSystem* storage = nullptr;
#if FLOWUI_CONFIG_DEV_MEMORY_LEVEL >= 2
	std::atomic<uint64_t> publicationBackingBytes{0};
#endif
};

class DevReplayRetainedResources final : public detail::render::RetainedPacketResources {
public:
	explicit DevReplayRetainedResources(std::shared_ptr<DevReplayStorageContext> context)
		: context_(std::move(context)) {}
	~DevReplayRetainedResources() override {
#if FLOWUI_CONFIG_DEV_MEMORY_LEVEL >= 2
		context_->publicationBackingBytes.fetch_sub(backingBytes_, std::memory_order_relaxed);
#endif
		const std::lock_guard lock(context_->mutex);
		if (!context_->storage)
			return;
		for (const TextureHandle texture : textures) {
			try {
				context_->storage->releaseAnonymousTexture(texture);
			} catch (...) {
				std::fputs("FlowUi retained preview resource release failed\n", stderr);
			}
		}
	}
	std::vector<TextureHandle> textures{};
#if FLOWUI_CONFIG_DEV_MEMORY_LEVEL >= 2
	/** Account backing until the last reader releases this publication. */
	void accountPublication(const detail::render::RetainedRenderPacket& packet) noexcept {
		backingBytes_ = sizeof(*this) + sizeof(packet) + textures.capacity() * sizeof(TextureHandle) +
			packet.primitives.capacity() * sizeof(detail::render::RenderPrimitive) +
			packet.clipIntervals.capacity() * sizeof(detail::render::ClipInterval) +
			packet.resources.capacity() * sizeof(detail::render::PacketResource);
		context_->publicationBackingBytes.fetch_add(backingBytes_, std::memory_order_relaxed);
	}
#endif

private:
	std::shared_ptr<DevReplayStorageContext> context_;
#if FLOWUI_CONFIG_DEV_MEMORY_LEVEL >= 2
	uint64_t backingBytes_ = 0;
#endif
};
#endif
using detail::app_runtime::requireSuccess;
using detail::app_runtime::requireValue;

namespace detail {

void reportLaunchError(const ErrorObserverConfig& config, FlowUiError error) noexcept {
	if (reportingErrorEvent)
		return;
	struct ReportingScope {
		ReportingScope() noexcept { reportingErrorEvent = true; }
		~ReportingScope() { reportingErrorEvent = false; }
	} reporting;
	app_runtime::routeConfiguredError(config, {.error = error, .kind = ErrorEventKind::Reported});
}

#if FLOWUI_CONFIG_DEV_MODE
void reportErrorEvent(const ErrorEventView& event, const char* file, const char* function,
					  std::uint32_t line, std::uint32_t column, std::uint64_t occurrence) noexcept {
#else
void reportErrorEvent(const ErrorEventView& event) noexcept {
#endif
	const auto* observer = ::FlowUi::detail::app_runtime::AppErrorObserver::active();
#if FLOWUI_CONFIG_DEV_MODE
	if (observer) {
		observer->observeForDev(event,
								devSystems::makeDevErrorSource("flowui.production.error", file,
															   function, line, column),
			occurrence);
	} else if (occurrence != 0u) {
		devSystems::recordGlobalDevResourceOutcome(
			occurrence, event,
			devSystems::makeDevErrorSource("flowui.production.error", file, function, line,
										   column));
	}
#endif
	if (reportingErrorEvent) {
		writeDefaultErrorEvent(stderr, event);
		return;
	}

	struct ReportingGuard {
		ReportingGuard() noexcept { reportingErrorEvent = true; }
		~ReportingGuard() { reportingErrorEvent = false; }
	} guard;

	if (observer) {
		observer->report(event);
	} else {
		writeDefaultErrorEvent(stderr, event);
	}
}

} // namespace detail

WindowConfig mergeWindowConfig(const WindowConfig& base, const WindowConfigOverrides& overrides) {
	WindowConfig result = base;
	if (overrides.width)
		result.width = *overrides.width;
	if (overrides.height)
		result.height = *overrides.height;
	if (overrides.title)
		result.title = *overrides.title;
	if (overrides.resizable)
		result.resizable = *overrides.resizable;
	if (overrides.decorated)
		result.decorated = *overrides.decorated;
	if (overrides.maximized)
		result.maximized = *overrides.maximized;
	if (overrides.fullscreen)
		result.fullscreen = *overrides.fullscreen;
	if (overrides.highDPI)
		result.highDPI = *overrides.highDPI;
	if (overrides.input)
		result.input = *overrides.input;
	return result;
}

AppWindowConfig makeWindowConfig(const AppConfig& config, const WindowConfig& native) {
	AppWindowConfig result{
		.native = native,
		.renderer = config.renderer,
		.ui = config.ui,
	};
	requireSuccess(detail::renderer::validateRendererConfiguration(result.renderer));
	return result;
}

AppWindowConfig makeMainWindowConfig(const AppConfig& config) {
	return makeWindowConfig(config, config.window);
}

storage::StorageConfig makeStorageConfig(const AppConfig& config) {
	storage::StorageConfig result{};
	result.framesInFlight = config.renderer.framesInFlight;
	result.expectedWindows = std::max(2u, result.expectedWindows);
	result.initialInstanceBytesPerFrame = 1024ull * 1024ull;
	result.expectedBindingsPerWindow = kUiTextureDescriptorCapacity;
	(void)storage::applyMemoryCapacityProfile(result, config.memoryCapacityProfile);
	result.allowTransientGrowth =
		result.allowRuntimeGrowth &&
		config.errors.policy.transientCapacity == StorageCapacityPolicy::GrowWithinBudget;
	result.allowPersistentGrowth =
		result.allowRuntimeGrowth &&
		config.errors.policy.persistentCapacity == StorageCapacityPolicy::GrowWithinBudget;
	return result;
}

storage::WindowStorageDesc makeWindowStorageDesc(storage::ActiveStorageSystem& storageSystem,
												 const storage::StorageConfig& storageConfig,
												 const AppWindowConfig& config) {
	return storage::WindowStorageDesc{
		.framesInFlight = config.renderer.framesInFlight,
		.workerCount = storageConfig.expectedWorkerCount,
		.initialTextureBindings = config.uiTextureDescriptorCapacity,
		.maxTextureBindings = config.uiTextureDescriptorCapacity,
		.transientBytesPerFrame = storageConfig.transientBytesPerFramePerWindow,
		.transientBytesPerWorker = storageConfig.transientBytesPerWorker,
		.debugName = storageSystem.intern(config.native.title),
	};
}

AppConfig makeUiManagerConfig(const AppConfig& appDefaults, const AppWindowConfig& window) {
	AppConfig result = appDefaults;
	result.window = window.native;
	result.renderer = window.renderer;
	result.ui = window.ui;
	return result;
}

#if FLOWUI_CONFIG_DEV_MODE

[[nodiscard]] detail::InputFieldFrameOverrides captureDevUiReplayPacket(
	const DevUiReplayRequest& request, const Clay_RenderCommandArray& source,
	const detail::InputFieldFrameOverrides& sourceOverrides, DevUiReplayPacket& packet) {
	if (packet.captureSerial == std::numeric_limits<uint64_t>::max())
		throw FlowUiException(
			makeError(ErrorCode::IdentitySpaceExhausted, ErrorSite::ViewportPublish));
	packet.clearCommands();
	packet.sourceRootBounds = request.sourceRootBounds;
	packet.requestKey = request.key;
	++packet.captureSerial;
	if (request.commandIds.empty() || source.length <= 0 || !source.internalArray)
		return {};

	if (request.rootCommandId != 0u) {
		for (int32_t commandIndex = 0; commandIndex < source.length; ++commandIndex) {
			const Clay_RenderCommand& command = source.internalArray[commandIndex];
			if (command.id == request.rootCommandId &&
				(command.commandType == CLAY_RENDER_COMMAND_TYPE_RECTANGLE ||
				 command.commandType == CLAY_RENDER_COMMAND_TYPE_BORDER ||
				 command.commandType == CLAY_RENDER_COMMAND_TYPE_TEXT ||
				 command.commandType == CLAY_RENDER_COMMAND_TYPE_IMAGE)) {
				packet.sourceRootBounds = command.boundingBox;
				break;
			}
		}
	}

	const std::unordered_set<uint32_t> requestedIds(request.commandIds.begin(),
													request.commandIds.end());
	std::vector<uint8_t> selected(static_cast<size_t>(source.length), 0u);
	std::vector<int32_t> clipStack{};
	clipStack.reserve(8u);
	for (int32_t commandIndex = 0; commandIndex < source.length; ++commandIndex) {
		const Clay_RenderCommand& command = source.internalArray[commandIndex];
		if (command.commandType == CLAY_RENDER_COMMAND_TYPE_SCISSOR_START) {
			clipStack.push_back(commandIndex);
			continue;
		}
		if (command.commandType == CLAY_RENDER_COMMAND_TYPE_SCISSOR_END) {
			if (!clipStack.empty()) {
				const int32_t startIndex = clipStack.back();
				clipStack.pop_back();
				if (selected[static_cast<size_t>(startIndex)] != 0u) {
					selected[static_cast<size_t>(commandIndex)] = 1u;
				}
			}
			continue;
		}
		const bool drawable = command.commandType == CLAY_RENDER_COMMAND_TYPE_RECTANGLE ||
							  command.commandType == CLAY_RENDER_COMMAND_TYPE_BORDER ||
							  command.commandType == CLAY_RENDER_COMMAND_TYPE_TEXT ||
							  command.commandType == CLAY_RENDER_COMMAND_TYPE_IMAGE;
		if (!drawable || !requestedIds.contains(command.id))
			continue;
		selected[static_cast<size_t>(commandIndex)] = 1u;
		for (const int32_t clipIndex : clipStack) {
			selected[static_cast<size_t>(clipIndex)] = 1u;
		}
	}

	size_t selectedCount = 0u;
	for (const uint8_t isSelected : selected)
		selectedCount += isSelected != 0u ? 1u : 0u;
	packet.commands.reserve(selectedCount);
	std::vector<int32_t> replayIndices(static_cast<size_t>(source.length) + 1);
	for (int32_t commandIndex = 0; commandIndex < source.length; ++commandIndex) {
		replayIndices[commandIndex] = static_cast<int32_t>(packet.commands.size());
		if (selected[commandIndex] != 0u) {
			packet.commands.push_back(source.internalArray[commandIndex]);
		}
	}
	replayIndices.back() = static_cast<int32_t>(packet.commands.size());
	detail::InputFieldFrameOverrides overrides{};
	overrides.rects.reserve(sourceOverrides.rects.size());
	for (const auto& sourceRect : sourceOverrides.rects) {
		if (!requestedIds.contains(sourceRect.replayElementId) ||
			sourceRect.insertBeforeCommandIndex < 0 ||
			sourceRect.insertBeforeCommandIndex > source.length)
			continue;
		auto& rect = overrides.rects.emplace_back(sourceRect);
		rect.insertBeforeCommandIndex = replayIndices[rect.insertBeforeCommandIndex];
	}
	const auto remapTextOverrides = [&](const auto& sourceValues, auto& replayValues) {
		replayValues.reserve(sourceValues.size());
		for (const auto& sourceValue : sourceValues) {
			if (sourceValue.commandIndex < 0 || sourceValue.commandIndex >= source.length ||
				selected[sourceValue.commandIndex] == 0u)
				continue;
			auto& value = replayValues.emplace_back(sourceValue);
			value.commandIndex = replayIndices[value.commandIndex];
		}
	};
	remapTextOverrides(sourceOverrides.textColorOverrides, overrides.textColorOverrides);
	remapTextOverrides(sourceOverrides.textLayoutOverrides, overrides.textLayoutOverrides);
	packet.textByCommand.resize(packet.commands.size());
	packet.textureByCommand.resize(packet.commands.size());
	for (size_t commandIndex = 0u; commandIndex < packet.commands.size(); ++commandIndex) {
		Clay_RenderCommand& command = packet.commands[commandIndex];
		if (command.commandType == CLAY_RENDER_COMMAND_TYPE_TEXT) {
			const Clay_StringSlice text = command.renderData.text.stringContents;
			if (text.chars && text.length > 0) {
				packet.textByCommand[commandIndex].assign(text.chars,
														  static_cast<size_t>(text.length));
			}
		} else if (command.commandType == CLAY_RENDER_COMMAND_TYPE_IMAGE &&
				   command.renderData.image.imageData) {
			packet.textureByCommand[commandIndex] =
				*static_cast<const TextureRef*>(command.renderData.image.imageData);
		}
	}

	packet.rebindPayloads();
	return overrides;
}

[[nodiscard]] Status
freezeDevUiReplayPacket(AppWindow& window, DevUiReplayPacket& packet,
						const detail::InputFieldFrameOverrides& overrides,
						const std::shared_ptr<DevReplayStorageContext>& context) noexcept try {
	auto snapshot = std::make_shared<detail::render::RetainedRenderPacket>();
	auto retained = std::make_unique<DevReplayRetainedResources>(context);
	const auto capacity =
		requireValue(detail::render::measureUiPacketCapacity(packet.commandArray, overrides));
	snapshot->primitives.resize(capacity.primitives);
	snapshot->clipIntervals.resize(capacity.clipIntervals);
	snapshot->resources.resize(capacity.resources);
	std::vector<detail::render::RenderRect> scissorStack(capacity.scissorDepth);
	std::vector<uint32_t> canonicalIndices(capacity.canonicalBuckets);
	const float configuredDpi = std::max(1.0f, window.config.ui.dpi);
	float pointsToPixelsScale = std::max(0.0f, window.config.ui.fontScale) * configuredDpi / 72.0f;
	if (pointsToPixelsScale <= 0.0f)
		pointsToPixelsScale = configuredDpi / 72.0f;
	{
		const auto compiled = requireValue(detail::render::compileUiPacket(
			packet.commandArray, overrides, &window.fontFrameView, window.uiTextLayoutService,
			PixelExtent{65535u, 65535u}, pointsToPixelsScale, 1.0f, 1.0f,
			{snapshot->primitives, snapshot->clipIntervals, snapshot->resources, scissorStack,
			 canonicalIndices},
			window.storageFrame.epoch, window.fontFrameView.publicationRevision,
			window.storageFrame.domainIdentity, window.id));
		snapshot->packet = compiled.packet.view();
	}
	snapshot->primitives.resize(snapshot->packet.primitives.size());
	snapshot->clipIntervals.resize(snapshot->packet.clipIntervals.size());
	snapshot->resources.resize(snapshot->packet.resources.size());
	retained->textures.reserve(snapshot->resources.size());
	std::vector<detail::render::PacketResource> sourceDeclarations(snapshot->resources.size());
	detail::render::CheckedPacketResources captureSources(
		{.domainIdentity = snapshot->packet.domainIdentity,
		 .window = snapshot->packet.window,
		 .frameEpoch = snapshot->packet.frameEpoch,
		 .publicationRevision = snapshot->packet.publicationRevision,
		 .extent = snapshot->packet.targetExtent},
		sourceDeclarations, canonicalIndices);
	for (auto& resource : snapshot->resources) {
		if (!resource.texture)
			continue;
		const uint32_t sourceIndex = requireValue(captureSources.internResource(resource));
		if (sourceIndex < retained->textures.size()) {
			resource.texture = retained->textures[sourceIndex];
			continue;
		}
		// A separate preview window can consume the replay before queued uploads complete.
		const auto source = requireValue(window.storageSystem->nativeTextureSource(resource.texture));
		if (source.state != storage::ResourceState::Ready || source.pendingTransfers != 0u)
			return unexpectedError(makeError(ErrorCode::FrameNotReady, ErrorSite::ViewportPublish));
		const TextureHandle frozen =
			requireValue(window.storageSystem->snapshotTexture(resource.texture));
		retained->textures.emplace_back(frozen);
		resource.texture = frozen;
	}
	requireSuccess(captureSources.seal());
	requireSuccess(snapshot->finalize(canonicalIndices));
#if FLOWUI_CONFIG_DEV_MEMORY_LEVEL >= 2
	retained->accountPublication(*snapshot);
#endif
	snapshot->retainedResources = std::move(retained);
	packet.publication = std::move(snapshot);
	return {};
} catch (...) {
	return unexpectedError(detail::currentExceptionError(ErrorSite::ViewportPublish));
}

#endif

#if FLOWUI_CONFIG_DEV_MODE
class TimingContextExitGuard {
public:
	explicit TimingContextExitGuard(devSystems::DevTimingRecorder& recorder) noexcept
		: recorder_(&recorder) {}
	~TimingContextExitGuard() { recorder_->clearFrameContext(); }

	TimingContextExitGuard(const TimingContextExitGuard&) = delete;
	TimingContextExitGuard& operator=(const TimingContextExitGuard&) = delete;

private:
	devSystems::DevTimingRecorder* recorder_;
};
#endif

class WindowFrameExitGuard {
public:
	WindowFrameExitGuard(detail::renderer::ActiveRendererService& rendererService,
						 AppWindow& window, WindowId& activeWindow
#if FLOWUI_CONFIG_DEV_MODE
						 ,
						 devSystems::DevTimingRecorder& timingRecorder,
						 devSystems::DevErrorRecorder& errorRecorder
#endif
#if FLOWUI_CONFIG_AGENTIC_WORKFLOW
						 ,
						 devSystems::agentic::AgenticWorkflowService* agentic_service,
						 FlowUi::detail::renderer::ActiveRendererService* captureRenderer
#endif
						 ) noexcept
		: renderer_(&rendererService), window_(&window), activeWindow_(&activeWindow)
#if FLOWUI_CONFIG_DEV_MODE
		  ,
		  timingRecorder_(&timingRecorder), errorRecorder_(&errorRecorder),
		  uncaughtExceptions_(std::uncaught_exceptions())
#endif
#if FLOWUI_CONFIG_AGENTIC_WORKFLOW
		  ,
		  agentic_service_(agentic_service), captureRenderer_(captureRenderer)
#endif
	{
	}

#if FLOWUI_CONFIG_DEV_MODE
	void setTimingResult(devSystems::TimingRecordFlag result) noexcept { timingResult_ = result; }
#endif
	void acquiredNativeImage() noexcept { nativeImageAcquired_ = true; }
	void canceledUnsubmittedAcquisition() noexcept { acquisitionCancellationProven_ = true; }

	~WindowFrameExitGuard() {
		if (nativeImageAcquired_ && !acquisitionCancellationProven_ &&
			std::uncaught_exceptions() > drawUncaughtExceptions_ &&
			window_->phase != AppWindow::Phase::Closing)
			window_->phase = AppWindow::Phase::Stopped;
#if FLOWUI_CONFIG_AGENTIC_WORKFLOW
		if (agentic_service_ && window_->agentic_frame.key.window_frame) {
			if (captureRenderer_ && !window_->agentic_frame.submitted)
				captureRenderer_->cancelReadback(window_->id, window_->agentic_frame.frame_slot);
			window_->agentic_frame.end_ns = devSystems::agentic::monotonic_nanoseconds();
			window_->agentic_frame.cpu_duration_ns =
				window_->agentic_frame.end_ns - window_->agentic_frame.begin_ns;
			window_->agentic_frame.canceled = !window_->agentic_frame.presented;
			agentic_service_->observe_frame(std::move(window_->agentic_frame));
			window_->agentic_frame = {};
		}
#endif
		bool ownershipReturned = true;
		if (window_->storageFrame &&
			!renderer_->frameWorkEscaped(window_->graphics, window_->storageFrame)) {
			if (window_->preparedUi.readLease()) {
				const auto returned = renderer_->cancelPrepared(std::move(window_->preparedUi));
				ownershipReturned = bool(returned);
				if (!returned)
					detail::reportErrorEvent(
						{.error = returned.error(), .kind = ErrorEventKind::Reported});
			}
			if (ownershipReturned) {
				const auto returned = renderer_->cancelFrame(
					window_->graphics, window_->storageFrame, window_->viewPorts);
				ownershipReturned = bool(returned);
				if (!returned)
					detail::reportErrorEvent(
						{.error = returned.error(), .kind = ErrorEventKind::Reported});
			}
		}
		if (ownershipReturned) {
#if FLOWUI_CONFIG_DEV_MODE
			if (window_->devReplayCandidatePending) {
				window_->devReplayCandidate.clearCommands();
				window_->devReplayCandidatePending = false;
			}
#endif
			window_->preparedUi = {};
			window_->storageReadLease = {};
			window_->storageFrame = {};
		} else {
			window_->phase = AppWindow::Phase::Stopped;
		}
		if (window_->phase != AppWindow::Phase::Closing && window_->phase != AppWindow::Phase::Stopped)
			window_->phase = AppWindow::Phase::Idle;
		if (ownershipReturned && *activeWindow_ == window_->id)
			*activeWindow_ = InvalidWindowId;
#if FLOWUI_CONFIG_DEV_MODE
		const devSystems::TimingRecordFlag finalTimingResult =
			std::uncaught_exceptions() > uncaughtExceptions_
				? devSystems::TimingRecordFlag::Exception
				: timingResult_;
		window_->preparedGapTiming.end(finalTimingResult);
		window_->userBuildTiming.end(finalTimingResult);
		window_->frameTotalTiming.end(finalTimingResult);
		window_->timingFrame = {};
		window_->timingAppTick = 0u;
		timingRecorder_->clearFrameContext();
		const bool completed = finalTimingResult == devSystems::TimingRecordFlag::Completed;
		devSystems::recordGlobalDevBreadcrumb(completed ? kDevFrameComplete : kDevFrameCancel,
											  window_->id, window_->frameNumber);
		errorRecorder_->clearFrameContext();
#endif
	}

private:
	bool nativeImageAcquired_ = false;
	bool acquisitionCancellationProven_ = false;
	int drawUncaughtExceptions_ = std::uncaught_exceptions();
	detail::renderer::ActiveRendererService* renderer_;
#if FLOWUI_CONFIG_AGENTIC_WORKFLOW
	devSystems::agentic::AgenticWorkflowService* agentic_service_ = nullptr;
	FlowUi::detail::renderer::ActiveRendererService* captureRenderer_ = nullptr;
#endif
	AppWindow* window_;
	WindowId* activeWindow_;
#if FLOWUI_CONFIG_DEV_MODE
	devSystems::DevTimingRecorder* timingRecorder_ = nullptr;
	devSystems::DevErrorRecorder* errorRecorder_ = nullptr;
	devSystems::TimingRecordFlag timingResult_ = devSystems::TimingRecordFlag::Canceled;
	int uncaughtExceptions_ = 0;
#endif
};

detail::AppRuntime::RuntimeState::RuntimeState(AppConfig& initialConfig)
#if FLOWUI_CONFIG_DEV_MODE
	: devMonitoring(initialConfig.dev.monitoring), devTooling(initialConfig.dev.tooling),
	  platformErrorAttachment(devMonitoring.errors().attachCurrentThread("flowui.platform")),
	  errorObserver(initialConfig.errors.observer, &devMonitoring.errors()),
	  platformTimingAttachment(devMonitoring.timing().attachCurrentThread("flowui.platform")),
	  config(initialConfig) {
	devMonitoring.memoryReporting().set_capacity_baseline(initialConfig.memoryCapacityProfile);
}
#else
	: errorObserver(initialConfig.errors.observer), config(initialConfig) {}
#endif

#if FLOWUI_CONFIG_DEV_MODE
devSystems::DevTimingRecorder& detail::AppRuntime::RuntimeState::timingRecorder() noexcept {
	return platformTimingAttachment.recorder();
}
#endif

#if FLOWUI_CONFIG_DEV_MODE
devSystems::DevErrorRecorder& detail::AppRuntime::RuntimeState::errorRecorder() noexcept {
	return platformErrorAttachment.recorder();
}
#endif

#if FLOWUI_CONFIG_DEV_MODE
#if FLOWUI_CONFIG_DEV_MEMORY_LEVEL >= 2
void detail::AppRuntime::RuntimeState::sample_app_memory(const void* owner,
								  devSystems::MemoryProbeContext& context) noexcept {
	const auto& app = *static_cast<const RuntimeState*>(owner);
	app.rendererService.appendDomainMemorySamples(context.sink);
	app.inputService.appendDevMemorySamples(context.sink);
	app.imageManager.appendDevMemorySamples(context.sink);
	devSystems::DevContainerMemoryAccumulator appMemory{};
	appMemory.addNodeContainer(app.windows);
	appMemory.add(app.windowRequests);
	appMemory.add(app.dispatch_order);
	appMemory.add(app.pending_window_operations);
#if FLOWUI_CONFIG_DEV_ERROR_LEVEL >= 2
	devSystems::DevContainerMemoryAccumulator diagnosticsMemory{};
	diagnosticsMemory.add(app.rendererEventEvidence);
	devSystems::appendManagerSample(context.sink, devSystems::memory_sources::kRendererEventEvidence.id,
									diagnosticsMemory);
#endif
	appMemory.liveBytes += sizeof(RuntimeState);
	appMemory.capacityBytes += sizeof(RuntimeState);
	const auto sampleWindowOwner = [&](const AppWindow& window) noexcept {
		appMemory.liveBytes += sizeof(window);
		appMemory.capacityBytes += sizeof(window);
		const auto& title = window.config.native.title;
		// The inline string buffer is already included in the allocated window object.
		const auto bytes = reinterpret_cast<std::uintptr_t>(title.data());
		const auto object = reinterpret_cast<std::uintptr_t>(&title);
		if (bytes < object || bytes - object >= sizeof(title))
			appMemory.add(title);
	};
	[&]<typename Platform>(const Platform& platform) {
		if constexpr (requires { platform.appendDevDomainMemorySamples(context.sink); })
			platform.appendDevDomainMemorySamples(context.sink);
		const auto sampleWindow = [&](const AppWindow& window) {
			sampleWindowOwner(window);
			if constexpr (requires {
				platform.appendDevWindowMemorySamples(window.platformState, context.sink, window.id);
			})
				platform.appendDevWindowMemorySamples(window.platformState, context.sink, window.id);
		};
		for (const auto& entry : app.windows)
			sampleWindow(*entry.second);
		if (app.pendingWindow)
			sampleWindow(*app.pendingWindow);
	}(app.platformService);
	devSystems::appendManagerSample(context.sink, devSystems::memory_sources::kAppRuntime.id,
									appMemory);
	if (app.replayStorageContext) {
		(void)context.sink.append(devSystems::MemoryValueSample{
			.source = devSystems::memory_sources::kReplayPublications.id,
			.backingAllocatedBytes =
				app.replayStorageContext->publicationBackingBytes.load(std::memory_order_relaxed),
			.value_fields = uint16_t(devSystems::MemoryValueField::Backing),
		});
	}
	devSystems::append_capacity_demand(context.sink,
									   FlowUi::detail::InitialCapacityTarget::app_windows,
									   app.windows, app.capacity_demand);
	devSystems::append_capacity_demand(context.sink,
									   FlowUi::detail::InitialCapacityTarget::app_managed,
									   app.windowRequests, app.capacity_demand);
	devSystems::append_capacity_demand(context.sink,
									   FlowUi::detail::InitialCapacityTarget::app_dispatch,
									   app.dispatch_order, app.capacity_demand);
}
#endif
#endif

#if FLOWUI_CONFIG_DEV_MODE
#if FLOWUI_CONFIG_DEV_MEMORY_LEVEL >= 2
void detail::AppRuntime::RuntimeState::sampleElementMemory(const void* owner,
									devSystems::MemoryProbeContext& context) noexcept {
	static_cast<const ElementManager*>(owner)->appendDevMemorySamples(context.sink);
}
#endif
#endif

#if FLOWUI_CONFIG_DEV_MODE
#if FLOWUI_CONFIG_DEV_MEMORY_LEVEL >= 2
void detail::AppRuntime::RuntimeState::sampleFontMemory(const void* owner,
								 devSystems::MemoryProbeContext& context) noexcept {
	static_cast<const FontManager*>(owner)->appendDevMemorySamples(context.sink);
}
#endif
#endif

#if FLOWUI_CONFIG_DEV_MODE
#if FLOWUI_CONFIG_DEV_MEMORY_LEVEL >= 2
#if FLOWUI_CONFIG_ICON_MANAGER
void detail::AppRuntime::RuntimeState::sampleIconMemory(const void* owner,
								 devSystems::MemoryProbeContext& context) noexcept {
	static_cast<const IconManager*>(owner)->appendDevMemorySamples(context.sink);
}
#endif
#endif
#endif

#if FLOWUI_CONFIG_DEV_MODE
#if FLOWUI_CONFIG_DEV_MEMORY_LEVEL >= 2
void detail::AppRuntime::RuntimeState::sampleActionMemory(const void* owner,
								   devSystems::MemoryProbeContext& context) noexcept {
	static_cast<const ActionManager*>(owner)->appendDevMemorySamples(context.sink);
}
#endif
#endif

#if FLOWUI_CONFIG_DEV_MODE
#if FLOWUI_CONFIG_DEV_MEMORY_LEVEL >= 2
void detail::AppRuntime::RuntimeState::sampleThemeMemory(const void* owner,
								  devSystems::MemoryProbeContext& context) noexcept {
	static_cast<const ThemeManager*>(owner)->appendDevMemorySamples(context.sink);
}
#endif
#endif

#if FLOWUI_CONFIG_DEV_MODE
#if FLOWUI_CONFIG_DEV_MEMORY_LEVEL >= 2
void detail::AppRuntime::RuntimeState::sampleDevToolingMemory(const void* owner,
									   devSystems::MemoryProbeContext& context) noexcept {
	static_cast<const devSystems::DevTooling*>(owner)->appendDevMemorySamples(context.sink);
}
#endif
#endif

#if FLOWUI_CONFIG_DEV_MODE
#if FLOWUI_CONFIG_DEV_MEMORY_LEVEL >= 2
void detail::AppRuntime::RuntimeState::sampleWindowMemory(const void* owner,
								   devSystems::MemoryProbeContext& context) noexcept {
	const auto& window = *static_cast<const AppWindow*>(owner);
	window.inputState.appendDevMemorySamples(context.sink, window.id);
	window.ui.appendDevMemorySamples(context.sink);
	devSystems::DevEncoderMemorySampleSink rendererSink(context.sink);
	window.viewPorts.appendDevMemorySamples(rendererSink);
	window.rendererService->appendWindowMemorySamples(window.graphics, rendererSink,
													  &window.preparedUi);
	rendererSink.flush();
	devSystems::DevContainerMemoryAccumulator compilerMemory{};
	compilerMemory.liveBytes = window.uiTextLayoutService.retainedLayoutBytes();
	compilerMemory.capacityBytes = window.uiTextLayoutService.cache_backing_bytes();
	compilerMemory.objectCount = window.uiTextLayoutService.cacheEntryCount();
	compilerMemory.capacityCount = window.uiTextLayoutService.cache_entry_capacity();
	devSystems::appendManagerSample(context.sink, devSystems::memory_sources::kRenderCompiler.id,
									compilerMemory, window.id);

	devSystems::DevContainerMemoryAccumulator inspectionMemory{};
	inspectionMemory.add(window.devReplayRequest.commandIds);
	for (const auto* packet : {&window.devReplayPacket, &window.devReplayCandidate}) {
		inspectionMemory.add(packet->commands);
		inspectionMemory.add(packet->textByCommand);
		inspectionMemory.add(packet->textureByCommand);
		for (const auto& text : packet->textByCommand) {
			const auto bytes = reinterpret_cast<std::uintptr_t>(text.data());
			const auto object = reinterpret_cast<std::uintptr_t>(&text);
			if (bytes < object || bytes - object >= sizeof(text))
				inspectionMemory.add(text);
		}
	}
	inspectionMemory.add(window.devOverlay.primitives);
	inspectionMemory.add(window.devOverlay.compiledPrimitives);
	inspectionMemory.add(window.devOverlay.clipIntervals);
	inspectionMemory.add(window.devOverlay.resources);
	inspectionMemory.add(window.devOverlay.canonicalIndices);
	for (const auto& primitive : window.devOverlay.primitives)
		inspectionMemory.add(primitive.textLabel);
	devSystems::appendManagerSample(context.sink, devSystems::memory_sources::kWindowInspection.id,
									inspectionMemory, window.id);
	(void)context.sink.append(devSystems::MemoryValueSample{
		.source = devSystems::memory_sources::kRenderCompilerResources.id,
		.window = window.id,
		.logicalLiveBytes = window.packetResourceCount * sizeof(detail::render::PacketResource),
		.backingAllocatedBytes =
			window.packetResourceCapacity * sizeof(detail::render::PacketResource),
		.objectCount = window.packetResourceCount,
		.capacityCount = window.packetResourceCapacity,
		.flags = devSystems::MemorySampleFlag::TuningAggregate,
		.value_fields = uint16_t(devSystems::MemoryValueField::LogicalLive) |
						uint16_t(devSystems::MemoryValueField::Backing) |
						uint16_t(devSystems::MemoryValueField::Objects) |
						uint16_t(devSystems::MemoryValueField::Capacity)});
	(void)context.sink.append(devSystems::MemoryValueSample{
		.source = devSystems::memory_sources::kRenderCompilerResourceIndex.id,
		.window = window.id,
		.logicalLiveBytes = window.packetResourceBuckets * sizeof(uint32_t),
		.backingAllocatedBytes = window.packetResourceBuckets * sizeof(uint32_t),
		.objectCount = window.packetResourceBuckets,
		.capacityCount = window.packetResourceBuckets,
		.flags = devSystems::MemorySampleFlag::TuningAggregate,
		.value_fields = uint16_t(devSystems::MemoryValueField::LogicalLive) |
						uint16_t(devSystems::MemoryValueField::Backing) |
						uint16_t(devSystems::MemoryValueField::Objects) |
						uint16_t(devSystems::MemoryValueField::Capacity)});
	(void)context.sink.append(devSystems::MemoryValueSample{
		.source =
			detail::initial_capacity_definitions[static_cast<size_t>(
													 detail::InitialCapacityTarget::ui_text_cache)]
				.id(),
		.window = window.id,
		.objectCount = window.uiTextLayoutService.consume_entry_demand(),
		.capacityCount = window.uiTextLayoutService.cache_entry_capacity(),
		.flags = devSystems::MemorySampleFlag::TuningAggregate,
		.value_fields = uint16_t(devSystems::MemoryValueField::Objects) |
						uint16_t(devSystems::MemoryValueField::Capacity)});
}
#endif
#endif

#if FLOWUI_CONFIG_DEV_MODE
#if FLOWUI_CONFIG_DEV_MEMORY_LEVEL >= 2
#if FLOWUI_CONFIG_AGENTIC_WORKFLOW
void detail::AppRuntime::RuntimeState::sample_agentic_memory(const void* owner,
									  devSystems::MemoryProbeContext& context) noexcept {
	const auto& application = *static_cast<const RuntimeState*>(owner);
	const auto cpu_bytes =
		application.agentic_service ? application.agentic_service->owned_memory_bytes() : 0;
	context.sink.append(devSystems::MemoryValueSample{
		.source = devSystems::memory_sources::kAgenticCpu.id,
		.backingAllocatedBytes = cpu_bytes,
		.flags = devSystems::MemorySampleFlag::Estimate,
		.value_fields = static_cast<uint16_t>(devSystems::MemoryValueField::Backing)});
	context.sink.append(devSystems::MemoryValueSample{
		.source = devSystems::memory_sources::kAgenticReadback.id,
		.backingAllocatedBytes = application.rendererService.readbackSnapshot().pendingBytes,
			.flags = devSystems::MemorySampleFlag::OverlapsProcessResident |
					 devSystems::MemorySampleFlag::TuningAggregate,
		.value_fields = static_cast<uint16_t>(devSystems::MemoryValueField::Backing)});
}
#endif
#endif
#endif

#if FLOWUI_CONFIG_DEV_MODE
#if FLOWUI_CONFIG_DEV_MEMORY_LEVEL >= 2
namespace {
void registerMemoryProbe(devSystems::DevMemory& memory,
						 const devSystems::RegisteredMemoryProbe& probe) noexcept try {
	if (!memory.registerProbe(probe)) {
		detail::reportErrorEvent({
			.error = makeError(ErrorCode::ResourceCreationFailed, ErrorSite::AppInitialize),
			.kind = ErrorEventKind::Reported});
	}
} catch (...) {
	detail::reportErrorEvent({.error = detail::currentExceptionError(ErrorSite::AppInitialize),
							  .kind = ErrorEventKind::Reported});
}
} // namespace

void detail::AppRuntime::RuntimeState::registerAppMemoryProbes() {
	auto& memory = devMonitoring.memory();
#if FLOWUI_CONFIG_AGENTIC_WORKFLOW
	if (!memory.registerSource(devSystems::memory_sources::kAgenticCpu) ||
		!memory.registerSource(devSystems::memory_sources::kAgenticReadback) ||
		!memory.registerProbe(
			{devSystems::memory_sources::kAgenticCpu.id, this, &sample_agentic_memory}))
		detail::reportErrorEvent(ErrorEventView{
			.error = makeError(ErrorCode::AgenticBudgetExhausted, ErrorSite::AgenticConfigure),
			.kind = ErrorEventKind::Reported});
#endif
	registerMemoryProbe(memory,
		{FlowUi::detail::initial_capacity_definitions
			 [static_cast<size_t>(FlowUi::detail::InitialCapacityTarget::app_windows)]
				 .id(),
		 this, &sample_app_memory});
	registerMemoryProbe(memory,
		{devSystems::memory_sources::kElements.id, &elementManager, &sampleElementMemory});
	registerMemoryProbe(memory, {devSystems::memory_sources::kFonts.id, &fonts, &sampleFontMemory});
#if FLOWUI_CONFIG_ICON_MANAGER
	registerMemoryProbe(memory, {devSystems::memory_sources::kIcons.id, &icons, &sampleIconMemory});
#endif
	registerMemoryProbe(memory,
		{devSystems::memory_sources::kActions.id, &actionManager, &sampleActionMemory});
	registerMemoryProbe(memory,
		{devSystems::memory_sources::kThemes.id, &themeManager, &sampleThemeMemory});
	registerMemoryProbe(memory,
		{devSystems::memory_sources::kDevTooling.id, &devTooling, &sampleDevToolingMemory});
}
#endif
#endif

#if FLOWUI_CONFIG_DEV_MODE
#if FLOWUI_CONFIG_DEV_MEMORY_LEVEL >= 2
void detail::AppRuntime::RuntimeState::registerWindowMemoryProbe(AppWindow& window) {
	registerMemoryProbe(devMonitoring.memory(),
		{devSystems::memory_sources::kUiLayout.id, &window, &sampleWindowMemory});
}
#endif
#endif

#if FLOWUI_CONFIG_DEV_MODE
#if FLOWUI_CONFIG_DEV_MEMORY_LEVEL >= 2
void detail::AppRuntime::RuntimeState::unregisterWindowMemoryProbe(AppWindow& window) noexcept {
	devMonitoring.memory().unregisterProbe(devSystems::memory_sources::kUiLayout.id, &window);
}
#endif
#endif

#if FLOWUI_CONFIG_DEV_MODE
#if FLOWUI_CONFIG_DEV_MEMORY_LEVEL >= 2
void detail::AppRuntime::RuntimeState::unregisterAppMemoryProbes() noexcept {
	auto& memory = devMonitoring.memory();
#if FLOWUI_CONFIG_AGENTIC_WORKFLOW
	memory.unregisterProbe(devSystems::memory_sources::kAgenticCpu.id, this);
#endif
	memory.unregisterProbe(devSystems::memory_sources::kElements.id, &elementManager);
	memory.unregisterProbe(devSystems::memory_sources::kFonts.id, &fonts);
#if FLOWUI_CONFIG_ICON_MANAGER
	memory.unregisterProbe(devSystems::memory_sources::kIcons.id, &icons);
#endif
	memory.unregisterProbe(devSystems::memory_sources::kActions.id, &actionManager);
	memory.unregisterProbe(devSystems::memory_sources::kThemes.id, &themeManager);
	memory.unregisterProbe(devSystems::memory_sources::kDevTooling.id, &devTooling);
	memory.unregisterProbe(
		FlowUi::detail::initial_capacity_definitions
			[static_cast<size_t>(FlowUi::detail::InitialCapacityTarget::app_windows)].id(),
		this);
}
#endif
#endif

AppWindow& detail::AppRuntime::RuntimeState::requireWindow(WindowId id) {
	const auto found = windows.find(id);
	if (id == InvalidWindowId || found == windows.end() || !found->second) {
		throw FlowUiException(
			makeError(ErrorCode::InvalidWindowId, ErrorSite::AppAccessWindow, id));
	}
	if (found->second->phase == AppWindow::Phase::Initializing ||
		found->second->phase == AppWindow::Phase::Stopped ||
		found->second->phase == AppWindow::Phase::Closing)
		throw FlowUiException(makeError(ErrorCode::FrameNotReady, ErrorSite::AppAccessWindow, id));
	return *found->second;
}

const AppWindow& detail::AppRuntime::RuntimeState::requireWindow(WindowId id) const {
	const auto found = windows.find(id);
	if (id == InvalidWindowId || found == windows.end() || !found->second) {
		throw FlowUiException(
			makeError(ErrorCode::InvalidWindowId, ErrorSite::AppAccessWindow, id));
	}
	if (found->second->phase == AppWindow::Phase::Initializing ||
		found->second->phase == AppWindow::Phase::Stopped ||
		found->second->phase == AppWindow::Phase::Closing)
		throw FlowUiException(makeError(ErrorCode::FrameNotReady, ErrorSite::AppAccessWindow, id));
	return *found->second;
}

AppWindow& detail::AppRuntime::RuntimeState::mainWindow() {
	return requireWindow(mainWindowId);
}

const AppWindow& detail::AppRuntime::RuntimeState::mainWindow() const {
	return requireWindow(mainWindowId);
}

void detail::AppRuntime::RuntimeState::initializeDefaultFont() {
	const auto defaultFontFamilyKey =
		detail::managerStorage::retainResourceKey(config.ui.defaultFontFamilyKey);
	bool defaultFontLoaded = false;
	{
		auto default_family = config.ui.defaultFontFamily;
		for (auto& face : default_family.faces) {
			// Only the startup sentinel requests the private font. An explicit
			// "fonts/Inter.arfont" is resolved by FontManager like other application files.
			if (face.baked_data.empty() &&
				(face.path == "assets/fonts/Inter.arfont" || face.path.empty())) {
				const auto path = locate_resource("fonts/Inter.arfont", config.resources);
				face.path = path ? *path : std::filesystem::path{};
			}
		}
		auto created = fonts.createFamily(defaultFontFamilyKey, default_family);
		if (created) {
			const FontManager::FontId defaultFontId = detail::requireApiValue(fonts.resolveFont(*created));
			defaultFontLoaded = fonts.getFontById(defaultFontId) != nullptr;
		}
	}
	if (!defaultFontLoaded && fonts.getFontById(0) == nullptr &&
		config.errors.policy.defaultFont == DefaultFontFailurePolicy::FailAppImmediately) {
		throw FlowUiException(
			makeError(ErrorCode::DefaultFontUnavailable, ErrorSite::FontManagerInitialize));
	}

	if (!defaultFontLoaded && fonts.getFontById(0) == nullptr) {
		const ResourceKey fallbackFamilyName = defaultFontFamilyKey;
		if (detail::requireApiValue(fonts.getFamilyId(fallbackFamilyName)) ==
			std::numeric_limits<FontManager::FontFamilyId>::max()) {
			FontFamilyCreateInfo fallbackFamily{};
			fallbackFamily.faces.clear();
			(void)fonts.createFamily(fallbackFamilyName, fallbackFamily);
		}

		if (const auto packagedFont = locate_resource("fonts/Inter.arfont", config.resources)) {
			FontFaceCreateInfo fallbackFace{};
			fallbackFace.path = *packagedFont;
			fallbackFace.pixelSize = config.ui.defaultFontFamily.faces.empty()
										 ? 18.0f
										 : config.ui.defaultFontFamily.faces.front().pixelSize;
			defaultFontLoaded = fonts.addFamilyFace(fallbackFamilyName, fallbackFace).has_value();
		}
		if (!defaultFontLoaded) {
			const auto emergencyFace = detail::requireApiValue(defaults::missing_font());
			defaultFontLoaded = fonts.addFamilyFace(fallbackFamilyName, emergencyFace).has_value();
		}
		if (defaultFontLoaded) {
			detail::reportErrorEvent(ErrorEventView{
				.error = makeError(ErrorCode::DefaultFontUnavailable,
								   ErrorSite::FontManagerInitialize),
				.kind = ErrorEventKind::Resolved,
				.resolution = ErrorResolution::UsedFallback,
			});
		}
	}

	if (!defaultFontLoaded && fonts.getFontById(0) == nullptr) {
		if (config.errors.policy.defaultFont == DefaultFontFailurePolicy::TryFallbackThenFailApp) {
			throw FlowUiException(
				makeError(ErrorCode::DefaultFontUnavailable, ErrorSite::FontManagerInitialize));
		}
		detail::reportErrorEvent(ErrorEventView{
			.error = makeError(ErrorCode::DefaultFontUnavailable, ErrorSite::FontManagerInitialize),
			.kind = ErrorEventKind::Resolved,
			.resolution = ErrorResolution::Skipped,
		});
	}
}

auto detail::AppRuntime::RuntimeState::initializePlatform(AppRuntime& runtime)
	-> app_runtime::Step<app_runtime::platformMayDefer> {
	constexpr bool deferred = app_runtime::platformMayDefer;
	auto& stage = runtime.startupStage_;
	if (!deferred || stage == StartupStage::Cold) {
#if FLOWUI_CONFIG_DEV_MODE
		FLOWUI_DEV_TIMING_ZONE(timingRecorder(), devSystems::TimingCategory::Lifecycle,
							   devSystems::TimingZoneRole::Work, "flowui.app.init");
#if FLOWUI_CONFIG_DEV_TIMING_LEVEL >= 1
		timingRecorder().prepareDescriptor(kShutdownPrepareTiming);
		timingRecorder().prepareDescriptor(kShutdownDisposeTiming);
#if FLOWUI_CONFIG_DEV_TIMING_LEVEL >= 2
		timingRecorder().prepareDescriptor(kDeliverRendererReportsTiming);
#endif
#endif
#endif
		windows.emplace(MainWindowId, std::make_unique<AppWindow>(
										  MainWindowId, makeMainWindowConfig(config), config));
		if constexpr (deferred)
			stage = StartupStage::Platform;
	}
	if (!deferred || stage == StartupStage::Platform) {
		const auto initialized =
			platformService.initialize(platform::PlatformConfig{config.platform});
		if (!initialized)
			throw FlowUiException(initialized.error());
		if (isPending(initialized) || runtime.stopRequested_)
			return app_runtime::step<deferred>(RuntimeStep::Pending);
		requireSuccess(inputService.initialize());
		if (runtime.stopRequested_)
			return app_runtime::step<deferred>(RuntimeStep::Pending);
		previousInputTickTimestamp = std::chrono::steady_clock::now();
		if constexpr (deferred)
			stage = StartupStage::MainTarget;
	}
	if (app_runtime::pendingOperation(
			[&] { return initializeWindowPlatform(*windows.at(MainWindowId)); }))
		return app_runtime::step<deferred>(RuntimeStep::Pending);
	return app_runtime::step<deferred>(RuntimeStep::Ready);
}

void detail::AppRuntime::RuntimeState::validateTarget(const AppWindow& window) const {
	requireSuccess(platformService.validatePresentationTarget(
		platformService.presentationTarget(window.platformState)));
	const auto host = platformService.hostTargetSnapshot(window.platformState);
	if (host.identity.window != window.id || host.identity != window.observedTarget)
		throw FlowUiException(makeError(ErrorCode::RendererGenerationStale,
										ErrorSite::WindowSurfaceCreate, window.id));
}

detail::renderer::DomainInitializationState detail::AppRuntime::RuntimeState::initializeRenderer(
	const renderer::RendererInitializationConfig& initialization) {
	auto& window = *windows.at(MainWindowId);
	requireRendererSuccess(*this, rendererService.configureOptions(initialization.options));

#if FLOWUI_CONFIG_DEV_MODE
	rendererService.configureDiagnostics(
#if FLOWUI_CONFIG_DEV_TIMING_LEVEL >= 1
		devMonitoring.timing().config().gpuTimingEnabled,
#else
		false,
#endif
#if FLOWUI_CONFIG_DEV_MEMORY_LEVEL >= 1
		devMonitoring.memory().config().level >= devSystems::MemoryMonitoringLevel::StorageSummary &&
			devMonitoring.memory().config().gpuMemory
#else
		false
#endif
	);
#endif
	window.flags.set_flag(AppWindow::Flag::graphics_started);
	return requireRendererValue(
		*this, rendererService.initializeDomain(platformBridge, platformService,
					platformService.presentationTarget(window.platformState), window.graphics, config));
}

void detail::AppRuntime::RuntimeState::initializeStorageAndManagers(AppService& owner,
																	AppWindow& main) {
#if FLOWUI_CONFIG_AGENTIC_WORKFLOW
	auto agentic_configuration = config.agentic_workflow;
	const auto agentic_device_properties = rendererService.hardwareSnapshot();
	agentic_configuration.provenance.set("flowui_source_digest",
										 devSystems::agentic::build_info::source_digest);
	agentic_configuration.provenance.set("knowledge_pack_digest",
										 devSystems::agentic::build_info::knowledge_digest);
	agentic_configuration.provenance.set("flowui_working_tree_dirty",
										 devSystems::agentic::build_info::working_tree_dirty);
	agentic_configuration.provenance.set(
		"hardware",
		devSystems::agentic::Json::make_object(
			{{"device_name", agentic_device_properties.deviceName.data()},
			 {"vendor_id", devSystems::agentic::Json::number(agentic_device_properties.vendorId)},
			 {"device_id", devSystems::agentic::Json::number(agentic_device_properties.deviceId)},
			 {"driver_version",
			  devSystems::agentic::Json::number(agentic_device_properties.driverVersion)}}));
	agentic_configuration.provenance.set("build_profile",
										 devSystems::agentic::Json::make_object(
											 {{"compiler", FLOWUI_AGENTIC_COMPILER},
											  {"configuration", FLOWUI_AGENTIC_BUILD_TYPE},
											  {"flags", FLOWUI_AGENTIC_BUILD_FLAGS},
											  {"flowui_version", FLOWUI_AGENTIC_LIBRARY_VERSION},
											  {"flowui_revision", FLOWUI_AGENTIC_LIBRARY_REVISION},
											  {"validation", config.renderer.enableValidation}}));
	agentic_configuration.provenance.set(
		"window_configuration",
		devSystems::agentic::Json::make_object(
			{{"width", devSystems::agentic::Json::number(config.window.width)},
			 {"height", devSystems::agentic::Json::number(config.window.height)},
			 {"present_mode", devSystems::agentic::Json::number(
								  static_cast<uint64_t>(config.renderer.presentMode))},
			 {"frame_slots", devSystems::agentic::Json::number(config.renderer.framesInFlight)},
			 {"layout_dpi", devSystems::agentic::Json(static_cast<double>(config.ui.dpi))},
			 {"font_scale", devSystems::agentic::Json(static_cast<double>(config.ui.fontScale))}}));
	agentic_service = std::make_unique<devSystems::agentic::AgenticWorkflowService>(
		devSystems::agentic::AgenticDependencies{&owner, &devMonitoring, &devTooling, &themeManager,
												 &devInterface, &config.resources,
												 &timingRecorder()});
	const auto agentic_configured = agentic_service->configure(agentic_configuration);
	if (!agentic_configured)
		throw FlowUiException(agentic_configured.error());
	const auto agentic_resources = rendererService.configureReadback(
		detail::requireApiValue(agentic_service->visual_capture_enabled()));
	if (!agentic_resources)
		throw FlowUiException(agentic_resources.error());
#endif
#if FLOWUI_CONFIG_DEV_MODE
	requireRendererSuccess(*this,
						   rendererService.initializeDiagnostics(devMonitoring, timingRecorder()));
#endif

	storageSystem = std::make_unique<storage::ActiveStorageSystem>(rendererService.resourceOps());
	owner.runtime_.bindNotifier(*storageSystem);
	const auto attachedStorage = rendererService.attachStorage(*storageSystem);
	if (!attachedStorage) {
		// Construction has not initialized storage or admitted native interests. A rejected
		// transactional attachment must not later require a permit for a different registry.
		if (!rendererService.runtimeSnapshot().storageAttached)
			storageSystem.reset();
		requireRendererSuccess(*this, attachedStorage);
	}
	if (owner.runtime_.stopRequested_)
		return;
	storageConfig = makeStorageConfig(config);
#if FLOWUI_CONFIG_DEV_MODE && FLOWUI_CONFIG_DEV_MEMORY_LEVEL >= 2
	storageConfig.memory_demand_control = devMonitoring.memory().demand_control();
	capacity_demand.bind(storageConfig.memory_demand_control);
#endif
#if FLOWUI_CONFIG_DEV_MODE && FLOWUI_CONFIG_DEV_MEMORY_LEVEL >= 3
	storageConfig.devMemoryObserver = {
		.state = &devMonitoring.memory().recorder(),
		.accepts = [](const void* state, uint32_t minimumLevel) noexcept {
			return static_cast<const devSystems::DevMemoryRecorder*>(state)->accepts(
				static_cast<devSystems::MemoryMonitoringLevel>(minimumLevel));
		},
		.record = [](void* state, const devSystems::MemoryOperationRecord& event) noexcept {
			(void)static_cast<devSystems::DevMemoryRecorder*>(state)->tryRecord(event);
		},
	};
#endif
	const auto storageConfigurationStatus =
		storage::validateStorageConfiguration<storage::ActiveStorageSystem>(storageConfig);
	if (!storageConfigurationStatus)
		throw FlowUiException(storageConfigurationStatus.error());
	storageSystem->initialize(storageConfig);
	if (owner.runtime_.stopRequested_)
		return;
#if FLOWUI_CONFIG_DEV_MODE
	replayStorageContext = std::make_shared<DevReplayStorageContext>();
	replayStorageContext->storage = storageSystem.get();
#endif
	storageBinding.bind(*storageSystem);
	pending_window_operations.reserve(16u);
	detail::reserve_initial_capacity(
		windows,
		storageSystem->initial_memory_capacity(FlowUi::detail::InitialCapacityTarget::app_windows));
	detail::reserve_initial_capacity(
		windowRequests,
		storageSystem->initial_memory_capacity(FlowUi::detail::InitialCapacityTarget::app_managed));
	detail::reserve_initial_capacity(dispatch_order,
									 storageSystem->initial_memory_capacity(
										 FlowUi::detail::InitialCapacityTarget::app_dispatch));
#if FLOWUI_CONFIG_DEV_MODE && FLOWUI_CONFIG_DEV_MEMORY_LEVEL >= 1
	devMonitoring.memory().setStorageSystem(&storageBinding);
#endif
#if FLOWUI_CONFIG_DEV_MODE && FLOWUI_CONFIG_DEV_MEMORY_LEVEL >= 2
	fonts.setDevMemoryRecorder(&devMonitoring.memory().recorder());
	imageManager.setDevMemoryRecorder(&devMonitoring.memory().recorder());
#if FLOWUI_CONFIG_ICON_MANAGER
	icons.setDevMemoryRecorder(&devMonitoring.memory().recorder());
#endif
#endif
	themeManager.init(storageBinding);
#if FLOWUI_CONFIG_DEV_MODE
	themeManager.setDevSchemaRegistry(&devTooling.schemas());
#endif
	const auto default_theme_status =
		themeManager.registerTheme<FlowUiTheme>("default", FlowUiTheme::dark(), true);
	if (!default_theme_status)
		throw FlowUiException(default_theme_status.error());
#if FLOWUI_CONFIG_FSELI
	const auto standard_theme_status =
		themeManager.registerTheme<FSEL::FSELTheme>("default", FSEL::FSELTheme{}, true);
	if (!standard_theme_status)
		throw FlowUiException(standard_theme_status.error());
#endif
	actionManager.init(storageBinding);
	elementManager.init(owner, storageBinding);
#if FLOWUI_CONFIG_DEV_MODE
	elementManager.setDevTimingRecorder(&timingRecorder());
	elementManager.setDevSchemaRegistry(&devTooling.schemas());
#endif
	main.storageSystem = storageSystem.get();
	main.rendererService = &rendererService;
	storageSystem->registerWindow(
		main.id, makeWindowStorageDesc(*storageSystem, storageConfig, main.config));
	main.flags.set_flag(AppWindow::Flag::storage_registered, true);
	if (owner.runtime_.stopRequested_)
		return;
	elementManager.registerWindow(main.id);
	main.ui.initStorage(storageBinding, main.id, makeUiManagerConfig(config, main.config));
#if FLOWUI_CONFIG_DEV_MODE
	main.ui.setDevTimingRecorder(&timingRecorder());
	main.ui.setDevSchemaRegistry(&devTooling.schemas());
	main.ui.setDevOverrideEngine(&devTooling.overrides());
#endif
	main.ui.setThemeManager(&themeManager);
	main.ui.setImageManager(&imageManager);
	main.ui.setViewportManager(&main.viewPorts);
#if FLOWUI_CONFIG_ICON_MANAGER
	main.ui.setIconManager(&icons);
#endif
	actionManager.attachTo(main.ui);
	elementManager.attachTo(main.ui);
	const auto window_shortcut_status = install_default_window_shortcuts(main);
	if (!window_shortcut_status)
		throw FlowUiException(window_shortcut_status.error());
}

void detail::AppRuntime::RuntimeState::initializeUiResources(AppWindow& main) {
	const auto* applicationRoot = resourceLayout.application ? &*resourceLayout.application : nullptr;
	lifecycle_flags.set_flag(LifecycleFlag::fonts_initialized, true);
	fonts.init(storageBinding, config.ui.fontAtlasSize, applicationRoot);
#if FLOWUI_CONFIG_ICON_MANAGER
	lifecycle_flags.set_flag(LifecycleFlag::icons_initialized, true);
	icons.init(storageBinding, config.iconManager, config.errors.policy.iconGeneration,
			   config.errors.policy.descriptorCapacity, applicationRoot);
#if FLOWUI_CONFIG_FSELI
	FSEL::standard_icons::registerStandardIcons(icons);
#endif
#endif
#if FLOWUI_CONFIG_DEV_MODE
	devTooling.catalogues().bindManagers(&storageBinding, &themeManager, &actionManager, &fonts,
#if FLOWUI_CONFIG_ICON_MANAGER
										 &icons,
#else
										 nullptr,
#endif
										 &imageManager, &devTooling.schemas());
	devTooling.catalogues().setDevTimingRecorder(&timingRecorder());
#endif
#if FLOWUI_CONFIG_DEV_MODE && FLOWUI_CONFIG_DEV_MEMORY_LEVEL >= 2
	registerAppMemoryProbes();
	registerWindowMemoryProbe(main);
#endif
	fonts.controller_->captureStartupUploads([this] { initializeDefaultFont(); });
}

namespace {

/** @brief Distinguish a successful pending step from renderer failure.
 * Observe any device loss before propagating the original error to managed dispatch. */
template <class State, class Value>
[[nodiscard]] bool rendererPending(State& state, Result<Value> result) {
	if (!result) {
		observeRendererFailure(state, result.error());
		throw FlowUiException(result.error());
	}
	return detail::isPending(result);
}

template <class State, class Controller>
[[nodiscard]] bool startupUploadsPending(State& state, Controller& controller) {
	using Renderer = std::remove_cvref_t<decltype(state.rendererService)>;
	if constexpr (Renderer::Manifest::usesStartupUploadTickets) {
		// Transfer progress submits queued uploads and observes a bounded batch of completions.
		const auto transfers =
			requireRendererValue(state, state.rendererService.progressTransfers({}));
		state.pendingMaintenance |= transfers.remaining;
		state.collectRendererReports();
		const auto fonts = requireValue(controller.checkStartupUploads());
#if FLOWUI_CONFIG_ICON_MANAGER
		const auto icons = requireValue(detail::icon::IconManagerAccess::checkStartupUpload(state.icons));
		if (icons == detail::RuntimeStep::Pending)
			return true;
#endif
		return fonts == detail::RuntimeStep::Pending;
	} else {
		requireRendererSuccess(state, state.rendererService.drainTransfers());
		state.collectRendererReports();
		return false;
	}
}

} // namespace

auto detail::AppRuntime::RuntimeState::initializeManagers(AppRuntime& runtime)
	-> app_runtime::Step<app_runtime::managersMayDefer> {
	constexpr bool deferred = app_runtime::managersMayDefer;
	auto& stage = runtime.startupStage_;
	auto* mainPointer = windows.at(MainWindowId).get();
	if constexpr (deferred)
		validateTarget(*mainPointer);
	if (!deferred || stage == StartupStage::Managers) {
		initializeStorageAndManagers(runtime.service_, *mainPointer);
		if constexpr (deferred)
			stage = StartupStage::SharedResources;
	}
	if (!deferred || stage == StartupStage::SharedResources) {
		if (runtime.stopRequested_ ||
			rendererPending(*this, rendererService.initializeSharedResources()) ||
			runtime.stopRequested_)
			return app_runtime::step<deferred>(RuntimeStep::Pending);
		mainPointer->observedHost = platformService.hostTargetSnapshot(mainPointer->platformState);
		mainPointer->observedFramebufferExtent = mainPointer->observedHost.drawableExtent;
		if constexpr (deferred)
			stage = StartupStage::Graphics;
	}
	if (!deferred || stage == StartupStage::Graphics) {
		if (runtime.stopRequested_)
			return app_runtime::step<deferred>(RuntimeStep::Pending);
		if constexpr (app_runtime::Manifest::mayDeferWindowCreation)
			mainPointer->flags.set_flag(AppWindow::Flag::partial_graphics);
		if (rendererPending(*this,
							rendererService.createWindow(
								mainPointer->graphics, mainPointer->id, mainPointer->config.native,
								mainPointer->config.renderer, mainPointer->config.ui,
								config.resources, mainPointer->observedFramebufferExtent,
								storageConfig.initialInstanceBytesPerFrame,
								mainPointer->config.uiTextureDescriptorCapacity,
								config.errors.policy.transientCapacity ==
									StorageCapacityPolicy::GrowWithinBudget)))
			return app_runtime::step<deferred>(RuntimeStep::Pending);
		mainPointer->flags.clear_flag(AppWindow::Flag::partial_graphics);
		if (runtime.stopRequested_)
			return app_runtime::step<deferred>(RuntimeStep::Pending);
#if FLOWUI_CONFIG_DEV_MODE
		devMonitoring.timingReporting().noteFramesInFlight(
			mainPointer->config.renderer.framesInFlight);
#endif

#if FLOWUI_CONFIG_DEV_MODE && FLOWUI_CONFIG_DEV_MEMORY_LEVEL >= 2
		mainPointer->uiTextLayoutService.bind_memory_demand(storageSystem->memory_demand_control());
#endif
		mainPointer->uiTextLayoutService.reserve_initial_entries(
			storageSystem->initial_memory_capacity(
				FlowUi::detail::InitialCapacityTarget::ui_text_cache));
		lifecycle_flags.set_flag(LifecycleFlag::images_initialized, true);
		imageManager.init(storageBinding, config.errors.policy.missingImage,
						  resourceLayout.application ? &*resourceLayout.application : nullptr);
		if constexpr (deferred)
			stage = StartupStage::Viewports;
	}
	if (!deferred || stage == StartupStage::Viewports) {
		if (runtime.stopRequested_)
			return app_runtime::step<deferred>(RuntimeStep::Pending);
		mainPointer->flags.set_flag(AppWindow::Flag::viewport_started);
		if constexpr (app_runtime::Manifest::mayDeferViewportInitialization)
			mainPointer->flags.set_flag(AppWindow::Flag::partial_graphics);
		if (rendererPending(*this, rendererService.initializeViewportManager(
									   mainPointer->viewPorts, storageBinding, mainPointer->id,
									   mainPointer->config.renderer.framesInFlight,
									   config.errors.policy.missingViewport)))
			return app_runtime::step<deferred>(RuntimeStep::Pending);
		mainPointer->flags.clear_flag(AppWindow::Flag::partial_graphics);
		if (runtime.stopRequested_)
			return app_runtime::step<deferred>(RuntimeStep::Pending);
		initializeUiResources(*mainPointer);
		if constexpr (deferred)
			stage = StartupStage::Uploads;
	}
	if (runtime.stopRequested_ || startupUploadsPending(*this, *fonts.controller_) ||
		runtime.stopRequested_)
		return app_runtime::step<deferred>(RuntimeStep::Pending);
	if constexpr (deferred) {
		validateTarget(*mainPointer);
		if (platformService.hostTargetSnapshot(mainPointer->platformState).drawableExtent !=
			mainPointer->observedFramebufferExtent)
			mainPointer->flags.set_flag(AppWindow::Flag::framebuffer_resized);
	}
	mainPointer->phase = AppWindow::Phase::Idle;
	dispatch_order.emplace_back(MainWindowId);
#if FLOWUI_CONFIG_DEV_MODE
	Status devInterfaceStatus = devInterface.initialize(mainPointer->ui, config.dev);
	if (!devInterfaceStatus)
		throw FlowUiException(devInterfaceStatus.error());
	if (config.dev.enabled && config.dev.capture_timing_on_startup)
		devMonitoring.performance_capture().request_startup_capture();
#endif
	return app_runtime::step<deferred>(RuntimeStep::Ready);
}

void detail::AppRuntime::RuntimeState::requireQuiescent() const {
	if (activeWindowFrame != InvalidWindowId) {
		throw FlowUiException(makeError(ErrorCode::FrameAlreadyActive,
										ErrorSite::AppRequireQuiescent, activeWindowFrame));
	}
}

void detail::AppRuntime::RuntimeState::checkDomainLoss(
	const renderer::RendererRuntimeSnapshot& domain) {
	// Report delivery is bounded. Only the current domain can confirm a terminal loss.
	if (domain.state != renderer::RendererDomainState::Lost)
		return;
	if (!sharedGraphicsFailure)
		sharedGraphicsFailure = domain.lossCause ? domain.lossCause
												 : makeError(ErrorCode::RendererDeviceLost,
															 ErrorSite::RendererProgress);
	// Disposal must continue to its own release proof even after a confirmed loss.
	if (cleanupPhase == CleanupPhase::Running)
		throw FlowUiException(sharedGraphicsFailure);
}

void detail::AppRuntime::RuntimeState::requireGraphicsRunning() {
	if (cleanupPhase != CleanupPhase::Running)
		throw FlowUiException(makeError(ErrorCode::FramePhaseViolation, ErrorSite::AppDrawFrame));
	if (sharedGraphicsFailure)
		throw FlowUiException(sharedGraphicsFailure);
	const auto domain = rendererService.runtimeSnapshot();
	checkDomainLoss(domain);
	if (domain.state != renderer::RendererDomainState::Ready)
		throw FlowUiException(makeError(ErrorCode::ObjectNotInitialized, ErrorSite::AppDrawFrame));
}

void detail::AppRuntime::RuntimeState::stopWindowRendering(AppWindow& window) noexcept {
	if (window.phase != AppWindow::Phase::Closing)
		window.phase = AppWindow::Phase::Stopped;
	cancelStorageFrame(window);
	quiesceWindowPlatform(window);
}


void detail::AppRuntime::RuntimeState::requirePlatformThread() const {
	if (std::this_thread::get_id() != platformThread) {
		throw FlowUiException(
			makeError(ErrorCode::WrongThread, ErrorSite::AppRequirePlatformThread));
	}
}

auto detail::AppRuntime::RuntimeState::initializeWindowPlatform(AppWindow& window)
	-> app_runtime::Step<app_runtime::Platform::mayDeferWindowBinding> {
	constexpr bool deferred = app_runtime::Platform::mayDeferWindowBinding;
	if (!deferred || !window.flags.has_flag(AppWindow::Flag::input_registered)) {
		requireSuccess(inputService.registerTarget(window.id, window.inputState));
		window.flags.set_flag(AppWindow::Flag::input_registered);
		window.flags.set_flag(AppWindow::Flag::platform_started);
	}
	const auto initialized = platformService.initializeWindow(
		window.platformState, window.id, window.config.native, window.inputState.sink());
	if (!initialized)
		throw FlowUiException(initialized.error());
	if (isPending(initialized))
		return app_runtime::step<deferred>(RuntimeStep::Pending);
	window.observedTarget = platformService.hostTargetSnapshot(window.platformState).identity;
	validateTarget(window);
	attachPlatformServices(window);
	return app_runtime::step<deferred>(RuntimeStep::Ready);
}

void detail::AppRuntime::RuntimeState::attachPlatformServices(AppWindow& window) {
	window.platformServices.bind(platformService, window.platformState);
	window.ui.setPlatformServices(&window.platformServices);
}

void detail::AppRuntime::RuntimeState::quiesceWindowPlatform(AppWindow& window) noexcept {
	if (!window.flags.has_flag(AppWindow::Flag::input_registered))
		return;
	window.ui.setPlatformServices(nullptr);
	window.platformServices.detach();
	platformService.quiesceWindow(window.platformState);
	inputService.unregisterTarget(window.id);
	window.flags.clear_flag(AppWindow::Flag::input_registered);
}

Result<WindowOperationCapabilities>
detail::AppRuntime::RuntimeState::window_operation_capabilities(WindowId window_id) const noexcept {
	if (std::this_thread::get_id() != platformThread)
		return unexpectedError(
			makeError(ErrorCode::WrongThread, ErrorSite::AppRequirePlatformThread));
	const auto window_entry = windows.find(window_id);
	if (window_entry == windows.end() ||
		window_entry->second->phase == AppWindow::Phase::Initializing ||
		window_entry->second->phase == AppWindow::Phase::Stopped ||
		window_entry->second->phase == AppWindow::Phase::Closing)
		return unexpectedError(
			makeError(ErrorCode::InvalidWindowId, ErrorSite::AppAccessWindow, window_id));
	return platformService.windowOperationCapabilities(window_entry->second->platformState);
}

Status detail::AppRuntime::RuntimeState::execute_window_operation(WindowId window_id,
										   NativeWindowOperation operation, std::string title,
							   const WindowInputConfig& input) noexcept try {
	const auto window_entry = windows.find(window_id);
	if (window_entry == windows.end() ||
		window_entry->second->phase == AppWindow::Phase::Initializing ||
		window_entry->second->phase == AppWindow::Phase::Stopped ||
		window_entry->second->phase == AppWindow::Phase::Closing)
		return unexpectedError(
			makeError(ErrorCode::InvalidWindowId, ErrorSite::AppAccessWindow, window_id));
	auto& platformState = window_entry->second->platformState;
	Status status = unexpectedError(
		makeError(ErrorCode::WindowOperationUnsupported, ErrorSite::AppAccessWindow, window_id));
	switch (operation) {
	case NativeWindowOperation::Close:
		status = platformService.requestWindowClose(platformState);
		break;
	case NativeWindowOperation::Minimize:
		status = platformService.minimizeWindow(platformState);
		break;
	case NativeWindowOperation::MaximizeRestore:
		status = platformService.toggleWindowMaximized(platformState);
		break;
	case NativeWindowOperation::Fullscreen:
		status = platformService.toggleWindowFullscreen(platformState);
		break;
	case NativeWindowOperation::Title:
		status = platformService.setTitle(platformState, title);
		if (status)
			window_entry->second->config.native.title = std::move(title);
		break;
	case NativeWindowOperation::Input:
		status = platformService.setInputConfig(platformState, input);
		if (status)
			window_entry->second->config.native.input = input;
		break;
	}
	if (!status) {
		auto error = status.error();
		if (error.subjectKind() == ErrorSubjectKind::Window)
			error.subject = window_id;
		return unexpectedError(error);
	}
	return {};
} catch (...) {
	return unexpectedError(detail::currentExceptionError(ErrorSite::AppAccessWindow));
}

Status detail::AppRuntime::RuntimeState::request_window_operation(WindowId window_id,
										   NativeWindowOperation operation) noexcept {
	const auto capabilities = window_operation_capabilities(window_id);
	if (!capabilities)
		return unexpectedError(capabilities.error());
	const bool supported = operation == NativeWindowOperation::Close ? capabilities->close_window
						   : operation == NativeWindowOperation::Minimize ? capabilities->minimize
						   : operation == NativeWindowOperation::MaximizeRestore
							   ? capabilities->maximize_restore
							   : capabilities->toggle_fullscreen;
	if (!supported)
		return unexpectedError(makeError(ErrorCode::WindowOperationUnsupported,
										 ErrorSite::AppAccessWindow, window_id));
	if (operation == NativeWindowOperation::Close || activeWindowFrame == InvalidWindowId)
		return execute_window_operation(window_id, operation);
	try {
		pending_window_operations.emplace_back(PendingWindowOperation{window_id, operation});
		return {};
	} catch (const std::exception&) {
		return unexpectedError(
			makeError(ErrorCode::AllocationFailed, ErrorSite::AppAccessWindow, window_id));
	}
}

void detail::AppRuntime::RuntimeState::drain_window_operations() noexcept {
	const auto operationCount = pending_window_operations.size();
	for (size_t operationIndex = 0; operationIndex < operationCount; ++operationIndex) {
		auto pending = std::move(pending_window_operations[operationIndex]);
		const auto status = execute_window_operation(
			pending.window_id, pending.operation, std::move(pending.title), pending.input);
		if (!status)
			detail::reportErrorEvent(
				ErrorEventView{.error = status.error(), .kind = ErrorEventKind::Reported});
	}
	pending_window_operations.erase(
		pending_window_operations.begin(), pending_window_operations.begin() + operationCount);
}

Status detail::AppRuntime::RuntimeState::install_default_window_shortcuts(AppWindow& window) {
	const auto& settings = window.config.ui.shortcuts.window;
	if (!settings.enabled)
		return {};
	struct PlannedShortcut {
		ShortcutChord chord{};
		NativeWindowOperation operation = NativeWindowOperation::Close;
		bool supported = false;
	};
	std::array<PlannedShortcut, 4> plan{};
	size_t plan_size = 0u;
	const auto capabilities = platformService.windowOperationCapabilities(window.platformState);
	const auto append = [&](const DefaultWindowShortcutBinding& binding,
							NativeWindowOperation operation, bool supported,
							std::optional<ShortcutChord> platform_chord) {
		if (binding.enabled) {
			const auto chord = binding.chord ? binding.chord : platform_chord;
			if (chord)
				plan[plan_size++] = PlannedShortcut{*chord, operation, supported};
		}
	};
#if defined(__APPLE__)
	append(settings.close_window, NativeWindowOperation::Close, capabilities.close_window,
		   ShortcutChord{.key = keyCode(Key::W), .super = true});
	append(settings.minimize, NativeWindowOperation::Minimize, capabilities.minimize,
		   ShortcutChord{.key = keyCode(Key::M), .super = true});
	const ShortcutChord fullscreen_chord{.key = keyCode(Key::F), .ctrl = true, .super = true};
#else
	append(settings.close_window, NativeWindowOperation::Close, capabilities.close_window,
		   std::nullopt);
	append(settings.minimize, NativeWindowOperation::Minimize, capabilities.minimize, std::nullopt);
	const ShortcutChord fullscreen_chord{.key = keyCode(Key::F11)};
#endif
	append(settings.maximize_restore, NativeWindowOperation::MaximizeRestore,
		   capabilities.maximize_restore, std::nullopt);
	append(settings.toggle_fullscreen, NativeWindowOperation::Fullscreen,
		   capabilities.toggle_fullscreen, fullscreen_chord);
	const auto valid_key = [](int key) noexcept { return keyFromCode(key).has_value(); };

	for (size_t candidate_index = 0u; candidate_index < plan_size; ++candidate_index) {
		const auto& chord = plan[candidate_index].chord;
		if (!valid_key(chord.key) || chord.trigger != ShortcutTrigger::Press)
			return unexpectedError(
				makeError(ErrorCode::ShortcutInvalid, ErrorSite::ShortcutRegister));
		for (size_t previous_index = 0u; previous_index < candidate_index; ++previous_index) {
			const auto& previous = plan[previous_index].chord;
			if (chord.key == previous.key && chord.ctrl == previous.ctrl &&
				chord.shift == previous.shift && chord.alt == previous.alt &&
				chord.super == previous.super)
				return unexpectedError(
					makeError(ErrorCode::ShortcutInvalid, ErrorSite::ShortcutRegister));
		}
	}
	std::array<ShortcutId, 4> installed{};
	size_t installed_count = 0u;
	const auto rollback = [&] {
		for (size_t installed_index = 0u; installed_index < installed_count; ++installed_index) {
			const auto removed = window.ui.shortcuts().unregisterShortcut(installed[installed_index]);
			if (!removed || !*removed)
				detail::reportErrorEvent(ErrorEventView{
					.error = removed ? makeError(ErrorCode::ShortcutNotFound, ErrorSite::ShortcutRemove,
												 installed[installed_index]) : removed.error(),
					.kind = ErrorEventKind::Reported});
		}
	};
	try {
		for (size_t plan_index = 0u; plan_index < plan_size; ++plan_index) {
			const auto& entry = plan[plan_index];
			if (!entry.supported)
				continue;
			const auto registered = window.ui.shortcuts().registerShortcut(
				entry.chord, ShortcutScope::Global, settings.priority,
				[this, operation = entry.operation](ShortcutContext& context) noexcept {
					const auto capabilities = window_operation_capabilities(context.ui.windowId());
					if (!capabilities && capabilities.error().code == ErrorCode::InvalidWindowId)
						return false;
					if (capabilities) {
						const bool supported =
							operation == NativeWindowOperation::Close ? capabilities->close_window
							: operation == NativeWindowOperation::Minimize ? capabilities->minimize
							: operation == NativeWindowOperation::MaximizeRestore
								? capabilities->maximize_restore
								: capabilities->toggle_fullscreen;
						if (!supported)
							return false;
					}
					const auto status = request_window_operation(context.ui.windowId(), operation);
					if (status)
						return true;
					detail::reportErrorEvent(
						ErrorEventView{.error = status.error(), .kind = ErrorEventKind::Reported});
					return true;
				});
			if (!registered) {
				rollback();
				return unexpectedError(registered.error());
			}
			installed[installed_count++] = *registered;
		}
	} catch (...) {
		rollback();
		throw;
	}
	return {};
}

auto detail::AppRuntime::RuntimeState::destroyUnsubmittedWindow(AppWindow& window) noexcept
	-> StepResult<app_runtime::rollbackMayDefer> try {
	constexpr bool deferred = app_runtime::rollbackMayDefer;
	if (window.closeStage == AppWindow::CloseStage::Begin) {
		quiesceWindowPlatform(window);
		const auto canceled = cancelWindowConstruction(window);
		if (!canceled)
			return unexpectedError(canceled.error());
		if (isPending(canceled))
			return app_runtime::pendingStep<deferred>();
		window.closeStage = AppWindow::CloseStage::Draining;
	}
	if (window.flags.has_flag(AppWindow::Flag::graphics_started) &&
		app_runtime::pendingOperation([&] { return drainWindowGraphics(window); }))
		return app_runtime::pendingStep<deferred>();
#if FLOWUI_CONFIG_DEV_MODE && FLOWUI_CONFIG_DEV_MEMORY_LEVEL >= 2
	if (window.phase == AppWindow::Phase::Publishing)
		unregisterWindowMemoryProbe(window);
#endif
	if (window.flags.has_flag(AppWindow::Flag::viewport_started)) {
		const auto released = rendererService.destroyViewportManager(window.viewPorts);
		if (!released)
			return unexpectedError(released.error());
		window.flags.clear_flag(AppWindow::Flag::viewport_started);
	}
	window.uiTextLayoutService.clear();
	if (window.flags.has_flag(AppWindow::Flag::graphics_started)) {
		const auto released =
			rendererService.releaseWindow(window.graphics, window.id, window.lastSubmissionSerial);
		if (!released)
			return unexpectedError(released.error());
		window.flags.clear_flag(AppWindow::Flag::graphics_started);
	}
	if (window.flags.has_flag(AppWindow::Flag::storage_registered)) {
		elementManager.destroyWindow(window.id);
		window.ui.destroyStorage();
		window.releaseStage = AppWindow::ReleaseStage::Released;
		storageSystem->unregisterWindow(window.id, window.lastSubmissionSerial);
		window.flags.clear_flag(AppWindow::Flag::storage_registered);
		storageSystem->collect();
	}
	if (window.flags.has_flag(AppWindow::Flag::platform_started))
		platformService.shutdownWindow(window.platformState);
	return app_runtime::completedStep<deferred>();
} catch (...) {
	return unexpectedError(detail::currentExceptionError(ErrorSite::AppDestroyWindow));
}

WindowId detail::AppRuntime::RuntimeState::reserveWindowId() {
	if (lifecycle_flags.has_flag(LifecycleFlag::window_ids_exhausted)) {
		detail::terminateForFatalError(
			makeError(ErrorCode::WindowIdSpaceExhausted, ErrorSite::AppCreateWindow));
	}
	const WindowId id = nextWindowId;
	if (id == InvalidWindowId || id == MainWindowId) {
		detail::terminateForFatalError(
			makeError(ErrorCode::WindowIdSpaceExhausted, ErrorSite::AppCreateWindow));
	}
	if (id == std::numeric_limits<WindowId>::max()) {
		lifecycle_flags.set_flag(LifecycleFlag::window_ids_exhausted, true);
	} else {
		++nextWindowId;
	}
	return id;
}

void detail::AppRuntime::RuntimeState::startWindow(PendingWindowRequest request) {
	requirePlatformThread();
	RuntimeOperationScope operation(runtimeOperationDepth);
	requireGraphicsRunning();
	requireQuiescent();
	const WindowId id = request.id;
	dispatch_order.reserve(dispatch_order.size() + 1);
#if FLOWUI_CONFIG_DEV_MODE
	FLOWUI_DEV_TIMING_ZONE_ENTITY(timingRecorder(), devSystems::TimingCategory::Lifecycle,
								  devSystems::TimingZoneRole::Work, "flowui.window.create",
								  devSystems::TimingEntityRef::window(id));
#endif
	pendingWindow = std::make_unique<AppWindow>(id, makeWindowConfig(config, request.config), config);
	pendingWindow->build = std::move(request.build);
}

auto detail::AppRuntime::RuntimeState::createWindow(AppRuntime& runtime)
	-> app_runtime::Step<app_runtime::creationMayDefer> {
	constexpr bool deferred = app_runtime::creationMayDefer;
	RuntimeOperationScope operation(runtimeOperationDepth);
	auto& pending = pendingWindow;
	const auto id = pending->id;
	const auto interrupted = [&] { return pending->closeRequested || runtime.stopRequested_; };
	if (!deferred || pending->phase == AppWindow::Phase::Initializing) {
		if (app_runtime::pendingOperation([&] { return initializeWindowPlatform(*pending); }) ||
			interrupted())
			return app_runtime::step<deferred>(RuntimeStep::Pending);
		if constexpr (deferred)
			pending->phase = AppWindow::Phase::Attaching;
	}
	if constexpr (deferred)
		validateTarget(*pending);
	if (!deferred || pending->phase == AppWindow::Phase::Attaching) {
		pending->flags.set_flag(AppWindow::Flag::graphics_started);
		if constexpr (app_runtime::Manifest::mayDeferWindowAttach)
			pending->flags.set_flag(AppWindow::Flag::partial_graphics);
		if (rendererPending(*this, rendererService.attachWindow(
									   platformBridge, platformService,
									   platformService.presentationTarget(pending->platformState),
									   pending->graphics)))
			return app_runtime::step<deferred>(RuntimeStep::Pending);
		pending->flags.clear_flag(AppWindow::Flag::partial_graphics);
		if (interrupted())
			return app_runtime::step<deferred>(RuntimeStep::Pending);
		pending->storageSystem = storageSystem.get();
		pending->rendererService = &rendererService;
		storageSystem->registerWindow(
			id, makeWindowStorageDesc(*storageSystem, storageConfig, pending->config));
		pending->flags.set_flag(AppWindow::Flag::storage_registered, true);
		if (interrupted())
			return app_runtime::step<deferred>(RuntimeStep::Pending);
		elementManager.registerWindow(id);
		pending->ui.initStorage(storageBinding, id, makeUiManagerConfig(config, pending->config));
#if FLOWUI_CONFIG_DEV_MODE
		pending->ui.setDevTimingRecorder(&timingRecorder());
		pending->ui.setDevSchemaRegistry(&devTooling.schemas());
		pending->ui.setDevOverrideEngine(&devTooling.overrides());
#endif
		pending->ui.setThemeManager(&themeManager);
		pending->ui.setImageManager(&imageManager);
		pending->ui.setViewportManager(&pending->viewPorts);
#if FLOWUI_CONFIG_ICON_MANAGER
		pending->ui.setIconManager(&icons);
#endif
		actionManager.attachTo(pending->ui);
		elementManager.attachTo(pending->ui);
		const auto window_shortcut_status = install_default_window_shortcuts(*pending);
		if (!window_shortcut_status)
			throw FlowUiException(window_shortcut_status.error());
		pending->observedHost = platformService.hostTargetSnapshot(pending->platformState);
		pending->observedFramebufferExtent = pending->observedHost.drawableExtent;
		if constexpr (deferred)
			pending->phase = AppWindow::Phase::Creating;
	}
	if (!deferred || pending->phase == AppWindow::Phase::Creating) {
		if (interrupted())
			return app_runtime::step<deferred>(RuntimeStep::Pending);
		if constexpr (app_runtime::Manifest::mayDeferWindowCreation)
			pending->flags.set_flag(AppWindow::Flag::partial_graphics);
		if (rendererPending(*this, rendererService.createWindow(
									   pending->graphics, id, pending->config.native,
									   pending->config.renderer, pending->config.ui,
									   config.resources, pending->observedFramebufferExtent,
									   storageConfig.initialInstanceBytesPerFrame,
									   pending->config.uiTextureDescriptorCapacity,
									   config.errors.policy.transientCapacity ==
										   StorageCapacityPolicy::GrowWithinBudget)))
			return app_runtime::step<deferred>(RuntimeStep::Pending);
		pending->flags.clear_flag(AppWindow::Flag::partial_graphics);
		if (interrupted())
			return app_runtime::step<deferred>(RuntimeStep::Pending);
#if FLOWUI_CONFIG_DEV_MODE
		devMonitoring.timingReporting().noteFramesInFlight(pending->config.renderer.framesInFlight);
#endif
#if FLOWUI_CONFIG_DEV_MODE
		Status dev_interface_status = devInterface.attachWindow(pending->ui);
		if (!dev_interface_status)
			throw FlowUiException(dev_interface_status.error());
#endif
#if FLOWUI_CONFIG_DEV_MODE && FLOWUI_CONFIG_DEV_MEMORY_LEVEL >= 2
		pending->uiTextLayoutService.bind_memory_demand(storageSystem->memory_demand_control());
#endif
		pending->uiTextLayoutService.reserve_initial_entries(storageSystem->initial_memory_capacity(
			FlowUi::detail::InitialCapacityTarget::ui_text_cache));
		if constexpr (deferred)
			pending->phase = AppWindow::Phase::Viewports;
	}
	if (interrupted())
		return app_runtime::step<deferred>(RuntimeStep::Pending);
	pending->flags.set_flag(AppWindow::Flag::viewport_started);
	if constexpr (app_runtime::Manifest::mayDeferViewportInitialization)
		pending->flags.set_flag(AppWindow::Flag::partial_graphics);
	if (rendererPending(*this, rendererService.initializeViewportManager(
								   pending->viewPorts, storageBinding, id,
								   pending->config.renderer.framesInFlight,
								   config.errors.policy.missingViewport)))
		return app_runtime::step<deferred>(RuntimeStep::Pending);
	pending->flags.clear_flag(AppWindow::Flag::partial_graphics);
	if (interrupted())
		return app_runtime::step<deferred>(RuntimeStep::Pending);
	if constexpr (deferred) {
		validateTarget(*pending);
		if (platformService.hostTargetSnapshot(pending->platformState).drawableExtent !=
			pending->observedFramebufferExtent)
			pending->flags.set_flag(AppWindow::Flag::framebuffer_resized);
	}
#if FLOWUI_CONFIG_DEV_MODE && FLOWUI_CONFIG_DEV_MEMORY_LEVEL >= 2
	pending->phase = AppWindow::Phase::Publishing;
	registerWindowMemoryProbe(*pending);
#endif
	if (interrupted())
		return app_runtime::step<deferred>(RuntimeStep::Pending);
	if (windowRegistrationFailureCountdown != 0 && --windowRegistrationFailureCountdown == 0)
		throw std::bad_alloc{};
	auto [entry, inserted] = windows.try_emplace(id);
	if (!inserted) {
		detail::terminateForFatalError(
			makeError(ErrorCode::WindowRegistryCollision, ErrorSite::AppCreateWindow, id));
	}
	pending->phase = AppWindow::Phase::Idle;
	entry->second = std::move(pending);
	dispatch_order.emplace_back(id);
	return app_runtime::step<deferred>(RuntimeStep::Ready);
}

void detail::AppRuntime::RuntimeState::suspendInput(AppWindow& window) noexcept {
	if (window.inputRoute == AppWindow::InputRoute::Active) {
		inputService.setTargetEnabled(window.id, false);
		window.frameInput = {};
		window.frameInput.windowFocused = false;
		window.ui.suspendInteraction();
#if FLOWUI_CONFIG_DEV_MODE
		window.inspect_pointer = {};
#endif
	}
	window.inputRoute = AppWindow::InputRoute::Suspended;
}

bool detail::AppRuntime::RuntimeState::acceptsInput(const AppWindow& window) const noexcept {
#if FLOWUI_CONFIG_DEV_MODE
	if (window.dev_suspended || window.dev_suspending)
		return false;
#endif
	return !window.closeRequested && platformService.isVisible(window.platformState) &&
		   !platformService.isMinimized(window.platformState);
}

void detail::AppRuntime::RuntimeState::pollEventsAndAdvanceSharedManagers(
	AppRuntime& runtime, FrameOpportunity opportunity) {
	requirePlatformThread();
	RuntimeOperationScope operation(runtimeOperationDepth);
	requireGraphicsRunning();
#if FLOWUI_CONFIG_AGENTIC_WORKFLOW
	if (dispatch_flags.has_flag(DispatchFlag::advancing_agentic))
		throw FlowUiException(makeError(ErrorCode::AgenticBusy, ErrorSite::AgenticScenario));
#endif
	requireQuiescent();
	drain_window_operations();
#if FLOWUI_CONFIG_DEV_MODE
	{
		// Reporting closes the previous cadence interval, after its window frames.
		// Frame teardown clears the recorder context, so restore the owning tick.
		timingRecorder().setFrameContext({}, appTick);
		TimingContextExitGuard reporting_context_exit(timingRecorder());
		FLOWUI_DEV_TIMING_ZONE(timingRecorder(), devSystems::TimingCategory::DevTool,
							   devSystems::TimingZoneRole::DevToolWork,
							   "flowui.dev.reporting.consume");
		{
			FLOWUI_DEV_TIMING_ZONE(timingRecorder(), devSystems::TimingCategory::DevTool,
								   devSystems::TimingZoneRole::DevToolWork,
								   "flowui.dev.reporting.timing");
			devMonitoring.timingReporting().consumeThrough(appTick);
		}
		{
			FLOWUI_DEV_TIMING_ZONE(timingRecorder(), devSystems::TimingCategory::DevTool,
								   devSystems::TimingZoneRole::DevToolWork,
								   "flowui.dev.reporting.memory");
			devMonitoring.memoryReporting().consume(appTick);
		}
		{
			FLOWUI_DEV_TIMING_ZONE(timingRecorder(), devSystems::TimingCategory::DevTool,
								   devSystems::TimingZoneRole::DevToolWork,
								   "flowui.dev.reporting.errors");
			devMonitoring.errorReporting().consumeThrough(appTick);
		}
	}
	if (appTick == std::numeric_limits<devSystems::AppTickId>::max()) {
		detail::terminateForFatalError(
			makeError(ErrorCode::AppTickSpaceExhausted, ErrorSite::AppPollEvents));
	}
	++appTick;
	devMonitoring.timingReporting().note_tick_boundary(appTick, devMonitoring.timing().nowNs());
#if FLOWUI_CONFIG_DEV_MEMORY_LEVEL >= 1
	devMonitoring.memory().recorder().setAppTickContext(appTick);
	devMonitoring.memory().advanceGpuFrameIndex(static_cast<uint32_t>(appTick));
#endif
	timingRecorder().setFrameContext({}, appTick);
	errorRecorder().setContext(devSystems::DevErrorContext{
		.appTick = appTick,
		.timingTrack = timingRecorder().trackId(),
	});
	TimingContextExitGuard timingContextExit(timingRecorder());
	FLOWUI_DEV_TIMING_ZONE(timingRecorder(), devSystems::TimingCategory::Lifecycle,
						   devSystems::TimingZoneRole::Work, "flowui.app.poll_events");
#endif
	inputService.beginTick();
	{
#if FLOWUI_CONFIG_DEV_MODE
		FLOWUI_DEV_TIMING_ZONE(timingRecorder(), devSystems::TimingCategory::Input,
							   devSystems::TimingZoneRole::Work, "flowui.platform.poll_events");
#endif
		requireSuccess(platformService.pollEvents());
	}
	bool restoringInput = false;
	{
#if FLOWUI_CONFIG_DEV_MODE
		FLOWUI_DEV_TIMING_ZONE_BALANCED(timingRecorder(), devSystems::TimingCategory::Input,
										devSystems::TimingZoneRole::Work, "flowui.platform.refresh_input");
#endif
		for (auto& [windowId, window] : windows) {
			if (window->phase == AppWindow::Phase::Stopped || window->phase == AppWindow::Phase::Closing)
				continue;
			if (!acceptsInput(*window)) {
				suspendInput(*window);
			} else if (window->inputRoute != AppWindow::InputRoute::Active) {
				window->inputRoute = AppWindow::InputRoute::Restoring;
				restoringInput = true;
			}
			// Providers can buffer events locally. Flush them even when the route is disabled.
			requireSuccess(platformService.refreshInput(window->platformState));
		}
	}
	const auto inputTickTimestamp = std::chrono::steady_clock::now();
	const double inputDeltaSeconds = std::max(
		0.0,
		std::chrono::duration<double>(inputTickTimestamp - previousInputTickTimestamp).count());
	previousInputTickTimestamp = inputTickTimestamp;
	{
#if FLOWUI_CONFIG_DEV_MODE
		FLOWUI_DEV_TIMING_ZONE_BALANCED(timingRecorder(), devSystems::TimingCategory::Input,
										devSystems::TimingZoneRole::Work, "flowui.input.poll");
#endif
		requireSuccess(inputService.poll(inputDeltaSeconds));
		if (restoringInput) {
			// Discard the mixed restore pump before accepting the next batch. A visible
			// window waiting for a renderer slot keeps its input throughout.
			for (auto& [windowId, window] : windows) {
				if (window->inputRoute != AppWindow::InputRoute::Restoring)
					continue;
				if (!acceptsInput(*window)) {
					suspendInput(*window);
					continue;
				}
				inputService.setTargetEnabled(windowId, true,
											  platformService.isFocused(window->platformState));
				window->inputRoute = AppWindow::InputRoute::Active;
			}
		}
	}
	{
#if FLOWUI_CONFIG_DEV_MODE
		FLOWUI_DEV_TIMING_ZONE_BALANCED(timingRecorder(), devSystems::TimingCategory::Prepare,
										devSystems::TimingZoneRole::Work, "flowui.theme.apply_staged");
#endif
		themeManager.applyStagedMutations();
	}
#if FLOWUI_CONFIG_DEV_MODE
	{
		FLOWUI_DEV_TIMING_ZONE_BALANCED(timingRecorder(), devSystems::TimingCategory::DevTool,
										devSystems::TimingZoneRole::DevToolWork, "flowui.dev.safe_point");
		devTooling.commitAtSafePoint(themeManager, &timingRecorder());
		for (auto& [window_id, window] : windows)
			if (window->phase != AppWindow::Phase::Stopped && window->phase != AppWindow::Phase::Closing)
				window->viewPorts.collect_dev_captures();
	}
#endif
	progressRendererWork(runtime, opportunity);
	if (storageSystem) {
#if FLOWUI_CONFIG_DEV_MODE
		FLOWUI_DEV_TIMING_ZONE_BALANCED(timingRecorder(), devSystems::TimingCategory::Prepare,
										devSystems::TimingZoneRole::Work, "flowui.storage.collect");
#endif
		storageSystem->collect();
	}
#if FLOWUI_CONFIG_ICON_MANAGER
	if (lifecycle_flags.has_flag(LifecycleFlag::icons_initialized))
		icons.beginAppTick();
#endif
}

#if FLOWUI_CONFIG_DEV_MODE && FLOWUI_CONFIG_DEV_ERROR_LEVEL >= 2
void detail::AppRuntime::RuntimeState::recordRendererEvidence(const detail::renderer::RuntimeEvent& event) noexcept {
	if (!collectingRendererEvidence || rendererEventEvidence.capacity() <
		detail::renderer::WorkReportQueue::capacity) {
		rendererEvidenceMissingThroughTick = appTick;
		return;
	}
	constexpr size_t retainedCapacity = detail::renderer::WorkReportQueue::capacity;
	if (rendererEventEvidence.size() == retainedCapacity) {
		auto& oldest = rendererEventEvidence[rendererEvidenceHead];
		if (!rendererEvidenceMissingThroughTick ||
			oldest.deliveryTick > *rendererEvidenceMissingThroughTick)
			rendererEvidenceMissingThroughTick = oldest.deliveryTick;
		oldest = DeliveredRendererEvent{event, appTick};
		rendererEvidenceHead = (rendererEvidenceHead + 1) % retainedCapacity;
		return;
	}
	rendererEventEvidence.emplace_back(DeliveredRendererEvent{event, appTick});
}

#endif

bool detail::AppRuntime::RuntimeState::acceptRendererEvent(void* state,
									const detail::renderer::RuntimeEvent& event) noexcept {
	using namespace detail::renderer;
	auto& application = *static_cast<RuntimeState*>(state);
	auto& snapshot = application.rendererDiagnostics;
	if (event.sequence <= snapshot.lastEventSequence)
		return true;
#if FLOWUI_CONFIG_DEV_MODE && FLOWUI_CONFIG_DEV_ERROR_LEVEL >= 2
	application.recordRendererEvidence(event);
#endif
	snapshot.lastEventSequence = event.sequence;
	snapshot.graphicsDomainIdentity = event.graphicsDomainIdentity;
	snapshot.deviceEpoch = event.deviceEpoch;
	snapshot.lastWindow = event.window;
	snapshot.lost = snapshot.lost || event.domainState == RendererDomainState::Lost;
	const bool shown = event.kind == RuntimeEventKind::Presented;
	const bool withdrawn = event.kind == RuntimeEventKind::Work &&
						   event.work.stage == WorkReportStage::Presentation &&
						   event.work.outcome == WorkReportOutcome::Cancelled;
	if (shown || withdrawn) {
		const auto found = application.windows.find(event.window);
		if (found != application.windows.end())
			found->second->finishPresentation(event);
		return true;
	}
	if (event.kind != RuntimeEventKind::Work)
		return true;
	const auto increment = [](uint64_t& count) noexcept {
		if (count != UINT64_MAX)
			++count;
	};
	const auto& report = event.work;
	switch (report.outcome) {
	case WorkReportOutcome::Accepted:
		increment(snapshot.acceptedSubmissionCount);
		snapshot.highestAcceptedSerial =
			std::max(snapshot.highestAcceptedSerial, report.receipt.serial);
		break;
	case WorkReportOutcome::Completed:
		increment(snapshot.completedSubmissionCount);
		snapshot.highestCompletedSerial =
			std::max(snapshot.highestCompletedSerial, report.receipt.serial);
		break;
	case WorkReportOutcome::RejectedNoWork:
		increment(snapshot.rejectedSubmissionCount);
		break;
	case WorkReportOutcome::Quarantined:
		increment(snapshot.quarantinedSubmissionCount);
		break;
	case WorkReportOutcome::Cancelled:
		increment(snapshot.canceledAttemptCount);
		break;
	case WorkReportOutcome::Lost:
		increment(snapshot.lostEventCount);
		snapshot.lost = true;
		break;
	}
	if (report.error.code != ErrorCode::None) {
		snapshot.lastError = report.error;
		// Async observations have no synchronous error boundary to report their terminal failure.
		if (report.operation == WorkOperation::Observation)
			detail::reportErrorEvent({.error = report.error, .kind = ErrorEventKind::Reported});
	}
#if FLOWUI_CONFIG_DEV_MODE
	devSystems::recordGlobalDevBreadcrumb(
		devSystems::makeDevErrorBreadcrumb("flowui.renderer.work"), report.window,
		report.receipt.serial);
#endif
	return true;
}
void detail::AppRuntime::RuntimeState::collectRendererReports(bool draining) {
#if FLOWUI_CONFIG_DEV_MODE && FLOWUI_CONFIG_DEV_TIMING_LEVEL >= 2
	devSystems::CpuTimingZone deliveryTiming(timingRecorder(), kDeliverRendererReportsTiming, {},
		devSystems::TimingDescriptorPolicy::PreparedOnly);
#endif
#if FLOWUI_CONFIG_DEV_MODE && FLOWUI_CONFIG_DEV_ERROR_LEVEL >= 2
	collectingRendererEvidence =
		devMonitoring.errors().config().level >= devSystems::DevErrorCaptureLevel::Causal;
	if (collectingRendererEvidence && !draining && rendererEventEvidence.capacity() == 0) {
		try {
			rendererEventEvidence.reserve(detail::renderer::WorkReportQueue::capacity);
		} catch (...) {
			rendererEvidenceMissingThroughTick = appTick;
		}
	}
#endif
	detail::renderer::RuntimeEventSink sink{this, &acceptRendererEvent};
	const auto budget = draining ? detail::renderer::WorkReportQueue::capacity : 256u;
	const auto collected = rendererService.collectWorkReports({.maximumCompletions = budget}, sink);
	if (!collected) {
		observeRendererFailure(*this, collected.error());
		throw FlowUiException(collected.error());
	}
	checkDomainLoss(rendererService.runtimeSnapshot());
	if (collected->remaining) {
		if (collected->deliveredReports || collected->deliveredCompletions)
			runnableMaintenance = true;
		else
			pendingMaintenance = true;
	}
	if (draining && collected->remaining) {
		detail::reportErrorEvent({.error = makeError(ErrorCode::FrameNotReady, ErrorSite::RendererProgress),
								  .kind = ErrorEventKind::Reported});
	}
}

namespace {

/** @brief Return true when this window needs another turn before frame construction.
 * A synchronous provider may report FrameNotReady while its domain is ready.
 * A ready admission can still be abandoned until frame-local ownership begins. */
template <class State>
[[nodiscard]] bool admissionPending(State& state, AppWindow& window) {
	using Renderer = std::remove_cvref_t<decltype(state.rendererService)>;
	if constexpr (Renderer::Manifest::mayDeferFrameStart)
		return rendererPending(state, state.rendererService.beginFrame(window.graphics));
	else {
		const auto admitted = state.rendererService.beginFrame(window.graphics);
		if (!admitted && admitted.error().code == ErrorCode::FrameNotReady &&
			state.rendererService.runtimeSnapshot().state ==
				detail::renderer::RendererDomainState::Ready)
			return true;
		requireRendererSuccess(state, admitted);
		return false;
	}
}

} // namespace

void detail::AppRuntime::RuntimeState::progressRendererWork(AppRuntime& runtime,
															FrameOpportunity opportunity) {
	using Access = detail::renderer::ViewportManagerAccess;
	if (!storageSystem)
		return;
#if FLOWUI_CONFIG_DEV_MODE
	FLOWUI_DEV_TIMING_ZONE_BALANCED(timingRecorder(), devSystems::TimingCategory::RendererCpu,
									devSystems::TimingZoneRole::Work, "flowui.renderer.progress");
#endif
	collectRendererReports();
	const auto transfers = rendererService.progressTransfers({});
	if (!transfers) {
		observeRendererFailure(*this, transfers.error());
		throw FlowUiException(transfers.error());
	}
	checkDomainLoss(rendererService.runtimeSnapshot());
	const auto recordDemand = [this](const renderer::ProgressReport& report) {
		if (!report.remaining)
			return;
		if (report.deliveredCompletions || report.deliveredReports)
			runnableMaintenance = true;
		else
			pendingMaintenance = true;
	};
	recordDemand(*transfers);
	for (auto& [windowId, ownedWindow] : windows) {
		auto& window = *ownedWindow;
		if (window.phase == AppWindow::Phase::Initializing ||
#if FLOWUI_CONFIG_DEV_MODE
			window.dev_suspending ||
#endif
			window.phase == AppWindow::Phase::Closing)
			continue;
		const auto progress = rendererService.progress(window.graphics, {});
		if (!progress) {
			observeRendererFailure(*this, progress.error());
			throw FlowUiException(progress.error());
		}
		checkDomainLoss(rendererService.runtimeSnapshot());
		recordDemand(*progress);
		collectRetiredSwapchains(window);
		pendingMaintenance |= window.pendingPresentationCount != 0;
		const auto host = platformService.hostTargetSnapshot(window.platformState);
		if (host.identity != window.observedTarget) {
			// A stale native attachment cannot admit new work.
			const auto error = makeError(
				ErrorCode::RendererGenerationStale, ErrorSite::WindowSurfaceCreate, window.id);
			if (window.id == mainWindowId && config.stopOnMainWindowClose)
				throw FlowUiException(error);
			window.closeRequested = true;
			detail::reportErrorEvent({.error = error, .kind = ErrorEventKind::Reported});
			continue;
		}
		if (window.phase == AppWindow::Phase::Idle) {
			try {
				static_cast<void>(reconcileTarget(window, host));
			} catch (const FlowUiException& failure) {
				if (sharedGraphicsFailure || (window.id == mainWindowId && config.stopOnMainWindowClose))
					throw;
				window.closeRequested = true;
				detail::reportErrorEvent({.error = failure.error(), .kind = ErrorEventKind::Reported});
				continue;
			}
		}
		if (window.phase != AppWindow::Phase::Idle || window.closeRequested ||
			runtime.stopRequested_ ||
#if FLOWUI_CONFIG_DEV_MODE
			window.dev_suspended || window.dev_suspending ||
#endif
			!Access::selectOffscreenProduction(window.viewPorts))
			continue;
		struct OffscreenSelection {
			ViewPortManager& viewports;
			~OffscreenSelection() noexcept { Access::finishOffscreenProduction(viewports); }
		} selection{window.viewPorts};
		if (platformService.shouldClose(window.platformState))
			continue;
		if constexpr (app_runtime::Manifest::mayDeferFrameStart) {
			// Give the first eligible retry after slot contention to visible work.
			if (opportunity == FrameOpportunity::Available &&
				window.frameRetryAt != std::chrono::steady_clock::time_point{} &&
				runtime.frameForBuild(window, FrameCheck::Predict,
									  std::chrono::steady_clock::now())) {
				pendingMaintenance = true;
				continue;
			}
		}
		storage::FrameToken job{};
		detail::renderer::ActiveRendererService::PreparedFrame prepared{};
		storage::SubmissionToken accepted{};
		try {
#if FLOWUI_CONFIG_DEV_MODE
			FLOWUI_DEV_TIMING_ZONE_ENTITY(timingRecorder(), devSystems::TimingCategory::RendererCpu,
				devSystems::TimingZoneRole::Work, "flowui.viewport.offscreen_job",
				devSystems::TimingEntityRef::window(windowId));
#endif
			if (window.offscreenJobNumber == std::numeric_limits<uint64_t>::max())
				throw FlowUiException(makeError(ErrorCode::IdentitySpaceExhausted,
												ErrorSite::ViewportPrepare, windowId));
			// Independent producers may run without a drawable, but their prepared jobs
			// still borrow the graphics domain and window generation.
			const auto jobTarget = sampleTarget(window);
			if (jobTarget.domain.state != renderer::RendererDomainState::Ready ||
				jobTarget.target.deviceEpoch != jobTarget.domain.deviceEpoch ||
				jobTarget.host.identity != window.observedTarget)
				continue;
			if (admissionPending(*this, window)) {
				pendingMaintenance = true;
				continue;
			}
			if (runtime.stopRequested_ || window.closeRequested ||
				platformService.shouldClose(window.platformState) ||
				!app_runtime::sameGraphicsLifetime(jobTarget, sampleTarget(window)))
				continue;
			const uint32_t resourceSlot = rendererService.frameSlot(window.graphics);
			requireRendererSuccess(
				*this, rendererService.beginViewportFrame(window.viewPorts, resourceSlot));
			job = storageSystem->beginJob(
				windowId, {.frameSlot = resourceSlot, .frameNumber = ++window.offscreenJobNumber});
#if FLOWUI_CONFIG_AGENTIC_WORKFLOW
			window.viewPorts.set_agentic_frame_context(appTick, 0u);
#endif
			const auto fontView = fonts.frameView(job);
			Clay_RenderCommandArray noUiCommands{};
			detail::renderer::ViewportManagerAccess::prepareTargets(window.viewPorts, noUiCommands,
																	1.0f, 1.0f, {}, job.epoch);
			requireRendererSuccess(*this, rendererService.prepareCommonViewport(
											  window.graphics, window.viewPorts, job));
			const auto textures = detail::renderer::ViewportManagerAccess::prepareCommon(
				window.viewPorts, job, fontView, imageManager,
#if FLOWUI_CONFIG_ICON_MANAGER
				&icons,
#else
				nullptr,
#endif
				&window.uiTextLayoutService);
			for (const TextureHandle texture : textures) {
				const std::array uses{storage::useOf(texture)};
				storageSystem->trackUses(job, uses);
			}
			requireRendererSuccess(*this,
								   rendererService.encodeCommonViewport(window.viewPorts, job));
			prepared = requireRendererValue(
				*this, rendererService.prepareJobs(window.graphics, window.viewPorts, job));
			const auto cancelStaleJob = [&] {
				if (!runtime.stopRequested_ && !window.closeRequested &&
					!platformService.shouldClose(window.platformState) &&
					app_runtime::sameGraphicsLifetime(jobTarget, sampleTarget(window)))
					return false;
				requireRendererSuccess(*this, rendererService.cancelPrepared(std::move(prepared)));
				return true;
			};
			if (cancelStaleJob())
				continue;
			const auto recorded = requireRendererValue(
				*this, rendererService.recordJobs(window.graphics, prepared, window.viewPorts));
			if (recorded.observationInterrupted)
				throw FlowUiException(makeError(ErrorCode::ViewportRecordingFailed,
												ErrorSite::ViewportRecord, windowId));
			if (cancelStaleJob())
				continue;
			accepted = requireRendererValue(
				*this, rendererService.submitJobs(window.graphics, std::move(prepared)));
			const auto& receipt = accepted;
			Access::commit(window.viewPorts, job.epoch);
			Access::commitProduction(window.viewPorts, job.epoch, receipt);
#if FLOWUI_CONFIG_DEV_MODE
			window.viewPorts.mark_dev_captures_submitted(receipt.serial);
#endif
#if FLOWUI_CONFIG_AGENTIC_WORKFLOW
			window.viewPorts.mark_agentic_submitted(receipt.serial);
#endif
			window.lastSubmissionSerial = std::max(window.lastSubmissionSerial, receipt.serial);
			requireRendererSuccess(*this, rendererService.advanceFrame(window.graphics));
		} catch (...) {
			const auto error = detail::currentExceptionError(ErrorSite::ViewportPrepare);
			Access::failProduction(window.viewPorts, job.epoch, error);
			if (!accepted && job && !rendererService.frameWorkEscaped(window.graphics, job)) {
				const auto canceled = prepared.readLease()
					? rendererService.cancelPrepared(std::move(prepared))
					: rendererService.cancelFrame(window.graphics, job, window.viewPorts);
				if (!canceled)
					detail::reportErrorEvent(
						{.error = canceled.error(), .kind = ErrorEventKind::Reported});
			}
			// The outer turn reports a terminal loss. Only local job failures end here.
			observeRendererFailure(*this, error);
			if (sharedGraphicsFailure)
				throw FlowUiException(error);
			detail::reportErrorEvent({.error = error, .kind = ErrorEventKind::Reported});
		}
	}
	collectRendererReports();
}

Status detail::AppRuntime::RuntimeState::tryCancelStorageFrame(AppWindow& window
#if FLOWUI_CONFIG_DEV_MODE
										,
										devSystems::TimingRecordFlag timingResult
#endif
										) noexcept try {
	window.viewPorts.clearFrameDeclarations();
	if (window.storageFrame) {
#if FLOWUI_CONFIG_DEV_MODE
		devSystems::recordGlobalDevBreadcrumb(kDevStorageFrameCancel, window.id,
											  window.storageFrame.epoch);
#endif
		if (storageSystem &&
			!rendererService.frameWorkEscaped(window.graphics, window.storageFrame)) {
			if (window.preparedUi.readLease()) {
				const auto returned = rendererService.cancelPrepared(std::move(window.preparedUi));
				if (!returned)
					return returned;
			}
			const auto canceled =
				rendererService.cancelFrame(window.graphics, window.storageFrame, window.viewPorts);
			if (!canceled)
				return canceled;
		}
		elementManager.cancelWindowFrame(window.id, window.storageFrame.epoch);
	}
#if FLOWUI_CONFIG_DEV_MODE
	if (window.devReplayCandidatePending) {
		window.devReplayCandidate.clearCommands();
		window.devReplayCandidatePending = false;
	}
#endif
#if FLOWUI_CONFIG_AGENTIC_WORKFLOW
	rendererService.cancelReadback(window.id, rendererService.frameSlot(window.graphics));
	if (agentic_service && window.agentic_frame.key.window_frame) {
		window.agentic_frame.canceled = true;
		window.agentic_frame.end_ns = devSystems::agentic::monotonic_nanoseconds();
		agentic_service->observe_frame(std::move(window.agentic_frame));
		window.agentic_frame = {};
	}
#endif
	if (auto* registry = detail::renderer::ViewportManagerAccess::registry(window.viewPorts))
		registry->viewportInput.discard();
	window.ui.cancelFrameState();
	window.fontFrameView = {};
	window.preparedUi = {};
	window.storageReadLease = {};
#if FLOWUI_CONFIG_DEV_MODE
	window.devOverlay.packet.reset();
#endif
	window.storageFrame = {};
	if (window.phase != AppWindow::Phase::Closing && window.phase != AppWindow::Phase::Stopped)
		window.phase = AppWindow::Phase::Idle;
	if (activeWindowFrame == window.id)
		activeWindowFrame = InvalidWindowId;
#if FLOWUI_CONFIG_DEV_MODE
	devSystems::recordGlobalDevBreadcrumb(kDevFrameCancel, window.id, window.frameNumber);
	window.preparedGapTiming.end(timingResult);
	window.userBuildTiming.end(timingResult);
	window.frameTotalTiming.end(timingResult);
	window.timingFrame = {};
	window.timingAppTick = 0u;
	timingRecorder().clearFrameContext();
	errorRecorder().clearFrameContext();
#endif
	return {};
} catch (...) {
	return unexpectedError(detail::currentExceptionError(ErrorSite::AppSubmitFrame));
}

void detail::AppRuntime::RuntimeState::cancelStorageFrame(AppWindow& window
#if FLOWUI_CONFIG_DEV_MODE
								   ,
								   devSystems::TimingRecordFlag timingResult
#endif
								   ) noexcept {
	const auto returned = tryCancelStorageFrame(window
#if FLOWUI_CONFIG_DEV_MODE
												,
												timingResult
#endif
	);
	if (!returned) {
		window.phase = AppWindow::Phase::Stopped;
		detail::reportErrorEvent({.error = returned.error(), .kind = ErrorEventKind::Reported});
	}
}

auto detail::AppRuntime::RuntimeState::drainWindowGraphics(AppWindow& window)
	-> app_runtime::Step<app_runtime::Manifest::mayDeferWindowDrain> {
	constexpr bool deferred = app_runtime::Manifest::mayDeferWindowDrain;
	if (rendererPending(*this, rendererService.drainWindow(window.graphics, window.id
#if FLOWUI_CONFIG_DEV_MODE
														   ,
														   &devMonitoring.gpuTiming()
#endif
															   )))
		return app_runtime::step<deferred>(RuntimeStep::Pending);
	if (storageSystem && !window.storageFrame)
		storageSystem->collect();
	return app_runtime::step<deferred>(RuntimeStep::Ready);
}

void detail::AppRuntime::RuntimeState::collectRetiredSwapchains(AppWindow& window) {
	requireRendererSuccess(*this,
						   rendererService.collectRetiredTargets(window.graphics, window.id));
}

auto detail::AppRuntime::RuntimeState::beginFrame(WindowId id,
												  const app_runtime::FrameTarget& admitted)
	-> app_runtime::Step<app_runtime::Manifest::mayDeferFrameStart> {
	constexpr bool deferred = app_runtime::Manifest::mayDeferFrameStart;
	requirePlatformThread();
	RuntimeOperationScope operation(runtimeOperationDepth);
	requireGraphicsRunning();
#if FLOWUI_CONFIG_AGENTIC_WORKFLOW
	if (dispatch_flags.has_flag(DispatchFlag::advancing_agentic))
		throw FlowUiException(makeError(ErrorCode::AgenticBusy, ErrorSite::AgenticScenario));
#endif
	AppWindow& window = requireWindow(id);
	if (window.phase != AppWindow::Phase::Idle) {
		throw FlowUiException(
			makeError(ErrorCode::FramePhaseViolation, ErrorSite::AppBeginFrame, id));
	}
	if (activeWindowFrame != InvalidWindowId) {
		throw FlowUiException(
			makeError(ErrorCode::FrameAlreadyActive, ErrorSite::AppBeginFrame, activeWindowFrame));
	}
	if (!rendererService.drawable(window.graphics))
		throw app_runtime::FrameAdmissionUnavailable{};
	if (window.frameNumber == std::numeric_limits<uint64_t>::max()) {
		detail::terminateForFatalError(
			makeError(ErrorCode::FrameNumberSpaceExhausted, ErrorSite::AppBeginFrame, id));
	}
	if constexpr (deferred) {
		validateTarget(window);
		if (admissionPending(*this, window))
			return app_runtime::step<deferred>(RuntimeStep::Pending);
	}
#if FLOWUI_CONFIG_DEV_MODE
	// Release the previous replay only after successful deferred admission.
	window.devReplayCandidate.clearCommands();
	window.devReplayCandidatePending = false;
#endif
	const uint64_t nextFrameNumber = window.frameNumber + 1u;
#if FLOWUI_CONFIG_AGENTIC_WORKFLOW
	window.frameNumber = nextFrameNumber;
	window.agentic_frame = {};
	window.agentic_frame.key = {{}, appTick, nextFrameNumber, window.id};
	window.agentic_frame.begin_ns = devSystems::agentic::monotonic_nanoseconds();
	window.agentic_frame.frame_slot = rendererService.frameSlot(window.graphics);
	window.agentic_frame.width = admitted.target.activeExtent.width;
	window.agentic_frame.height = admitted.target.activeExtent.height;
	window.agentic_frame.internal_window = window.id == devInterface.windowId();
	window.agentic_frame.interrupted = window.flags.has_flag(AppWindow::Flag::framebuffer_resized);
	window.agentic_frame.interrupted = window.agentic_frame.interrupted ||
									   !platformService.isVisible(window.platformState) ||
									   platformService.isMinimized(window.platformState);
#endif

#if FLOWUI_CONFIG_DEV_MODE
	window.timingFrame = devSystems::WindowFrameKey{window.id, nextFrameNumber};
	window.timingAppTick = appTick;
	timingRecorder().setFrameContext(window.timingFrame, window.timingAppTick);
	errorRecorder().setContext(devSystems::DevErrorContext{
		.appTick = window.timingAppTick,
		.frame = window.timingFrame,
		.primaryEntity = window.id,
		.timingTrack = timingRecorder().trackId(),
	});
	devSystems::recordGlobalDevBreadcrumb(kDevFrameBegin, window.id, nextFrameNumber);
	window.frameTotalTiming.begin(timingRecorder(), devSystems::timing_zones::kWindowFrameTotal,
								  devSystems::TimingEntityRef::window(window.id));
#endif
	try {
#if FLOWUI_CONFIG_DEV_MODE
		devSystems::ManualTimingZone beginTiming(timingRecorder(),
												 devSystems::timing_zones::kWindowFrameBegin,
												 devSystems::TimingEntityRef::window(window.id));
#endif
		{
#if FLOWUI_CONFIG_DEV_MODE
			FLOWUI_DEV_TIMING_ZONE_BALANCED(timingRecorder(), devSystems::TimingCategory::Input,
											devSystems::TimingZoneRole::Work,
											"flowui.frame.input_refresh");
#endif
			requireSuccess(platformService.refreshInput(window.platformState));
		}
		const auto now = std::chrono::steady_clock::now();
		double deltaTimeSeconds = 0.0;
		if (window.flags.has_flag(AppWindow::Flag::has_previous_begin_frame_timestamp)) {
			deltaTimeSeconds = std::max(
				0.0,
				std::chrono::duration<double>(now - window.previousBeginFrameTimestamp).count());
		}
		window.previousBeginFrameTimestamp = now;
		window.flags.set_flag(AppWindow::Flag::has_previous_begin_frame_timestamp, true);

		if constexpr (!deferred) {
#if FLOWUI_CONFIG_DEV_MODE
			FLOWUI_DEV_TIMING_ZONE(timingRecorder(), devSystems::TimingCategory::RendererCpu,
								   devSystems::TimingZoneRole::Work, "flowui.renderer.begin_frame");
#endif
			if (admissionPending(*this, window))
				throw app_runtime::FrameAdmissionUnavailable{};
		}
		if (!stillCurrent(window, admitted))
			throw app_runtime::FrameAdmissionUnavailable{};
		{
#if FLOWUI_CONFIG_DEV_MODE
			FLOWUI_DEV_TIMING_ZONE_BALANCED(timingRecorder(), devSystems::TimingCategory::Prepare,
											devSystems::TimingZoneRole::Work,
											"flowui.storage.complete_collect");
#endif

			storageSystem->collect();
		}

#if FLOWUI_CONFIG_DEV_MODE
		if (!window.memory_history_controller)
			window.memory_history_controller =
				std::make_unique<devSystems::interface_elements::DevMemoryHistoryController>();
		window.ui.memory_history_controller_ = window.memory_history_controller.get();
		window.memory_history_controller->begin_frame(window.viewPorts);
		if (!window.timeline_controller)
			window.timeline_controller =
				std::make_unique<devSystems::interface_elements::DevTimelineController>();
		window.ui.timeline_controller_ = window.timeline_controller.get();
		window.timeline_controller->begin_frame(window.viewPorts);
#endif
		const uint32_t frameSlot = rendererService.frameSlot(window.graphics);
		{
#if FLOWUI_CONFIG_DEV_MODE
			FLOWUI_DEV_TIMING_ZONE_BALANCED(timingRecorder(), devSystems::TimingCategory::Prepare,
											devSystems::TimingZoneRole::Work,
											"flowui.viewport.frame_start");
#endif
			requireRendererSuccess(*this,
								   rendererService.beginViewportFrame(window.viewPorts, frameSlot));
		}

		{
#if FLOWUI_CONFIG_DEV_MODE
			FLOWUI_DEV_TIMING_ZONE_BALANCED(timingRecorder(), devSystems::TimingCategory::Prepare,
											devSystems::TimingZoneRole::Work,
											"flowui.storage.begin_frame");
#endif
			window.storageFrame =
				storageSystem->beginFrame(window.id, {
														 .frameSlot = frameSlot,
														 .frameNumber = nextFrameNumber,
													 });
#if FLOWUI_CONFIG_DEV_MODE
			devSystems::recordGlobalDevBreadcrumb(kDevStorageFrameBegin, window.id,
												  window.storageFrame.epoch);
#endif
			window.fontFrameView = fonts.frameView(window.storageFrame);
		}
		window.frameNumber = nextFrameNumber;
		activeWindowFrame = window.id;
		window.phase = AppWindow::Phase::Building;

		{
#if FLOWUI_CONFIG_DEV_MODE
			FLOWUI_DEV_TIMING_ZONE_BALANCED(timingRecorder(), devSystems::TimingCategory::Element,
											devSystems::TimingZoneRole::Work,
											"flowui.element.begin_window_frame");
#endif
			elementManager.beginWindowFrame(window.id, window.storageFrame.epoch);
		}
		{
#if FLOWUI_CONFIG_DEV_MODE
			FLOWUI_DEV_TIMING_ZONE_BALANCED(timingRecorder(), devSystems::TimingCategory::Input,
											devSystems::TimingZoneRole::Work, "flowui.input.drain");
#endif
			window.frameInput =
				requireValue(inputService.frameInput(window.inputState, deltaTimeSeconds));
			if (window.frameInput.droppedTextInputCount != 0u) {
				detail::reportErrorEvent(ErrorEventView{
					.error =
						makeError(ErrorCode::PlatformInputQueueOverflow, ErrorSite::InputQueueEvent,
								  window.id, window.frameInput.droppedTextInputCount),
					.kind = ErrorEventKind::Resolved,
					.resolution = ErrorResolution::Ignored,
				});
			}
		}
		const float inverseClampedUiScale = 1 / std::max(1.0e-6f, window.config.ui.uiScale);
#if FLOWUI_CONFIG_AGENTIC_WORKFLOW
		if (agentic_service) {
			auto selected = agentic_service->select_frame_input(
				window.agentic_frame.key, window.frameInput, window.config.ui.uiScale);
			if (!selected)
				throw FlowUiException(selected.error());
			if (detail::requireApiValue(agentic_service->interaction_controls_window(window.id)))
				window.frameInput = requireValue(
					inputService.overrideFrameInput(window.inputState, window.frameInput));
		}
#endif
		constexpr float kBaseScrollSensitivity = 20.0f;
		const float layoutWidth = admitted.host.logicalExtent.width * inverseClampedUiScale;
		const float layoutHeight = admitted.host.logicalExtent.height * inverseClampedUiScale;
		const auto pixels = admitted.target.activeExtent;
		window.uiToFramebufferScaleX =
			static_cast<float>(pixels.width) / std::max(layoutWidth, 1.0e-6f);
		window.uiToFramebufferScaleY =
			static_cast<float>(pixels.height) / std::max(layoutHeight, 1.0e-6f);

		FrameInput layoutInput = window.frameInput;
		layoutInput.mouseX *= inverseClampedUiScale;
		layoutInput.mouseY *= inverseClampedUiScale;
		layoutInput.scrollX *= inverseClampedUiScale * kBaseScrollSensitivity;
		layoutInput.scrollY *= inverseClampedUiScale * kBaseScrollSensitivity;
		if (layoutInput.shift && layoutInput.scrollY != 0.0f) {
			layoutInput.scrollX += layoutInput.scrollY;
			layoutInput.scrollY = 0.0f;
		}
		bool inspectSuppressesViewportPointer = false;
#if FLOWUI_CONFIG_DEV_MODE
		devTooling.inspect_interaction().set_interface_window(devInterface.windowId());
		if (!devMonitoring.performance_capture().interface_work_suspended()
#if FLOWUI_CONFIG_AGENTIC_WORKFLOW
			&& !(agentic_service && detail::requireApiValue(agentic_service->interaction_controls_window(window.id)))
#endif
		) {
			const bool previouslySuppressed = window.inspect_pointer.consume_until_release;
			const bool mayStartPick = window.inspect_pointer.observed_release &&
				!window.inspect_pointer.previous_down &&
				devTooling.inspect_interaction().eligible_window(window.id);
			devTooling.inspect_interaction().filter_input(window.id, window.ui.devTreeSnapshot(),
														  layoutInput, window.inspect_pointer);
			const bool batchedPick = mayStartPick && devTooling.inspect_interaction().picking() &&
				std::ranges::any_of(window.inputState.pointerEvents(), [](const auto& event) noexcept {
					return event.kind == detail::input::PointerObservationKind::Press &&
						event.primary && event.button == PointerButton::Primary && event.pointer.valid && event.pointer.inside;
				});
			inspectSuppressesViewportPointer = previouslySuppressed ||
				window.inspect_pointer.consume_until_release || batchedPick;
		}
#endif
#if FLOWUI_CONFIG_DEV_MODE
		window.ui.set_dev_evidence_context(appTick, nextFrameNumber);
#if FLOWUI_CONFIG_AGENTIC_WORKFLOW
		if (agentic_service)
			agentic_service->prepare_window_collection(window.id);
#endif
#endif
		window.viewPorts.beginFrameDeclarations(window.storageFrame.epoch);
		window.ui.beginFrame(window.storageFrame, layoutInput, window.fontFrameView, layoutWidth,
							 layoutHeight, inputService.primaryPointerCanceled(window.inputState),
							 &window.inputState, inverseClampedUiScale,
							 inspectSuppressesViewportPointer);
		if (auto* registry = detail::renderer::ViewportManagerAccess::registry(window.viewPorts))
			requireSuccess(registry->viewportInput.begin(
				window.inputState, inverseClampedUiScale, kBaseScrollSensitivity,
				layoutInput.shift, layoutInput.windowFocused,
				inspectSuppressesViewportPointer || window.ui.viewportPrimaryPointerSuppressed(),
				window.ui.viewportSuppressedAnchor()));
#if FLOWUI_CONFIG_DEV_MODE
		if (!devMonitoring.performance_capture().interface_work_suspended() &&
#if FLOWUI_CONFIG_AGENTIC_WORKFLOW
			!(agentic_service && detail::requireApiValue(agentic_service->interaction_controls_window(window.id))) &&
#endif
			devTooling.inspect_interaction().picking() &&
			devTooling.inspect_interaction().eligible_window(window.id) &&
			layoutInput.pointerInside)
			window.ui.requestCursor(CursorType::Crosshair, 255);
#endif
#if FLOWUI_CONFIG_DEV_MODE
		beginTiming.end();
		window.userBuildTiming.begin(timingRecorder(),
									 devSystems::timing_zones::kWindowFrameUserBuild,
									 devSystems::TimingEntityRef::window(window.id));
#endif
	} catch (...) {
		cancelStorageFrame(window
#if FLOWUI_CONFIG_DEV_MODE
						   ,
						   devSystems::TimingRecordFlag::Exception
#endif
		);
		throw;
	}
	return app_runtime::step<deferred>(RuntimeStep::Ready);
}

void detail::AppRuntime::RuntimeState::endFrame(WindowId id,
												const app_runtime::FrameTarget& admitted) {
	requirePlatformThread();
	RuntimeOperationScope operation(runtimeOperationDepth);
	AppWindow& window = requireWindow(id);
	if (activeWindowFrame != id || window.phase != AppWindow::Phase::Building ||
		!window.storageFrame) {
		throw FlowUiException(
			makeError(ErrorCode::FramePhaseViolation, ErrorSite::AppEndFrame, id));
	}
#if FLOWUI_CONFIG_DEV_MODE
	window.userBuildTiming.end();
#endif
	try {
#if FLOWUI_CONFIG_DEV_MODE
		devSystems::ManualTimingZone endTiming(timingRecorder(),
											   devSystems::timing_zones::kWindowFrameEnd,
											   devSystems::TimingEntityRef::window(window.id));
#endif
		window.renderCommands = window.ui.endFrame();
		window.viewPorts.sealFrameDeclarations();
#if FLOWUI_CONFIG_AGENTIC_WORKFLOW
		window.viewPorts.set_agentic_frame_context(window.timingAppTick, window.frameNumber);
		window.agentic_frame.tree_generation =
			window.ui.devTreeSnapshot().frameNumber == window.frameNumber
				? window.ui.devTreeSnapshot().generation
				: 0;
		if (agentic_service) {
			agentic_service->observe_tree(window.id);
			auto image_request = agentic_service->image_request(window.agentic_frame);
			image_request.stamp.logical_to_physical_scale_x = window.uiToFramebufferScaleX;
			image_request.stamp.logical_to_physical_scale_y = window.uiToFramebufferScaleY;
			if (image_request.completed_image) {
				window.agentic_frame.observers =
					window.agentic_frame.observers |
					devSystems::agentic::ObserverActivity::image_readback;
				const auto selected =
					rendererService.beginReadback(window.graphics, window.id, image_request);
				if (!selected)
					window.agentic_frame.interrupted = true;
			}
		}
#endif
#if FLOWUI_CONFIG_DEV_MODE
	if (window.memory_history_controller || window.timeline_controller) {
		FLOWUI_DEV_TIMING_ZONE_BALANCED(timingRecorder(), devSystems::TimingCategory::DevTool,
										devSystems::TimingZoneRole::DevToolWork,
										"flowui.dev.charts.prepare");
		const float textScale = std::max(0.01f, window.config.ui.fontScale) *
								std::max(1.0f, window.config.ui.dpi) / 72.0f;
		if (window.memory_history_controller)
			window.memory_history_controller->prepare(window.fontFrameView, textScale);
		if (window.timeline_controller)
			window.timeline_controller->prepare(window.fontFrameView, textScale);
	}
#endif
		{
#if FLOWUI_CONFIG_DEV_MODE
			FLOWUI_DEV_TIMING_ZONE_BALANCED(timingRecorder(), devSystems::TimingCategory::Prepare,
											devSystems::TimingZoneRole::Work,
											"flowui.viewport.prepare_targets");
#endif
			const auto targetExtent = admitted.target.activeExtent;
			detail::renderer::ViewportManagerAccess::prepareTargets(
				window.viewPorts, window.renderCommands, window.uiToFramebufferScaleX,
				window.uiToFramebufferScaleY,
				{static_cast<float>(targetExtent.width) / window.uiToFramebufferScaleX,
				 static_cast<float>(targetExtent.height) / window.uiToFramebufferScaleY});
		}
#if FLOWUI_CONFIG_DEV_MODE
	{
		FLOWUI_DEV_TIMING_ZONE_BALANCED(timingRecorder(), devSystems::TimingCategory::DevTool,
										devSystems::TimingZoneRole::DevToolWork,
										"flowui.dev.viewport_captures.prepare");
		window.viewPorts.prepare_dev_captures(window.storageFrame);
	}
#endif
#if FLOWUI_CONFIG_ICON_MANAGER
		{
#if FLOWUI_CONFIG_DEV_MODE
			FLOWUI_DEV_TIMING_ZONE_BALANCED(timingRecorder(), devSystems::TimingCategory::Prepare,
											devSystems::TimingZoneRole::Work,
											"flowui.icon.prepare_textures");
#endif
			icons.prepareFrameTextures(window.renderCommands, window.uiToFramebufferScaleX,
									   window.uiToFramebufferScaleY);
		}
#endif
		window.viewPorts.remapRenderCommandsForFrame(window.renderCommands,
													 rendererService.frameSlot(window.graphics));
		requireRendererSuccess(*this, rendererService.prepareCommonViewport(
										  window.graphics, window.viewPorts, window.storageFrame));
	const auto commonTextures = [&] {
#if FLOWUI_CONFIG_DEV_MODE
		FLOWUI_DEV_TIMING_ZONE_BALANCED(timingRecorder(), devSystems::TimingCategory::Prepare,
										devSystems::TimingZoneRole::Work,
										"flowui.viewport.compile_common");
#endif
		return detail::renderer::ViewportManagerAccess::prepareCommon(
			window.viewPorts, window.storageFrame, window.fontFrameView, imageManager,
#if FLOWUI_CONFIG_ICON_MANAGER
			&icons,
#else
			nullptr,
#endif
			&window.uiTextLayoutService);
	}();
#if FLOWUI_CONFIG_DEV_MODE
		if (!devMonitoring.performance_capture().interface_work_suspended() &&
			!window.devReplayRequest.commandIds.empty()) {
		const auto replay = detail::app_runtime::runLocalOperation([&] {
			FLOWUI_DEV_TIMING_ZONE_BALANCED(timingRecorder(), devSystems::TimingCategory::DevTool,
											devSystems::TimingZoneRole::DevToolWork,
											"flowui.dev.replay.freeze");
			window.devReplayCandidate.captureSerial = window.devReplayPacket.captureSerial;
			const auto replayOverrides = captureDevUiReplayPacket(
				window.devReplayRequest, window.renderCommands, window.ui.inputFieldFrameOverrides(),
				window.devReplayCandidate);
			requireSuccess(freezeDevUiReplayPacket(
				window, window.devReplayCandidate, replayOverrides, replayStorageContext));
		}, ErrorSite::ViewportPublish);
		window.devReplayCandidatePending = replay.has_value();
		if (!replay) {
			window.devReplayCandidate.clearCommands();
			if (replay.error().code != ErrorCode::FrameNotReady) {
				window.devReplayRequest = {};
				detail::reportErrorEvent({.error = replay.error(), .kind = ErrorEventKind::Reported});
			}
		}
		}
		window.devOverlay.clear();
		devSystems::tooling::DevOverlaySelectionSpec overlaySelection{};
		if (!devMonitoring.performance_capture().interface_work_suspended()
#if FLOWUI_CONFIG_AGENTIC_WORKFLOW
			&& !(agentic_service &&
				 detail::requireApiValue(agentic_service->interaction_controls_window(window.id)))
#endif
		)
			devTooling.inspect_interaction().finish_frame(window.ui.devTreeSnapshot(),
														  window.inspect_pointer);
		if (!devMonitoring.performance_capture().interface_work_suspended() &&
#if FLOWUI_CONFIG_AGENTIC_WORKFLOW
			!(agentic_service &&
			  detail::requireApiValue(agentic_service->interaction_controls_window(window.id))) &&
#endif
			devTooling.inspect_interaction().eligible_window(window.id) &&
			(devTooling.inspect_interaction().overlay_selection(window.ui.devTreeSnapshot(),
																overlaySelection) ||
			 devTooling.overlaySelection(window.id, overlaySelection))) {
		FLOWUI_DEV_TIMING_ZONE_BALANCED(timingRecorder(), devSystems::TimingCategory::DevTool,
										devSystems::TimingZoneRole::DevToolWork,
										"flowui.dev.overlay.generate");
			const float scaleX = std::max(window.uiToFramebufferScaleX, 1.0e-6f);
			const float scaleY = std::max(window.uiToFramebufferScaleY, 1.0e-6f);
			devTooling.overlays().generateOverlayCommands(
				overlaySelection, window.ui.devTreeSnapshot(),
				static_cast<float>(admitted.target.activeExtent.width) / scaleX,
				static_cast<float>(admitted.target.activeExtent.height) / scaleY, window.devOverlay,
				&window.renderCommands);
		}
#endif
		for (const TextureHandle texture : commonTextures) {
			const std::array uses{storage::useOf(texture)};
			storageSystem->trackUses(window.storageFrame, uses);
		}
		requireRendererSuccess(
			*this, rendererService.encodeCommonViewport(window.viewPorts, window.storageFrame));
		const auto& overrides = window.ui.inputFieldFrameOverrides();
	const auto packetCapacity = [&] {
#if FLOWUI_CONFIG_DEV_MODE
		FLOWUI_DEV_TIMING_ZONE_BALANCED(timingRecorder(), devSystems::TimingCategory::Prepare,
										devSystems::TimingZoneRole::Work,
										"flowui.compiler.measure_packet_capacity");
#endif
		return requireValue(detail::render::measureUiPacketCapacity(window.renderCommands, overrides));
	}();
		size_t resourceCapacity = packetCapacity.resources;
#if FLOWUI_CONFIG_DEV_MODE
		const bool hasSidecar = !window.devOverlay.primitives.empty();
		if (hasSidecar) {
			const size_t sidecarResources =
				requireValue(devTooling.overlays().preparePacketBacking(window.devOverlay));
			if (sidecarResources > std::numeric_limits<size_t>::max() - resourceCapacity)
				throw FlowUiException(makeError(ErrorCode::RendererCapacityExceeded,
												ErrorSite::RendererConvertCommands));
			resourceCapacity += sidecarResources;
		}
#endif
		const size_t bucketCount =
			requireValue(detail::render::packetResourceBucketCount(resourceCapacity));
		storage::ArenaView packetArena =
			storageSystem->frameArena(window.storageFrame, storage::MemoryClass::FrameTransient);
		const detail::render::UiPacketStorage packetStorage{
			.primitives = packetArena.allocateArray<detail::render::RenderPrimitive>(
				packetCapacity.primitives),
			.clipIntervals = packetArena.allocateArray<detail::render::ClipInterval>(
				packetCapacity.clipIntervals),
			.resources =
				packetArena.allocateArray<detail::render::PacketResource>(resourceCapacity),
			.scissorStack =
				packetArena.allocateArray<detail::render::RenderRect>(packetCapacity.scissorDepth),
			.canonicalIndices = packetArena.allocateArray<uint32_t>(bucketCount),
		};
		if (packetStorage.primitives.size() != packetCapacity.primitives ||
			packetStorage.clipIntervals.size() != packetCapacity.clipIntervals ||
			packetStorage.resources.size() != resourceCapacity ||
			packetStorage.scissorStack.size() != packetCapacity.scissorDepth ||
			packetStorage.canonicalIndices.size() != bucketCount)
			throw FlowUiException(
				makeError(ErrorCode::RendererCapacityExceeded, ErrorSite::RendererConvertCommands));
		const float configuredDpi = std::max(1.0f, window.config.ui.dpi);
		float pointsToPixelsScale =
			std::max(0.0f, window.config.ui.fontScale) * (configuredDpi / 72.0f);
		if (pointsToPixelsScale <= 0.0f)
			pointsToPixelsScale = configuredDpi / 72.0f;
		const PixelExtent targetExtent = admitted.target.activeExtent;
		const detail::render::PacketTarget expectedTarget{
			.domainIdentity = window.storageFrame.domainIdentity,
			.window = window.id,
			.frameEpoch = window.storageFrame.epoch,
			.publicationRevision = window.fontFrameView.publicationRevision,
			.extent = targetExtent,
		};
		detail::render::CheckedPacketResources sharedResources(
			expectedTarget, packetStorage.resources, packetStorage.canonicalIndices);
		detail::render::CheckedPacketBuilder uiBuilder(sharedResources, packetStorage.primitives,
													   packetStorage.clipIntervals);
		{
#if FLOWUI_CONFIG_DEV_MODE
			FLOWUI_DEV_TIMING_ZONE(timingRecorder(), devSystems::TimingCategory::RendererCpu,
								   devSystems::TimingZoneRole::Work,
								   "flowui.compiler.compile_packet");
#endif
			(void)requireValue(detail::render::emitUiPacket(
				window.renderCommands, overrides, &window.fontFrameView, window.uiTextLayoutService,
				pointsToPixelsScale, std::max(window.uiToFramebufferScaleX, 1.0e-6f),
				std::max(window.uiToFramebufferScaleY, 1.0e-6f), packetStorage.scissorStack,
				uiBuilder));
		}
#if FLOWUI_CONFIG_DEV_MODE
		detail::render::CheckedPacketBuilder sidecarBuilder(
			sharedResources, window.devOverlay.compiledPrimitives, window.devOverlay.clipIntervals);
	if (hasSidecar) {
		FLOWUI_DEV_TIMING_ZONE_BALANCED(timingRecorder(), devSystems::TimingCategory::DevTool,
										devSystems::TimingZoneRole::DevToolWork,
										"flowui.dev.overlay.compile");
			requireSuccess(devTooling.overlays().emitPacket(
				window.devOverlay, window.fontFrameView, pointsToPixelsScale,
				std::max(window.uiToFramebufferScaleX, 1.0e-6f),
				std::max(window.uiToFramebufferScaleY, 1.0e-6f), sidecarBuilder));
	}
#endif
		requireSuccess(sharedResources.seal());
		const auto uiPacket = requireValue(uiBuilder.finish());
#if FLOWUI_CONFIG_DEV_MODE && FLOWUI_CONFIG_DEV_MEMORY_LEVEL >= 2
		window.packetResourceCount = sharedResources.resourceCount();
		window.packetResourceCapacity = resourceCapacity;
		window.packetResourceBuckets = bucketCount;
#endif
		std::array<detail::render::FinalizedRenderPacket, 2> layers{uiPacket, uiPacket};
		size_t layerCount = 1u;
#if FLOWUI_CONFIG_DEV_MODE
		if (hasSidecar) {
			window.devOverlay.packet = requireValue(sidecarBuilder.finish());
			layers[layerCount++] = *window.devOverlay.packet;
		}
#endif
		window.preparedUi = requireRendererValue(
			*this, rendererService.prepare(
					   window.graphics, window.viewPorts, window.storageFrame, expectedTarget,
					   detail::render::RenderInput{std::span(layers).first(layerCount)}
#if FLOWUI_CONFIG_DEV_MODE
					   ,
					   &timingRecorder()
#endif
						   ));
		{
#if FLOWUI_CONFIG_DEV_MODE
			FLOWUI_DEV_TIMING_ZONE_BALANCED(timingRecorder(), devSystems::TimingCategory::Prepare,
											devSystems::TimingZoneRole::Work,
										"flowui.storage.read_lease");
#endif
			window.storageReadLease = window.preparedUi.readLease();
#if FLOWUI_CONFIG_DEV_MODE
			devSystems::recordGlobalDevBreadcrumb(kDevStorageFrameSeal, window.id,
												  window.storageFrame.epoch);
#endif
		}
		{
#if FLOWUI_CONFIG_DEV_MODE
			FLOWUI_DEV_TIMING_ZONE_BALANCED(timingRecorder(), devSystems::TimingCategory::Element,
											devSystems::TimingZoneRole::Work,
											"flowui.element.commit_window_frame");
#endif
			elementManager.commitWindowFrame(window.id, window.storageFrame.epoch);
		}
		window.phase = AppWindow::Phase::Prepared;
#if FLOWUI_CONFIG_AGENTIC_WORKFLOW
		if (agentic_service)
			agentic_service->observe_interaction(window.agentic_frame.key);
#endif
#if FLOWUI_CONFIG_DEV_MODE
		endTiming.end();
		window.preparedGapTiming.begin(timingRecorder(),
									   devSystems::timing_zones::kWindowFramePreparedGap,
									   devSystems::TimingEntityRef::window(window.id));
#endif
	} catch (...) {
		cancelStorageFrame(window
#if FLOWUI_CONFIG_DEV_MODE
						   ,
						   devSystems::TimingRecordFlag::Exception
#endif
		);
		throw;
	}
}

detail::WindowFrameOutcome
detail::AppRuntime::RuntimeState::drawFrame(WindowId id, AppRuntime& runtime,
											const app_runtime::FrameTarget& admitted) {
	requirePlatformThread();
	RuntimeOperationScope operation(runtimeOperationDepth);
	AppWindow& window = requireWindow(id);
	if (activeWindowFrame != id || window.phase != AppWindow::Phase::Prepared) {
		throw FlowUiException(
			makeError(ErrorCode::FramePhaseViolation, ErrorSite::AppDrawFrame, id));
	}
#if FLOWUI_CONFIG_DEV_MODE
	window.preparedGapTiming.end();
#endif
	WindowFrameExitGuard frameExit(rendererService, window, activeWindowFrame
#if FLOWUI_CONFIG_DEV_MODE
								   ,
								   timingRecorder(), errorRecorder()
#endif
#if FLOWUI_CONFIG_AGENTIC_WORKFLOW
														 ,
								   agentic_service.get(), &rendererService
#endif
	);
#if FLOWUI_CONFIG_DEV_MODE
	devSystems::ManualTimingZone drawTiming(timingRecorder(),
											devSystems::timing_zones::kWindowFrameDraw,
											devSystems::TimingEntityRef::window(window.id));
#endif
	if (!rendererService.drawable(window.graphics)) {
#if FLOWUI_CONFIG_DEV_MODE
		drawTiming.end(devSystems::TimingRecordFlag::Minimized);
		frameExit.setTimingResult(devSystems::TimingRecordFlag::Minimized);
#endif
		requireSuccess(tryCancelStorageFrame(window));
		return WindowFrameOutcome::Deferred;
	}
	if (!window.storageReadLease) {
		detail::terminateForFatalError(
			makeError(ErrorCode::PreparedFrameStale, ErrorSite::AppDrawFrame, id));
	}
	if (window.preparedUi.epoch == 0 ||
		window.preparedUi.epoch != window.storageReadLease.frame.epoch) {
		detail::terminateForFatalError(
			makeError(ErrorCode::PreparedFrameStale, ErrorSite::AppDrawFrame, id));
	}
	if (runtime.stopRequested_ || window.closeRequested) {
		requireSuccess(tryCancelStorageFrame(window));
		return WindowFrameOutcome::Skipped;
	}
	bool current;
	{
#if FLOWUI_CONFIG_DEV_MODE
		FLOWUI_DEV_TIMING_ZONE_BALANCED(timingRecorder(), devSystems::TimingCategory::RendererCpu,
										devSystems::TimingZoneRole::Work,
										"flowui.swapchain.resize_check");
#endif
		current = stillCurrent(window, admitted);
	}
	if (!current) {
#if FLOWUI_CONFIG_DEV_MODE
		const auto result =
			devSystems::TimingRecordFlag::Canceled | devSystems::TimingRecordFlag::OutOfDate;
		drawTiming.end(result);
		frameExit.setTimingResult(result);
#endif
		requireSuccess(tryCancelStorageFrame(window
#if FLOWUI_CONFIG_DEV_MODE
											 ,
											 result
#endif
											 ));
		detail::reportErrorEvent(ErrorEventView{
			.error =
				makeError(ErrorCode::RendererTargetOutOfDate, ErrorSite::AppRecreateWindow, id),
			.kind = ErrorEventKind::Resolved,
			.resolution = ErrorResolution::Skipped,
		});
		return WindowFrameOutcome::Skipped;
	}

	const auto acquired =
		requireRendererValue(*this, rendererService.acquireFrame(window.graphics, id));
	if (acquired.state == detail::renderer::FrameAcquisitionState::Pending ||
		acquired.state == detail::renderer::FrameAcquisitionState::Skipped) {
#if FLOWUI_CONFIG_DEV_MODE
		drawTiming.end(devSystems::TimingRecordFlag::Canceled);
		frameExit.setTimingResult(devSystems::TimingRecordFlag::Canceled);
#endif
		requireSuccess(tryCancelStorageFrame(window));
		return WindowFrameOutcome::Deferred;
	}

	if (acquired.state == detail::renderer::FrameAcquisitionState::OutOfDate) {
		window.flags.set_flag(AppWindow::Flag::framebuffer_resized, true);
#if FLOWUI_CONFIG_DEV_MODE
		const auto result =
			devSystems::TimingRecordFlag::Canceled | devSystems::TimingRecordFlag::OutOfDate;
		drawTiming.end(result);
		frameExit.setTimingResult(result);
#endif
		requireSuccess(tryCancelStorageFrame(window));
		const bool recreated =
			reconcileTarget(window, platformService.hostTargetSnapshot(window.platformState));
		detail::reportErrorEvent(ErrorEventView{
			.error = makeError(ErrorCode::RendererTargetOutOfDate, ErrorSite::AppAcquireFrame, id,
							   0u, acquired.nativeDiagnostic),
			.kind = ErrorEventKind::Resolved,
			.resolution = recreated ? ErrorResolution::RecreatedWindow : ErrorResolution::Skipped,
		});
		return WindowFrameOutcome::Deferred;
	}
	frameExit.acquiredNativeImage();
	if ((acquired.state != detail::renderer::FrameAcquisitionState::Ready &&
		 acquired.state != detail::renderer::FrameAcquisitionState::Suboptimal) ||
		!acquired)
		throw FlowUiException(
			makeError(ErrorCode::RendererConfigurationInvalid, ErrorSite::AppAcquireFrame, id));

	const std::uint32_t swapchainImageIndex = acquired.imageIndex;
	const bool acquiredSuboptimalSwapchain =
		acquired.state == detail::renderer::FrameAcquisitionState::Suboptimal;

	const auto cancelStaleAcquisition = [&] {
		if (!runtime.stopRequested_ && !window.closeRequested && stillCurrent(window, admitted))
			return false;
		requireSuccess(tryCancelStorageFrame(window));
		frameExit.canceledUnsubmittedAcquisition();
		// Returning an acquired image can itself require a fresh configuration.
		window.flags.set_flag(AppWindow::Flag::framebuffer_resized);
		return true;
	};
	if (cancelStaleAcquisition())
		return WindowFrameOutcome::Skipped;
	auto recording = rendererService.recordFrame(
		window.graphics, id, swapchainImageIndex, window.preparedUi, window.viewPorts
#if FLOWUI_CONFIG_DEV_MODE
		,
		devMonitoring, window.timingFrame, window.timingAppTick
#endif
	);
	if (!recording) {
		// Resolve the acquired capability before stack unwinding can discard its cleanup result.
		const auto canceled =
			rendererService.cancelFrame(window.graphics, window.storageFrame, window.viewPorts);
		if (canceled) {
			frameExit.canceledUnsubmittedAcquisition();
			window.flags.set_flag(AppWindow::Flag::framebuffer_resized, true);
		} else {
			stopWindowRendering(window);
			detail::reportErrorEvent(
				ErrorEventView{.error = canceled.error(), .kind = ErrorEventKind::Reported});
		}
	}
	const auto recorded = requireRendererValue(*this, std::move(recording));
#if FLOWUI_CONFIG_AGENTIC_WORKFLOW
	window.agentic_frame.interrupted =
		window.agentic_frame.interrupted || recorded.observationInterrupted;
#endif
	// Recording may invoke application code.
	if (cancelStaleAcquisition())
		return WindowFrameOutcome::Skipped;
	auto accepted = [&]() {
#if FLOWUI_CONFIG_DEV_MODE
		FLOWUI_DEV_TIMING_ZONE(timingRecorder(), devSystems::TimingCategory::RendererCpu,
							   devSystems::TimingZoneRole::Work, "flowui.renderer.submit_frame");
#endif
#if FLOWUI_CONFIG_AGENTIC_WORKFLOW
		rendererService.quarantineReadback(window.graphics, window.id);
#endif
		auto submitted = rendererService.submit(window.graphics, std::move(window.preparedUi),
												swapchainImageIndex);
		if (!submitted) {
			if (rendererService.runtimeSnapshot().state ==
				detail::renderer::RendererDomainState::Lost) {
				sharedGraphicsFailure = submitted.error();
				for (auto& [windowId, affectedWindow] : windows)
					stopWindowRendering(*affectedWindow);
			} else {
				stopWindowRendering(window);
			}
			throw FlowUiException(submitted.error());
		}
		return std::move(*submitted);
	}();
	const auto submittedFrame = window.storageFrame;
	window.lastSubmissionSerial = std::max(window.lastSubmissionSerial, accepted.receipt.serial);
	++window.acceptedVisibleFrames;
	window.preparedUi = {};
	window.storageReadLease = {};
#if FLOWUI_CONFIG_DEV_MODE
	window.devOverlay.packet.reset();
#endif
	window.storageFrame = {};
	{
		window.viewPorts.commitFrameLayouts(submittedFrame.epoch);
		if (auto* registry = detail::renderer::ViewportManagerAccess::registry(window.viewPorts))
			registry->viewportInput.commit();
		detail::renderer::ViewportManagerAccess::commitProduction(
			window.viewPorts, submittedFrame.epoch, accepted.receipt);
#if FLOWUI_CONFIG_DEV_MODE
		if (window.devReplayCandidatePending) {
			std::swap(window.devReplayPacket, window.devReplayCandidate);
			window.devReplayPacket.rebindPayloads();
			window.devReplayCandidatePending = false;
			window.devReplayRequest = {};
		}
		window.viewPorts.mark_dev_captures_submitted(accepted.receipt.serial);
#endif
#if FLOWUI_CONFIG_AGENTIC_WORKFLOW
		window.viewPorts.mark_agentic_submitted(accepted.receipt.serial);
		window.agentic_frame.submitted = true;
		window.agentic_frame.submission_serial = accepted.receipt.serial;
		window.agentic_frame.submit_ns = devSystems::agentic::monotonic_nanoseconds();
		window.agentic_frame.device_id = rendererService.runtimeSnapshot().domainIdentity;
		window.agentic_frame.queue_id =
			static_cast<std::uint64_t>(accepted.receipt.completionLane) + 1u;
#endif
#if FLOWUI_CONFIG_DEV_MODE
		requireRendererSuccess(*this, rendererService.markObservationSubmitted(
										  window.graphics, accepted.receipt, devMonitoring));
#endif
	}
#if FLOWUI_CONFIG_DEV_MODE
	if (window.memory_history_controller)
		window.memory_history_controller->submitted();
	if (window.timeline_controller)
		window.timeline_controller->submitted();
#endif

	detail::renderer::PresentationResult presentResult{};
	{
#if FLOWUI_CONFIG_DEV_MODE
		FLOWUI_DEV_TIMING_ZONE(timingRecorder(), devSystems::TimingCategory::RendererCpu,
							   devSystems::TimingZoneRole::Work, "flowui.renderer.present_frame");
#endif
		if (runtime.beforePresent_)
			runtime.beforePresent_(runtime, id);
		const auto presented = rendererService.present(window.graphics, std::move(accepted.output));
		if (!presented) {
			observeRendererFailure(*this, presented.error());
			stopWindowRendering(window);
			throw FlowUiException(presented.error());
		}
		presentResult = *presented;
		if (presentResult.state == renderer::PresentationState::Presented ||
			presentResult.state == renderer::PresentationState::Suboptimal)
			++window.presentedVisibleFrames;
#if FLOWUI_CONFIG_AGENTIC_WORKFLOW
		window.agentic_frame.present_ns = devSystems::agentic::monotonic_nanoseconds();
		window.agentic_frame.presented =
			presented->state == detail::renderer::PresentationState::Presented ||
			presented->state == detail::renderer::PresentationState::Suboptimal;
		window.agentic_frame.interrupted =
			window.agentic_frame.interrupted ||
			presented->state != detail::renderer::PresentationState::Presented;
#endif
	}
	if (presentResult.state != detail::renderer::PresentationState::Presented &&
		presentResult.state != detail::renderer::PresentationState::Suboptimal &&
		presentResult.state != detail::renderer::PresentationState::OutOfDate &&
		presentResult.state != detail::renderer::PresentationState::Pending)
		throw FlowUiException(
			makeError(ErrorCode::RendererConfigurationInvalid, ErrorSite::AppPresent, id));
	if (presentResult.state == detail::renderer::PresentationState::Pending) {
		window.presentations[window.pendingPresentationCount++] = {
			accepted.receipt, admitted.domain.domainIdentity, admitted.domain.deviceEpoch,
			admitted.target.targetGeneration};
		pendingMaintenance = true;
		if (acquiredSuboptimalSwapchain)
			window.flags.set_flag(AppWindow::Flag::framebuffer_resized, true);
	} else if (presentResult.state == detail::renderer::PresentationState::Suboptimal ||
			   presentResult.state == detail::renderer::PresentationState::OutOfDate ||
			   acquiredSuboptimalSwapchain ||
			   window.flags.has_flag(AppWindow::Flag::framebuffer_resized)) {
		window.flags.set_flag(AppWindow::Flag::framebuffer_resized, true);
		const bool recreated =
			reconcileTarget(window, platformService.hostTargetSnapshot(window.platformState));
		const std::uint32_t observedResult =
			presentResult.state != detail::renderer::PresentationState::Presented
				? presentResult.nativeDiagnostic
				: acquired.nativeDiagnostic;
		detail::reportErrorEvent(ErrorEventView{
			.error = makeError(ErrorCode::RendererTargetOutOfDate, ErrorSite::AppPresent, id, 0u,
							   static_cast<std::uint32_t>(observedResult)),
			.kind = ErrorEventKind::Resolved,
			.resolution = recreated ? ErrorResolution::RecreatedWindow : ErrorResolution::Skipped,
		});
	}

	requireRendererSuccess(*this, rendererService.advanceFrame(window.graphics));
#if FLOWUI_CONFIG_DEV_MODE
	drawTiming.end();
	window.frameTotalTiming.end();
	window.timingFrame = {};
	window.timingAppTick = 0u;
	timingRecorder().clearFrameContext();
	frameExit.setTimingResult(devSystems::TimingRecordFlag::Completed);
#endif
	return WindowFrameOutcome::Submitted;
}

auto detail::AppRuntime::RuntimeState::sampleTarget(const AppWindow& window) const noexcept
	-> app_runtime::FrameTarget {
	return {platformService.hostTargetSnapshot(window.platformState),
			rendererService.targetSnapshot(window.graphics), rendererService.runtimeSnapshot()};
}

bool detail::AppRuntime::RuntimeState::canPresent(
	const AppWindow& window, const app_runtime::FrameTarget& frame) const noexcept {
	return !window.targetPending && !window.flags.has_flag(AppWindow::Flag::framebuffer_resized) &&
		   app_runtime::ready(window, frame) && frame.host == window.observedHost &&
		   frame.host.drawableExtent == window.observedFramebufferExtent &&
		   rendererService.drawable(window.graphics) &&
		   !platformService.shouldClose(window.platformState);
}

bool detail::AppRuntime::RuntimeState::stillCurrent(
	AppWindow& window, const app_runtime::FrameTarget& admitted) const noexcept {
	const auto now = sampleTarget(window);
	if (!app_runtime::usable(now.host)) {
		window.observedHost = now.host;
		window.flags.set_flag(AppWindow::Flag::framebuffer_resized);
	}
	return canPresent(window, now) && now.host == admitted.host &&
		   app_runtime::sameGraphicsLifetime(admitted, now) &&
		   admitted.target.activeExtent == now.target.activeExtent;
}

bool detail::AppRuntime::RuntimeState::reconcileTarget(AppWindow& window,
													   const platform::HostTargetSnapshot& host) {
	using Flag = AppWindow::Flag;
	using Availability = renderer::TargetAvailability;
	if (host.identity != window.observedTarget || host.identity.window != window.id)
		throw FlowUiException(makeError(ErrorCode::RendererGenerationStale,
										ErrorSite::WindowSurfaceCreate, window.id));
	const bool restoring = !app_runtime::usable(window.observedHost);
	window.observedHost = host;
	if (!app_runtime::usable(host)) {
		window.flags.set_flag(Flag::framebuffer_resized);
		window.targetPending = false;
		return false;
	}

	const auto extent = host.drawableExtent;
	const bool request = restoring || window.flags.has_flag(Flag::framebuffer_resized) ||
						 extent != window.observedFramebufferExtent;
	if (restoring || window.flags.has_flag(Flag::framebuffer_resized))
		validateTarget(window);
	if (request) {
#if FLOWUI_CONFIG_DEV_MODE
		FLOWUI_DEV_TIMING_ZONE_ENTITY(timingRecorder(), devSystems::TimingCategory::Lifecycle,
									  devSystems::TimingZoneRole::Work,
									  "flowui.window.recreate_swapchain",
									  devSystems::TimingEntityRef::window(window.id));
#endif
		const auto configured = rendererService.requestTargetConfiguration(
			window.graphics, window.id, window.config.native, window.config.renderer, extent,
			window.lastSubmissionSerial
#if FLOWUI_CONFIG_DEV_MODE
			,
			&devMonitoring.gpuTiming()
#endif
		);
		if (!configured) {
			observeRendererFailure(*this, configured.error());
			platformService.setShouldClose(window.platformState, true);
			throw FlowUiException(configured.error());
		}
		window.observedFramebufferExtent = extent;
		window.flags.clear_flag(Flag::framebuffer_resized);
		window.targetPending = !*configured;
		if (!window.storageFrame)
			storageSystem->collect();
	}

	const app_runtime::FrameTarget current{host, rendererService.targetSnapshot(window.graphics),
										   rendererService.runtimeSnapshot()};
	if (current.domain.state != renderer::RendererDomainState::Ready)
		requireGraphicsRunning();
	if (current.target.deviceEpoch != current.domain.deviceEpoch ||
		current.target.requestedExtent != extent ||
		current.target.availability == Availability::Lost ||
		current.target.availability == Availability::Closing)
		throw FlowUiException(
			makeError(ErrorCode::RendererGenerationStale, ErrorSite::AppRecreateWindow, window.id));
	// A pending request owns its retry. Never promote retained backing on the issuing turn.
	if (request && window.targetPending) {
		pendingMaintenance = true;
		return false;
	}
	if (app_runtime::ready(window, current)) {
		window.targetPending = false;
		return true;
	}
	if (current.target.availability == Availability::Ready || request)
		throw FlowUiException(makeError(ErrorCode::RendererConfigurationInvalid,
										ErrorSite::AppRecreateWindow, window.id));
	if (!window.targetPending)
		window.flags.set_flag(Flag::framebuffer_resized);
	pendingMaintenance = true;
	return false;
}

auto detail::AppRuntime::RuntimeState::destroyWindow(WindowId id)
	-> app_runtime::Step<app_runtime::Manifest::mayDeferWindowDrain> {
	constexpr bool deferred = app_runtime::Manifest::mayDeferWindowDrain;
	requirePlatformThread();
	RuntimeOperationScope operation(runtimeOperationDepth);
	const auto found = windows.find(id);
	if (id == InvalidWindowId || found == windows.end() || !found->second ||
		found->second->phase == AppWindow::Phase::Initializing) {
		throw FlowUiException(makeError(ErrorCode::InvalidWindowId, ErrorSite::AppDestroyWindow, id));
	}
	if (activeWindowFrame != InvalidWindowId && activeWindowFrame != id) {
		throw FlowUiException(makeError(ErrorCode::FrameAlreadyActive, ErrorSite::AppDestroyWindow,
										activeWindowFrame));
	}
	// Device loss has shared scope. Only whole-app teardown may retire that device.
	requireGraphicsRunning();
	AppWindow& window = *found->second;
#if FLOWUI_CONFIG_DEV_MODE
	FLOWUI_DEV_TIMING_ZONE_ENTITY(timingRecorder(), devSystems::TimingCategory::Lifecycle,
		devSystems::TimingZoneRole::Work, "flowui.window.destroy",
		devSystems::TimingEntityRef::window(id));
#endif
	window.phase = AppWindow::Phase::Closing;
	if (window.closeStage == AppWindow::CloseStage::Begin) {
#if FLOWUI_CONFIG_DEV_MODE && FLOWUI_CONFIG_DEV_MEMORY_LEVEL >= 2
		unregisterWindowMemoryProbe(window);
#endif
		if (activeWindowFrame == id)
			requireSuccess(tryCancelStorageFrame(window));
		std::erase_if(pending_window_operations,
			[id](const PendingWindowOperation& pending) { return pending.window_id == id; });
#if FLOWUI_CONFIG_DEV_MODE
		devTooling.inspect_interaction().remove_window(id);
		devTooling.clearOverlaySelection(id);
		devTooling.overrides().release_window(id);
#endif
		quiesceWindowPlatform(window);
		window.closeStage = AppWindow::CloseStage::Draining;
#if FLOWUI_CONFIG_DEV_MODE
		// Suspension already drained this target and blocked all further frame admissions.
		if (window.dev_suspended)
			window.closeStage = AppWindow::CloseStage::Drained;
#endif
	}
	if (window.closeStage == AppWindow::CloseStage::Draining) {
		if (app_runtime::pendingOperation([&] { return drainWindowGraphics(window); }))
			return app_runtime::step<deferred>(RuntimeStep::Pending);
		window.closeStage = AppWindow::CloseStage::Drained;
	}
	if (window.closeStage == AppWindow::CloseStage::Drained) {
		collectRetiredSwapchains(window);
		window.closeStage = AppWindow::CloseStage::GraphicsDrained;
	}
	if (window.closeStage == AppWindow::CloseStage::GraphicsDrained) {
#if FLOWUI_CONFIG_DEV_MODE
		if (window.memory_history_controller) {
			window.memory_history_controller->destroy_drained();
			window.memory_history_controller.reset();
		}
		if (window.timeline_controller) {
			window.timeline_controller->destroy_drained();
			window.timeline_controller.reset();
		}
#endif
		window.uiTextLayoutService.clear();
		requireRendererSuccess(*this, rendererService.destroyViewportManager(window.viewPorts));
		window.flags.clear_flag(AppWindow::Flag::viewport_started);
		window.closeStage = AppWindow::CloseStage::ViewportReleased;
	}
	if (window.closeStage == AppWindow::CloseStage::ViewportReleased) {
		requireSuccess(
			rendererService.releaseWindow(window.graphics, id, window.lastSubmissionSerial));
		window.flags.clear_flag(AppWindow::Flag::graphics_started);
		elementManager.destroyWindow(id);
		window.ui.destroyStorage();
		window.releaseStage = AppWindow::ReleaseStage::Released;
		window.fontFrameView = {};
		window.closeStage = AppWindow::CloseStage::WindowResourcesReleased;
	}
	if (window.flags.has_flag(AppWindow::Flag::storage_registered)) {
		storageSystem->unregisterWindow(id, window.lastSubmissionSerial);
		window.flags.set_flag(AppWindow::Flag::storage_registered, false);
	}
	storageSystem->collect();
	platformService.shutdownWindow(window.platformState);
	auto retired = std::move(found->second);
	windows.erase(found);
	std::erase(dispatch_order, id);
	if (mainWindowId == id)
		mainWindowId = InvalidWindowId;
	return app_runtime::step<deferred>(RuntimeStep::Ready);
}

namespace {

template <bool deferred>
[[nodiscard]] detail::renderer::ReleaseResult<deferred> pendingRelease() noexcept {
	if constexpr (deferred)
		return detail::renderer::TerminalReleaseProgress{
			detail::renderer::TerminalReleasePending{}};
	else
		return unexpectedError(
			makeError(ErrorCode::InternalInvariantBroken, ErrorSite::AppDestroyWindow));
}

template <bool deferred, class Proof>
[[nodiscard]] detail::renderer::ReleaseResult<deferred> forwardProof(Proof&& proof) noexcept {
	if constexpr (deferred && std::same_as<Proof, detail::renderer::TerminalReleasePermit>)
		return detail::renderer::TerminalReleaseProgress{
			std::in_place_type<detail::renderer::TerminalReleasePermit>, std::move(proof)};
	else
		return std::move(proof);
}

template <class Proof>
[[nodiscard]] detail::renderer::TerminalReleasePermit* releasePermit(Proof& proof) noexcept {
	if constexpr (std::same_as<Proof, detail::renderer::TerminalReleasePermit>)
		return &proof;
	else
		return std::get_if<detail::renderer::TerminalReleasePermit>(&proof);
}

} // namespace

auto detail::AppRuntime::RuntimeState::cancelWindowConstruction(AppWindow& window) noexcept
	-> StepResult<app_runtime::Manifest::mayDeferWindowCancel> {
	return [&window]<class Renderer>(
			   Renderer& service) -> StepResult<Renderer::Manifest::mayDeferWindowCancel> {
		if constexpr (Renderer::Manifest::mayDeferWindowAttach ||
					  Renderer::Manifest::mayDeferWindowCreation ||
					  Renderer::Manifest::mayDeferViewportInitialization) {
			if (window.flags.has_flag(AppWindow::Flag::partial_graphics)) {
				const auto canceled =
					service.cancelWindowInitialization(window.graphics, window.id);
				if (!canceled || isPending(canceled))
					return canceled;
				window.flags.clear_flag(AppWindow::Flag::partial_graphics);
			}
		}
		return app_runtime::completedStep<Renderer::Manifest::mayDeferWindowCancel>();
	}(rendererService);
}

auto detail::AppRuntime::RuntimeState::prepareCleanup() noexcept
	-> renderer::ReleaseResult<app_runtime::preparationMayDefer> try {
	if (std::this_thread::get_id() != platformThread)
		return unexpectedError(
			makeError(ErrorCode::WrongThread, ErrorSite::AppRequirePlatformThread));
	bool callbackActive = false;
#if FLOWUI_CONFIG_AGENTIC_WORKFLOW
	callbackActive |= dispatch_flags.has_flag(DispatchFlag::advancing_agentic);
#endif
	if (cleanupEntered || runtimeOperationDepth != 0 || callbackActive ||
		cleanupPhase == CleanupPhase::Disposing || cleanupPhase == CleanupPhase::Destroyed)
		return unexpectedError(
			makeError(ErrorCode::FramePhaseViolation, ErrorSite::AppDestroyWindow));
	cleanupEntered = true;
	struct Exit {
		bool& entered;
		~Exit() { entered = false; }
	} exit{cleanupEntered};
#if FLOWUI_CONFIG_DEV_MODE && FLOWUI_CONFIG_DEV_TIMING_LEVEL >= 1
	devSystems::CpuTimingZone shutdownTiming(timingRecorder(), kShutdownPrepareTiming, {},
		devSystems::TimingDescriptorPolicy::PreparedOnly);
#endif
	if (cleanupPhase == CleanupPhase::Running) {
		rendererService.beginShutdown();
		cleanupPhase = CleanupPhase::AdmissionStopped;
	}
	if (cleanupPhase == CleanupPhase::AdmissionStopped) {
#if FLOWUI_CONFIG_AGENTIC_WORKFLOW
		Status stopped;
		if (agentic_service) {
			stopped = agentic_service->stop_admission();
			if (!stopped && !agentic_service->admissionQuiescent())
				return unexpectedError(stopped.error());
		}
#endif
#if FLOWUI_CONFIG_DEV_MODE
		if (replayStorageContext) {
			const std::lock_guard lock(replayStorageContext->mutex);
			replayStorageContext->storage = nullptr;
		}
#endif
		cleanupPhase = CleanupPhase::Windows;
#if FLOWUI_CONFIG_AGENTIC_WORKFLOW
		if (!stopped)
			return unexpectedError(stopped.error());
#endif
	}
	if (cleanupPhase == CleanupPhase::Windows) {
		const auto stopWindow =
			[this](AppWindow& window) -> StepResult<app_runtime::Manifest::mayDeferWindowCancel> {
			if (window.releaseStage == AppWindow::ReleaseStage::Active) {
				window.phase = AppWindow::Phase::Closing;
				quiesceWindowPlatform(window);
				const auto canceled = cancelWindowConstruction(window);
				if (!canceled || isPending(canceled))
					return canceled;
				if (window.flags.has_flag(AppWindow::Flag::storage_registered)) {
					const auto returned = tryCancelStorageFrame(window);
					if (!returned)
						return unexpectedError(returned.error());
				}
				window.releaseStage = AppWindow::ReleaseStage::Quiesced;
				++cleanupProgress;
			}
			return app_runtime::completedStep<app_runtime::Manifest::mayDeferWindowCancel>();
		};
		for (auto& [windowId, window] : windows) {
			const auto stopped = stopWindow(*window);
			if (!stopped)
				return unexpectedError(stopped.error());
			if (isPending(stopped))
				return pendingRelease<app_runtime::preparationMayDefer>();
		}
		if (pendingWindow) {
			const auto stopped = stopWindow(*pendingWindow);
			if (!stopped)
				return unexpectedError(stopped.error());
			if (isPending(stopped))
				return pendingRelease<app_runtime::preparationMayDefer>();
		}
		cleanupPhase = CleanupPhase::Storage;
	}
	if (cleanupPhase == CleanupPhase::Storage) {
		if (storageSystem) {
			const auto quiesced = storageSystem->quiesceForTerminalRelease();
			if (!quiesced)
				return unexpectedError(quiesced.error());
			if (isPending(quiesced))
				return pendingRelease<app_runtime::preparationMayDefer>();
		}
		cleanupPhase = CleanupPhase::Proof;
	}
	auto prepared = rendererService.prepareTerminalRelease();
	if (!prepared)
		return unexpectedError(prepared.error());
	const auto* permit = releasePermit(*prepared);
	if (!permit) {
		collectRendererReports();
		return pendingRelease<app_runtime::preparationMayDefer>();
	}
	if (!*permit)
		return unexpectedError(
			makeError(ErrorCode::InternalInvariantBroken, ErrorSite::AppDestroyWindow));
	cleanupPhase = CleanupPhase::Prepared;
	return forwardProof<app_runtime::preparationMayDefer>(std::move(*prepared));
} catch (...) {
	cleanupEntered = false;
	return unexpectedError(detail::currentExceptionError(ErrorSite::AppDestroyWindow));
}

Status detail::AppRuntime::RuntimeState::disposeCleanup() noexcept try {
	if (std::this_thread::get_id() != platformThread)
		return unexpectedError(
			makeError(ErrorCode::WrongThread, ErrorSite::AppRequirePlatformThread));
	if (cleanupEntered)
		return unexpectedError(
			makeError(ErrorCode::FramePhaseViolation, ErrorSite::AppDestroyWindow));
	if (cleanupPhase == CleanupPhase::Destroyed)
		return {};
	cleanupEntered = true;
	struct Exit {
		bool& entered;
		~Exit() { entered = false; }
	} exit{cleanupEntered};
#if FLOWUI_CONFIG_DEV_MODE && FLOWUI_CONFIG_DEV_TIMING_LEVEL >= 1
	devSystems::ManualTimingZone shutdownTiming(timingRecorder(), kShutdownDisposeTiming, {},
		devSystems::TimingDescriptorPolicy::PreparedOnly);
#endif
	if (cleanupPhase != CleanupPhase::Disposing)
		return unexpectedError(
			makeError(ErrorCode::FramePhaseViolation, ErrorSite::AppDestroyWindow));
	if (disposalStage == DisposalStage::Reports) {
		collectRendererReports(true);
		disposalStage = DisposalStage::StorageEntry;
	}
	if (disposalStage == DisposalStage::StorageEntry) {
		if (storageSystem) {
			auto access = rendererService.terminalDisposalAccess();
			if (!access)
				return unexpectedError(access.error());
			if (const auto begun = storageSystem->beginTerminalDisposal(*access); !begun)
				return begun;
		}
		disposalStage = DisposalStage::Children;
	}
	// Capture callbacks can publish final CPU evidence while the agentic service and managers live.
	if (disposalStage == DisposalStage::Children) {
		if (const auto released = rendererService.releaseTerminalChildren(); !released)
			return released;
		disposalStage = DisposalStage::Tooling;
	}
	if (disposalStage == DisposalStage::Tooling) {
#if FLOWUI_CONFIG_AGENTIC_WORKFLOW
		if (agentic_service) {
			const auto stopped = agentic_service->shutdown(
				{.publish_partial = true,
				 .device_lost = rendererService.terminalReleaseSnapshot().authoritativeNativeLoss});
			if (!stopped && !agentic_service->shutdownQuiescent())
				return stopped;
			if (!stopped) {
				disposalStage = DisposalStage::References;
				return stopped;
			}
		}
#endif
		disposalStage = DisposalStage::References;
	}
	if (disposalStage == DisposalStage::References) {
#if FLOWUI_CONFIG_AGENTIC_WORKFLOW
		// Keep the quiescent service observable until any shutdown failure has been reported.
		agentic_service.reset();
#endif
		const auto releaseWindowReferences = [this](AppWindow& window) -> Status {
			if (window.releaseStage == AppWindow::ReleaseStage::Quiesced) {
				if (window.flags.has_flag(AppWindow::Flag::viewport_started)) {
					if (const auto released =
							rendererService.destroyViewportManager(window.viewPorts);
						!released)
						return released;
					window.flags.clear_flag(AppWindow::Flag::viewport_started);
				}
#if FLOWUI_CONFIG_DEV_MODE && FLOWUI_CONFIG_DEV_MEMORY_LEVEL >= 2
				unregisterWindowMemoryProbe(window);
#endif
#if FLOWUI_CONFIG_DEV_MODE
				window.devReplayPacket.clearCommands();
				window.devReplayCandidate.clearCommands();
				window.memory_history_controller.reset();
				window.timeline_controller.reset();
#endif
				window.uiTextLayoutService.clear();
				window.releaseStage = AppWindow::ReleaseStage::ViewportReleased;
				++cleanupProgress;
			}
			if (window.releaseStage == AppWindow::ReleaseStage::ViewportReleased) {
				if (window.flags.has_flag(AppWindow::Flag::graphics_started)) {
					const auto released = rendererService.releaseWindowReferences(
						window.graphics, window.id, window.lastSubmissionSerial);
					if (!released)
						return released;
				}
				if (window.flags.has_flag(AppWindow::Flag::storage_registered)) {
					elementManager.destroyWindow(window.id);
					window.ui.destroyStorage();
				}
				window.releaseStage = AppWindow::ReleaseStage::ReferencesReleased;
				++cleanupProgress;
			}
			return {};
		};
		for (auto& [windowId, window] : windows) {
			if (const auto released = releaseWindowReferences(*window); !released)
				return released;
		}
		if (pendingWindow) {
			if (const auto released = releaseWindowReferences(*pendingWindow); !released)
				return released;
		}
#if FLOWUI_CONFIG_DEV_MODE && FLOWUI_CONFIG_DEV_MEMORY_LEVEL >= 2
		unregisterAppMemoryProbes();
#endif
#if FLOWUI_CONFIG_DEV_MODE
		devInterface.release_inspection_resources(storageBinding.bound() ? &storageBinding
																		 : nullptr);
		devTooling.catalogues().bindManagers(nullptr, nullptr, nullptr, nullptr, nullptr, nullptr,
											 nullptr);
#endif
		elementManager.destroy();
		actionManager.destroy();
		themeManager.destroy();
		if (lifecycle_flags.has_flag(LifecycleFlag::images_initialized))
			imageManager.destroy();
#if FLOWUI_CONFIG_ICON_MANAGER
		if (lifecycle_flags.has_flag(LifecycleFlag::icons_initialized))
			icons.destroy();
#endif
		if (lifecycle_flags.has_flag(LifecycleFlag::fonts_initialized))
			fonts.destroy();
		if (storageSystem)
			rendererService.releaseSharedResources();
		disposalStage = DisposalStage::Storage;
	}
	if (disposalStage == DisposalStage::Storage) {
		if (storageSystem) {
#if FLOWUI_CONFIG_DEV_MODE && FLOWUI_CONFIG_DEV_MEMORY_LEVEL >= 1
			devMonitoring.memoryReporting().requestEnvironmentCheckpoint();
			devMonitoring.memoryReporting().consume(appTick);
			devMonitoring.memory().setStorageSystem(nullptr);
#endif
			auto access = rendererService.terminalDisposalAccess();
			if (!access)
				return unexpectedError(access.error());
			if (const auto disposed = storageSystem->shutdown(*access); !disposed)
				return disposed;
			storageBinding.detach();
		}
		disposalStage = DisposalStage::Graphics;
	}
	if (disposalStage == DisposalStage::Graphics) {
		const auto releaseGraphics = [this](AppWindow& window) -> Status {
			if (window.flags.has_flag(AppWindow::Flag::graphics_started)) {
				if (const auto released = rendererService.releaseWindow(
						window.graphics, window.id, window.lastSubmissionSerial);
					!released)
					return released;
				window.flags.clear_flag(AppWindow::Flag::graphics_started);
				++cleanupProgress;
			}
			window.releaseStage = AppWindow::ReleaseStage::Released;
			return {};
		};
		for (auto& [windowId, window] : windows) {
			if (const auto released = releaseGraphics(*window); !released)
				return released;
		}
		if (pendingWindow) {
			if (const auto released = releaseGraphics(*pendingWindow); !released)
				return released;
		}
		rendererService.detachStorage();
		storageSystem.reset();
		disposalStage = DisposalStage::Roots;
	}
	if (disposalStage == DisposalStage::Roots) {
		checkDomainLoss(rendererService.runtimeSnapshot());
		if (const auto destroyed = rendererService.destroyDrained(); !destroyed)
			return destroyed;
		disposalStage = DisposalStage::FinalReports;
	}
	if (disposalStage == DisposalStage::FinalReports) {
		collectRendererReports(true);
		disposalStage = DisposalStage::Platform;
	}
	for (auto& [windowId, window] : windows)
		if (window->flags.has_flag(AppWindow::Flag::platform_started))
			platformService.shutdownWindow(window->platformState);
	if (pendingWindow && pendingWindow->flags.has_flag(AppWindow::Flag::platform_started))
		platformService.shutdownWindow(pendingWindow->platformState);
	windows.clear();
	pendingWindow.reset();
	windowRequests.clear();
	dispatch_order.clear();
	inputService.shutdown();
	platformService.shutdown();
	activeWindowFrame = InvalidWindowId;
#if FLOWUI_CONFIG_DEV_MODE && FLOWUI_CONFIG_DEV_MEMORY_LEVEL >= 1
	devMonitoring.memory().detachEnvironmentProbes();
#endif
#if FLOWUI_CONFIG_DEV_MODE
	try {
#if FLOWUI_CONFIG_DEV_TIMING_LEVEL >= 1
		shutdownTiming.end();
#endif
		devMonitoring.performance_capture().shutdown(appTick, devMonitoring.timing().nowNs());
		devMonitoring.timingReporting().consumeThrough(appTick);
		devMonitoring.memoryReporting().consume(appTick);
		devMonitoring.errorReporting().consumeThrough(appTick);
	} catch (...) {
		cleanupPhase = CleanupPhase::Destroyed;
		return unexpectedError(detail::currentExceptionError(ErrorSite::AppDestroyWindow));
	}
#endif
	cleanupPhase = CleanupPhase::Destroyed;
	return {};
} catch (...) {
	cleanupEntered = false;
	return unexpectedError(detail::currentExceptionError(ErrorSite::AppDestroyWindow));
}

auto detail::AppRuntime::RuntimeState::shutdownChecked() noexcept
	-> StepResult<app_runtime::preparationMayDefer> {
	if (std::this_thread::get_id() != platformThread)
		return unexpectedError(makeError(ErrorCode::WrongThread, ErrorSite::AppRequirePlatformThread));
	if (cleanupPhase == CleanupPhase::Destroyed)
		return app_runtime::completedStep<app_runtime::preparationMayDefer>();
	if (cleanupPhase != CleanupPhase::Disposing) {
		auto prepared = prepareCleanup();
		if (!prepared)
			return unexpectedError(prepared.error());
		auto* permit = releasePermit(*prepared);
		if (!permit)
			return app_runtime::pendingStep<app_runtime::preparationMayDefer>();
		// No fallible work separates certification from the single consuming call.
		const auto begun = rendererService.beginTerminalDisposal(std::move(*permit));
		if (!begun) {
			// A refused permit is unconsumed. A fresh attempt invalidates it.
			if (*permit)
				cleanupPhase = CleanupPhase::Proof;
			else if (rendererService.terminalDisposalAccess())
				cleanupPhase = CleanupPhase::Disposing;
			else
				failUnprovedRelease(begun.error());
			return unexpectedError(begun.error());
		}
		cleanupPhase = CleanupPhase::Disposing;
	}
	const auto disposed = disposeCleanup();
	if (!disposed)
		return unexpectedError(disposed.error());
	return app_runtime::completedStep<app_runtime::preparationMayDefer>();
}

void detail::AppRuntime::RuntimeState::failUnprovedRelease(FlowUiError error) const noexcept {
		const auto snapshot = rendererService.terminalReleaseSnapshot();
		std::fprintf(
			stderr,
			"FlowUi terminal teardown blocked: stage=%u attempt=%llu domain=%llu "
			"epoch=%llu storage=%llu attachment=%llu revision=%llu window=%llu "
			"generation=%llu windows=%u ready=%u preparations=%u outputs=%u "
			"acquisitions=%u generations=%u transfers=%u readbacks=%u publishers=%u "
			"native-loss=%u disposition=%u assurance=%u first-code=%u first-site=%u "
			"first-native=%u blocking-code=%u blocking-site=%u\n",
			static_cast<unsigned>(snapshot.stage),
			static_cast<unsigned long long>(snapshot.binding.attemptIdentity),
			static_cast<unsigned long long>(snapshot.binding.graphicsDomainIdentity),
			static_cast<unsigned long long>(snapshot.binding.deviceEpoch),
			static_cast<unsigned long long>(snapshot.binding.storageIdentity),
			static_cast<unsigned long long>(snapshot.binding.storageAttachmentGeneration),
			static_cast<unsigned long long>(snapshot.binding.ownedWindowRevision),
			static_cast<unsigned long long>(snapshot.failingWindow),
			static_cast<unsigned long long>(snapshot.failingGeneration), snapshot.ownedWindows,
			snapshot.readyWindows, snapshot.pendingPreparations, snapshot.pendingOutputs,
			snapshot.pendingAcquisitions, snapshot.pendingGenerations, snapshot.pendingTransfers,
			snapshot.pendingReadbacks, snapshot.pendingCpuPublishers,
			static_cast<unsigned>(snapshot.authoritativeNativeLoss),
			static_cast<unsigned>(snapshot.disposition), static_cast<unsigned>(snapshot.assurance),
			static_cast<unsigned>(snapshot.error.code), static_cast<unsigned>(snapshot.error.site),
			snapshot.error.nativeCode, static_cast<unsigned>(error.code),
			static_cast<unsigned>(error.site));
		detail::terminateForFatalError(error);
}

} // namespace FlowUi
