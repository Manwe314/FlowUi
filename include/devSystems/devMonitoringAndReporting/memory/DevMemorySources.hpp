#pragma once

#include "devSystems/devMonitoringAndReporting/memory/DevMemoryTypes.hpp"

#if FLOWUI_CONFIG_DEV_MODE

#include "FlowUi/Private/Core/Runtime/memory/capacity/MemoryCapacityTargets.hpp"
#include <utility>

namespace FlowUi::devSystems::memory_sources {

/** Static source descriptor for CPU storage root. */
inline constexpr auto kStorageCpu = makeMemorySourceDescriptor(
	"flowui.memory.storage.cpu", MemoryDomain::StorageCpu, MemorySourceKind::Allocator);
/** Static source descriptor for CPU storage metadata containers. */
inline constexpr auto kStorageMetadata = makeMemorySourceDescriptor(
	"flowui.memory.storage.metadata", MemoryDomain::StorageCpu, MemorySourceKind::Container,
	MemoryAccuracy::Estimate, kStorageCpu.id);
/** Static source descriptor for transient CPU storage. */
inline constexpr auto kStorageTransient = makeMemorySourceDescriptor(
	"flowui.memory.storage.transient", MemoryDomain::TransientCpu, MemorySourceKind::Arena,
	MemoryAccuracy::Exact, kStorageCpu.id);
/** Static source descriptor for GPU allocations published by storage. */
inline constexpr auto kStorageGpu = makeMemorySourceDescriptor(
	"flowui.memory.storage.gpu", MemoryDomain::GpuAllocation, MemorySourceKind::Resource,
	MemoryAccuracy::AllocatorRequested);
/** Individual buffer allocation transitions, included in the storage GPU summary. */
inline constexpr auto kStorageBufferLifetimes = makeMemorySourceDescriptor(
	"flowui.memory.storage.gpu.buffers", MemoryDomain::GpuAllocation,
	MemorySourceKind::Resource, MemoryAccuracy::AllocatorRequested, kStorageGpu.id);
/** Individual image allocation transitions, included in the storage GPU summary. */
inline constexpr auto kStorageImageLifetimes = makeMemorySourceDescriptor(
	"flowui.memory.storage.gpu.images", MemoryDomain::GpuAllocation,
	MemorySourceKind::Resource, MemoryAccuracy::AllocatorRequested, kStorageGpu.id);
/** Individual adopted native allocation transitions, included in the storage GPU summary. */
inline constexpr auto kStorageNativeGroupLifetimes = makeMemorySourceDescriptor(
	"flowui.memory.storage.gpu.native_groups", MemoryDomain::GpuAllocation,
	MemorySourceKind::Resource, MemoryAccuracy::AllocatorRequested, kStorageGpu.id);
/** Static source descriptor for developer instrumentation root. */
inline constexpr auto kDevelopment = makeMemorySourceDescriptor(
	"flowui.memory.development", MemoryDomain::ManagerCpu,
	MemorySourceKind::Development, MemoryAccuracy::Estimate);
/** Static source descriptor for monitoring overhead. */
inline constexpr auto kMonitoring = makeMemorySourceDescriptor(
	"flowui.memory.development.monitoring", MemoryDomain::ManagerCpu,
	MemorySourceKind::Development, MemoryAccuracy::AllocatorRequested, kDevelopment.id);
/** Developer mirror of accepted renderer events. */
inline constexpr auto kRendererEventEvidence = makeMemorySourceDescriptor(
	"flowui.memory.development.monitoring.renderer_events", MemoryDomain::ManagerCpu,
	MemorySourceKind::Development, MemoryAccuracy::AllocatorRequested, kMonitoring.id);
/** Static source descriptor for developer tooling overhead. */
inline constexpr auto kDevTooling = makeMemorySourceDescriptor(
	"flowui.memory.development.tooling", MemoryDomain::ManagerCpu,
	MemorySourceKind::Development, MemoryAccuracy::Estimate, kDevelopment.id);
/** Replay, overlay and inspection data owned by a window. */
inline constexpr auto kWindowInspection = makeMemorySourceDescriptor(
	"flowui.memory.development.tooling.window_inspection", MemoryDomain::ManagerCpu,
	MemorySourceKind::Development, MemoryAccuracy::Estimate, kDevTooling.id);
/** Owned replay packets and pins retained by inspection consumers. */
inline constexpr auto kReplayPublications = makeMemorySourceDescriptor(
	"flowui.memory.development.tooling.replay_publications", MemoryDomain::ManagerCpu,
	MemorySourceKind::Development, MemoryAccuracy::Estimate, kDevTooling.id);
/** Static source descriptor for memory workbench overhead. */
inline constexpr auto kMemoryWorkbench = makeMemorySourceDescriptor(
	"flowui.memory.development.memory_workbench", MemoryDomain::ManagerCpu,
	MemorySourceKind::Development, MemoryAccuracy::Estimate, kDevelopment.id);
/** Static source descriptor for developer element-tree capture. */
inline constexpr auto kDevTreeCapture = makeMemorySourceDescriptor(
	"flowui.memory.development.tooling.tree_capture", MemoryDomain::ManagerCpu,
	MemorySourceKind::Development, MemoryAccuracy::AllocatorRequested, kDevTooling.id);
#if FLOWUI_CONFIG_AGENTIC_WORKFLOW
/** Static source descriptor for agentic workflow CPU overhead. */
inline constexpr auto kAgenticCpu = makeMemorySourceDescriptor(
	"flowui.memory.development.agentic.cpu", MemoryDomain::ManagerCpu,
	MemorySourceKind::Development, MemoryAccuracy::Estimate, kDevelopment.id);
/** Static source descriptor for agentic workflow GPU readback. */
inline constexpr auto kAgenticReadback = makeMemorySourceDescriptor(
	"flowui.memory.development.agentic.readback", MemoryDomain::GpuAllocation,
	MemorySourceKind::Development, MemoryAccuracy::AllocatorRequested, kDevelopment.id);
#endif

#define FLOWUI_STORAGE_CLASS_SOURCE(Name, Stable, Parent, Target) \
	inline constexpr auto Name = makeMemorySourceDescriptor(Stable, MemoryDomain::StorageCpu, \
		MemorySourceKind::Allocator, MemoryAccuracy::Exact, Parent.id, makeMemorySourceId(Target))
/** Static source descriptor for persistent CPU pool. */
FLOWUI_STORAGE_CLASS_SOURCE(kStoragePersistent, "flowui.memory.storage.cpu.persistent", kStorageCpu,
	"flowui.tuning.storage.initial_persistent_cpu_bytes");
/** Static source descriptor for interned string pool. */
FLOWUI_STORAGE_CLASS_SOURCE(kStorageStringPool, "flowui.memory.storage.cpu.string_pool", kStorageCpu,
	"flowui.tuning.storage.initial_string_bytes");
/** Individual occupied allocations in the persistent pool; pool backing belongs to its parent. */
inline constexpr auto kStoragePersistentAllocationLifetimes = makeMemorySourceDescriptor(
	"flowui.memory.storage.cpu.persistent.allocations", MemoryDomain::StorageCpu,
	MemorySourceKind::Allocator, MemoryAccuracy::Exact, kStoragePersistent.id);
/** Individual occupied allocations in the string pool; pool backing belongs to its parent. */
inline constexpr auto kStorageStringAllocationLifetimes = makeMemorySourceDescriptor(
	"flowui.memory.storage.cpu.string_pool.allocations", MemoryDomain::StorageCpu,
	MemorySourceKind::Allocator, MemoryAccuracy::Exact, kStorageStringPool.id);
/** Static source descriptor for per-window frame arenas. */
FLOWUI_STORAGE_CLASS_SOURCE(kStorageFrameTransient, "flowui.memory.storage.cpu.frame_transient", kStorageTransient,
	"flowui.tuning.storage.transient_bytes_per_frame_per_window");
/** Static source descriptor for worker scratch arenas. */
FLOWUI_STORAGE_CLASS_SOURCE(kStorageWorkerTransient, "flowui.memory.storage.cpu.worker_transient", kStorageTransient,
	"flowui.tuning.storage.transient_bytes_per_worker");
/** Static source descriptor for decode scratch arenas. */
FLOWUI_STORAGE_CLASS_SOURCE(kStorageDecodeTransient, "flowui.memory.storage.cpu.decode_transient", kStorageTransient,
	"flowui.tuning.storage.initial_decode_scratch_bytes");
/** Static source descriptor for GPU upload staging. */
FLOWUI_STORAGE_CLASS_SOURCE(kStorageUploadStaging, "flowui.memory.storage.cpu.upload_staging", kStorageTransient,
	"flowui.tuning.storage.initial_upload_staging_bytes");
#undef FLOWUI_STORAGE_CLASS_SOURCE

/** Static source descriptor for manager CPU root. */
inline constexpr auto kManagers = makeMemorySourceDescriptor(
	"flowui.memory.managers", MemoryDomain::ManagerCpu, MemorySourceKind::Manager,
	MemoryAccuracy::Estimate);
/** Application and window objects and their owned runtime containers. */
inline constexpr auto kAppRuntime = makeMemorySourceDescriptor(
	"flowui.memory.managers.app_runtime", MemoryDomain::ManagerCpu, MemorySourceKind::Manager,
	MemoryAccuracy::Estimate, kManagers.id);
/** Provider-owned host runtime data and native owner counts. */
inline constexpr auto kPlatformRuntime = makeMemorySourceDescriptor(
	"flowui.memory.managers.platform_runtime", MemoryDomain::ManagerCpu, MemorySourceKind::Manager,
	MemoryAccuracy::Estimate, kManagers.id);
/** Provider-owned per-window host state and known backing. */
inline constexpr auto kPlatformWindow = makeMemorySourceDescriptor(
	"flowui.memory.managers.platform_window", MemoryDomain::ManagerCpu, MemorySourceKind::Manager,
	MemoryAccuracy::Estimate, kManagers.id);
/** App-wide normalized input ingress, routing and pointer capture. */
inline constexpr auto kInputRouter = makeMemorySourceDescriptor(
	"flowui.memory.managers.input_router", MemoryDomain::ManagerCpu, MemorySourceKind::Manager,
	MemoryAccuracy::AllocatorRequested, kManagers.id);
/** Owned per-window semantic input buffers and synthetic input state. */
inline constexpr auto kInputWindow = makeMemorySourceDescriptor(
	"flowui.memory.managers.input_window", MemoryDomain::ManagerCpu, MemorySourceKind::Manager,
	MemoryAccuracy::AllocatorRequested, kManagers.id);
/** Image catalogue metadata held outside registered storage resources. */
inline constexpr auto kImages = makeMemorySourceDescriptor(
	"flowui.memory.managers.images", MemoryDomain::ManagerCpu, MemorySourceKind::Manager,
	MemoryAccuracy::Estimate, kManagers.id);
/** Static source descriptor for element state/resource metadata. */
inline constexpr auto kElements = makeMemorySourceDescriptor(
	"flowui.memory.managers.elements", MemoryDomain::ManagerCpu, MemorySourceKind::Manager,
	MemoryAccuracy::Estimate, kManagers.id, makeMemorySourceId("flowui.tuning.elements"));
/** Static source descriptor for input-field manager backing. */
inline constexpr auto kInputFields = makeMemorySourceDescriptor(
	"flowui.memory.managers.input_fields", MemoryDomain::ManagerCpu, MemorySourceKind::Manager,
	MemoryAccuracy::Estimate, kManagers.id, makeMemorySourceId("flowui.tuning.input_fields"));
/** Static source descriptor for input text payload. */
inline constexpr auto kInputTextPayload = makeMemorySourceDescriptor(
	"flowui.memory.managers.input_fields.text_payload", MemoryDomain::ManagerCpu,
	MemorySourceKind::Container, MemoryAccuracy::AllocatorRequested, kInputFields.id,
	makeMemorySourceId("flowui.tuning.input_text_bytes"));
/** Static source descriptor for font-manager CPU backing. */
inline constexpr auto kFonts = makeMemorySourceDescriptor(
	"flowui.memory.managers.fonts", MemoryDomain::ManagerCpu, MemorySourceKind::Manager,
	MemoryAccuracy::Estimate, kManagers.id, makeMemorySourceId("flowui.tuning.fonts"));
/** Static source descriptor for font atlas CPU pixel copies. */
inline constexpr auto kFontAtlasCpuPixels = makeMemorySourceDescriptor(
	"flowui.memory.managers.fonts.atlas_cpu_pixels", MemoryDomain::ManagerCpu,
	MemorySourceKind::Resource, MemoryAccuracy::AllocatorRequested, kFonts.id,
	makeMemorySourceId("flowui.tuning.font_atlas_layers"));
/** Static source descriptor for icon-manager CPU backing. */
inline constexpr auto kIcons = makeMemorySourceDescriptor(
	"flowui.memory.managers.icons", MemoryDomain::ManagerCpu, MemorySourceKind::Manager,
	MemoryAccuracy::Estimate, kManagers.id, makeMemorySourceId("flowui.tuning.icons"));
/** Static source descriptor for retained SVG documents. */
inline constexpr auto kIconSvgDocuments = makeMemorySourceDescriptor(
	"flowui.memory.managers.icons.svg_documents", MemoryDomain::ManagerCpu,
	MemorySourceKind::Container, MemoryAccuracy::Estimate, kIcons.id,
	makeMemorySourceId("flowui.tuning.icon_documents"));
/** Static source descriptor for icon atlas metadata. */
inline constexpr auto kIconAtlasMetadata = makeMemorySourceDescriptor(
	"flowui.memory.managers.icons.atlas_metadata", MemoryDomain::ManagerCpu,
	MemorySourceKind::Container, MemoryAccuracy::AllocatorRequested, kIcons.id,
	makeMemorySourceId("flowui.tuning.icon_atlas_metadata"));
/** Static source descriptor for viewport manager metadata. */
inline constexpr auto kViewports = makeMemorySourceDescriptor(
	"flowui.memory.managers.viewports", MemoryDomain::ManagerCpu, MemorySourceKind::Manager,
	MemoryAccuracy::Estimate, kManagers.id, makeMemorySourceId("flowui.tuning.viewports"));
/** Static source descriptor for popup manager backing. */
inline constexpr auto kPopups = makeMemorySourceDescriptor(
	"flowui.memory.managers.popups", MemoryDomain::ManagerCpu, MemorySourceKind::Manager,
	MemoryAccuracy::Estimate, kManagers.id, makeMemorySourceId("flowui.tuning.popups"));
/** Static source descriptor for shortcut registrations. */
inline constexpr auto kShortcuts = makeMemorySourceDescriptor(
	"flowui.memory.managers.shortcuts", MemoryDomain::ManagerCpu, MemorySourceKind::Manager,
	MemoryAccuracy::Estimate, kManagers.id, makeMemorySourceId("flowui.tuning.shortcuts"));
/** Static source descriptor for action bindings. */
inline constexpr auto kActions = makeMemorySourceDescriptor(
	"flowui.memory.managers.actions", MemoryDomain::ManagerCpu, MemorySourceKind::Manager,
	MemoryAccuracy::Estimate, kManagers.id, makeMemorySourceId("flowui.tuning.actions"));
/** Static source descriptor for theme variants. */
inline constexpr auto kThemes = makeMemorySourceDescriptor(
	"flowui.memory.managers.themes", MemoryDomain::ManagerCpu, MemorySourceKind::Manager,
	MemoryAccuracy::Estimate, kManagers.id, makeMemorySourceId("flowui.tuning.themes"));
/** Static source descriptor for UI layout backing. */
inline constexpr auto kUiLayout = makeMemorySourceDescriptor(
	"flowui.memory.managers.ui_layout", MemoryDomain::ManagerCpu, MemorySourceKind::Manager,
	MemoryAccuracy::Estimate, kManagers.id, makeMemorySourceId("flowui.tuning.ui_layout"));
/** Static source descriptor for renderer CPU backing. */
inline constexpr auto kRenderer = makeMemorySourceDescriptor(
	"flowui.memory.managers.renderer", MemoryDomain::ManagerCpu, MemorySourceKind::Manager,
	MemoryAccuracy::Estimate, kManagers.id, makeMemorySourceId("flowui.tuning.renderer"));
/** Native window, swapchain and frame-slot CPU metadata. */
inline constexpr auto kVulkanWindowMetadata = makeMemorySourceDescriptor(
	"flowui.memory.managers.renderer.vulkan_window", MemoryDomain::ManagerCpu,
	MemorySourceKind::Container, MemoryAccuracy::Estimate, kRenderer.id);
/** Nonadditive native renderer work-report queue occupancy. */
inline constexpr auto kVulkanReportQueue = makeMemorySourceDescriptor(
	"flowui.memory.managers.renderer.vulkan_report_queue", MemoryDomain::ManagerCpu,
	MemorySourceKind::Container, MemoryAccuracy::Estimate, kRenderer.id);
/** Nonadditive native encoder demand within the storage-owned frame arena. */
inline constexpr auto kVulkanPacketDemand = makeMemorySourceDescriptor(
	"flowui.memory.managers.renderer.vulkan_packet_demand", MemoryDomain::ManagerCpu,
	MemorySourceKind::Container, MemoryAccuracy::Estimate, kRenderer.id);
/** Nonadditive CPU recording provider report-queue occupancy. */
inline constexpr auto kRecordingReportQueue = makeMemorySourceDescriptor(
	"flowui.memory.managers.renderer.recording_report_queue", MemoryDomain::ManagerCpu,
	MemorySourceKind::Container, MemoryAccuracy::AllocatorRequested, kRenderer.id);
/** Vulkan instance descriptor cache metadata; excludes registered native group backing. */
inline constexpr auto kVulkanInstanceDescriptors = makeMemorySourceDescriptor(
	"flowui.memory.renderer.vulkan.instance_descriptors", MemoryDomain::ManagerCpu,
	MemorySourceKind::Container, MemoryAccuracy::AllocatorRequested, kRenderer.id);
/** Vulkan sampled descriptor cache keys and native residency stamps. */
inline constexpr auto kVulkanSampledDescriptors = makeMemorySourceDescriptor(
	"flowui.memory.renderer.vulkan.sampled_descriptors", MemoryDomain::ManagerCpu,
	MemorySourceKind::Container, MemoryAccuracy::AllocatorRequested, kRenderer.id);
/** Core text preparation retained independently of the selected graphics encoder. */
inline constexpr auto kRenderCompiler =
	makeMemorySourceDescriptor("flowui.memory.managers.render_compiler", MemoryDomain::ManagerCpu,
							   MemorySourceKind::Manager, MemoryAccuracy::Estimate, kManagers.id);
/** Ordinary UI/sidecar shared resource demand within the storage-owned frame arena. */
inline constexpr auto kRenderCompilerResources = makeMemorySourceDescriptor(
	"flowui.memory.render_compiler.frame_resources", MemoryDomain::TransientCpu,
	MemorySourceKind::Container, MemoryAccuracy::Exact, kStorageFrameTransient.id);
/** Shared construction buckets within the same storage-owned frame arena. */
inline constexpr auto kRenderCompilerResourceIndex = makeMemorySourceDescriptor(
	"flowui.memory.render_compiler.resource_index", MemoryDomain::TransientCpu,
	MemorySourceKind::Container, MemoryAccuracy::Exact, kStorageFrameTransient.id);
/** Static source descriptor for per-frame renderer instance data. */
inline constexpr auto kRendererFramePayload = makeMemorySourceDescriptor(
	"flowui.memory.managers.renderer.frame_payload", MemoryDomain::ManagerCpu,
	MemorySourceKind::Container, MemoryAccuracy::Exact, kRenderer.id,
	makeMemorySourceId("flowui.tuning.storage.initial_instance_bytes_per_frame"));

/** Static source descriptor for temporary buffer root. */
inline constexpr auto kTemporaries = makeMemorySourceDescriptor(
	"flowui.memory.temporaries", MemoryDomain::TransientCpu, MemorySourceKind::Arena,
	MemoryAccuracy::AllocatorRequested);
/** Static source descriptor for encoded file bytes held through image decoding. */
inline constexpr auto kImageEncoded = makeMemorySourceDescriptor(
	"flowui.memory.temporaries.image_encoded", MemoryDomain::TransientCpu,
	MemorySourceKind::Resource, MemoryAccuracy::AllocatorRequested, kTemporaries.id, 0u, true);
/** Static source descriptor for decoded image RGBA buffers. */
inline constexpr auto kImageDecode = makeMemorySourceDescriptor(
	"flowui.memory.temporaries.image_decode_rgba", MemoryDomain::TransientCpu,
	MemorySourceKind::Resource, MemoryAccuracy::Exact, kTemporaries.id, 0u, true);
/** Native SVG raster surface pixels, including its row pitch. */
inline constexpr auto kIconRasterSurface = makeMemorySourceDescriptor(
	"flowui.memory.temporaries.icon_raster_surface", MemoryDomain::TransientCpu,
	MemorySourceKind::Resource, MemoryAccuracy::AllocatorRequested, kTemporaries.id, 0u, true);
/** Static source descriptor for temporary SVG conversion output. */
inline constexpr auto kIconRaster = makeMemorySourceDescriptor(
	"flowui.memory.temporaries.icon_raster", MemoryDomain::TransientCpu,
	MemorySourceKind::Resource, MemoryAccuracy::AllocatorRequested, kTemporaries.id, 0u, true);
/** Static source descriptor for temporary packed icon upload buffers. */
inline constexpr auto kIconTightUpload = makeMemorySourceDescriptor(
	"flowui.memory.temporaries.icon_tight_upload", MemoryDomain::TransientCpu,
	MemorySourceKind::Resource, MemoryAccuracy::AllocatorRequested, kTemporaries.id, 0u, true);
/** Static source descriptor for temporary font decode buffers. */
inline constexpr auto kFontDecode = makeMemorySourceDescriptor(
	"flowui.memory.temporaries.font_decode", MemoryDomain::TransientCpu,
	MemorySourceKind::Resource, MemoryAccuracy::Exact, kTemporaries.id, 0u, true);
/** Font file bytes owned by the application load operation. */
inline constexpr auto kFontEncoded = makeMemorySourceDescriptor(
	"flowui.memory.temporaries.font_encoded", MemoryDomain::TransientCpu,
	MemorySourceKind::Resource, MemoryAccuracy::AllocatorRequested, kTemporaries.id, 0u, true);
/** PNG decode or generated atlas pixels awaiting Core publication. */
inline constexpr auto kFontDecodedAtlas = makeMemorySourceDescriptor(
	"flowui.memory.temporaries.font_decoded_atlas", MemoryDomain::TransientCpu,
	MemorySourceKind::Resource, MemoryAccuracy::AllocatorRequested, kTemporaries.id, 0u, true);
/** Font baker glyph geometry backing, excluding opaque FreeType or geometry internals. */
inline constexpr auto kFontBakeGeometry = makeMemorySourceDescriptor(
	"flowui.memory.temporaries.font_bake_geometry", MemoryDomain::TransientCpu,
	MemorySourceKind::Resource, MemoryAccuracy::Estimate, kTemporaries.id, 0u, true);
/** Font baker bitmap from which an independent returned atlas is copied. */
inline constexpr auto kFontBakeBitmap = makeMemorySourceDescriptor(
	"flowui.memory.temporaries.font_bake_bitmap", MemoryDomain::TransientCpu,
	MemorySourceKind::Resource, MemoryAccuracy::AllocatorRequested, kTemporaries.id, 0u, true);
/** Padded atlas-page pixels used during Core publication. */
inline constexpr auto kFontAtlasPadding = makeMemorySourceDescriptor(
	"flowui.memory.temporaries.font_atlas_padding", MemoryDomain::TransientCpu,
	MemorySourceKind::Resource, MemoryAccuracy::AllocatorRequested, kTemporaries.id, 0u, true);
/** Static source descriptor for temporary combined atlas pixels. */
inline constexpr auto kFontAtlasCombine = makeMemorySourceDescriptor(
	"flowui.memory.temporaries.font_atlas_combine", MemoryDomain::TransientCpu,
	MemorySourceKind::Resource, MemoryAccuracy::AllocatorRequested, kTemporaries.id, 0u, true);

/** Static source descriptor for process-wide platform accounting. */
inline constexpr auto kProcess = makeMemorySourceDescriptor(
	"flowui.memory.process", MemoryDomain::Process, MemorySourceKind::Process,
	MemoryAccuracy::Estimate);
/** Static source descriptor for selected graphics heap accounting. */
inline constexpr auto kGraphicsHeaps =
	makeMemorySourceDescriptor("flowui.memory.graphics.heaps", MemoryDomain::GraphicsHeap,
							   MemorySourceKind::GpuHeap, MemoryAccuracy::AllocatorRequested);

/** Built-in source catalog registered by the monitoring service. */
inline constexpr StaticMemorySourceDescriptor kAll[] = {
	kStorageCpu,
	kStorageMetadata,
	kStorageTransient,
	kStorageGpu,
	kStorageBufferLifetimes,
	kStorageImageLifetimes,
	kStorageNativeGroupLifetimes,
	kDevelopment,
	kMonitoring,
	kRendererEventEvidence,
	kDevTooling,
	kWindowInspection,
	kReplayPublications,
	kDevTreeCapture,
	kMemoryWorkbench,
	kStoragePersistent,
	kStorageStringPool,
	kStoragePersistentAllocationLifetimes,
	kStorageStringAllocationLifetimes,
	kStorageFrameTransient,
	kStorageWorkerTransient,
	kStorageDecodeTransient,
	kStorageUploadStaging,
	kManagers,
	kAppRuntime,
	kPlatformRuntime,
	kPlatformWindow,
	kInputRouter,
	kInputWindow,
	kImages,
	kElements,
	kInputFields,
	kInputTextPayload,
	kFonts,
	kFontAtlasCpuPixels,
	kIcons,
	kIconSvgDocuments,
	kIconAtlasMetadata,
	kViewports,
	kPopups,
	kShortcuts,
	kActions,
	kThemes,
	kUiLayout,
	kRenderer,
	kVulkanWindowMetadata,
	kVulkanReportQueue,
	kVulkanPacketDemand,
	kRecordingReportQueue,
	kTemporaries,
	kRendererFramePayload,
	kRenderCompiler,
	kRenderCompilerResources,
	kRenderCompilerResourceIndex,
	kImageEncoded,
	kImageDecode,
	kIconRasterSurface,
	kIconRaster,
	kIconTightUpload,
	kFontDecode,
	kFontEncoded,
	kFontDecodedAtlas,
	kFontBakeGeometry,
	kFontBakeBitmap,
	kFontAtlasPadding,
	kFontAtlasCombine,
	kProcess,
	kGraphicsHeaps,
};

/** @brief Physical parent for a diagnostic demand child; child bytes must not be added again. */
[[nodiscard]] constexpr MemorySourceId
initial_capacity_parent(const FlowUi::detail::InitialCapacityDefinition& definition) noexcept {
	const auto key = definition.key;
	if (key.starts_with("flowui.tuning.storage.") || key.starts_with("flowui.tuning.allocator."))
		return kStorageMetadata.id;
	if (key.starts_with("flowui.tuning.input_fields."))
		return kInputFields.id;
	if (key.starts_with("flowui.tuning.elements."))
		return kElements.id;
	if (key.starts_with("flowui.tuning.popups."))
		return kPopups.id;
	if (key.starts_with("flowui.tuning.shortcuts."))
		return kShortcuts.id;
	if (key.starts_with("flowui.tuning.actions."))
		return kActions.id;
	if (key.starts_with("flowui.tuning.fonts."))
		return kFonts.id;
	if (key.starts_with("flowui.tuning.icons."))
		return kIcons.id;
	if (key.starts_with("flowui.tuning.themes."))
		return kThemes.id;
	if (key.starts_with("flowui.tuning.viewports."))
		return kViewports.id;
	if (key.starts_with("flowui.tuning.development."))
		return kDevTreeCapture.id;
	if (key.starts_with("flowui.tuning.ui."))
		return kUiLayout.id;
	return kManagers.id;
}

/**
 * @brief Return owned built-in capacity target metadata, including compiled subsystem targets at memory level
 * two and above.
 */
inline std::vector<MemoryTuningTargetDescriptor> tuningTargets() {
	using Metric = MemoryTuningMetric;
	using Unit = MemoryCapacityUnit;
	using Policy = MemoryApplyPolicy;
	std::vector<MemoryTuningTargetDescriptor> result{
		{"storage.initialPersistentCpuBytes", makeMemorySourceId("flowui.tuning.storage.initial_persistent_cpu_bytes"), kStoragePersistent.id,
			64u, UINT64_MAX, 64u, 4ull * 1024ull * 1024ull,
			Metric::PeakLogicalBytes, Unit::Bytes, Policy::RestartRequired},
		{"storage.initialStringBytes", makeMemorySourceId("flowui.tuning.storage.initial_string_bytes"), kStorageStringPool.id,
			64u, UINT64_MAX, 64u, 1ull * 1024ull * 1024ull,
			Metric::PeakLogicalBytes, Unit::Bytes, Policy::RestartRequired},
		{"storage.transientBytesPerFramePerWindow", makeMemorySourceId("flowui.tuning.storage.transient_bytes_per_frame_per_window"), kStorageFrameTransient.id,
			64u, UINT64_MAX, 64u, 1ull * 1024ull * 1024ull,
			Metric::PeakLogicalBytes, Unit::Bytes, Policy::RestartRequired},
		{"storage.transientBytesPerWorker", makeMemorySourceId("flowui.tuning.storage.transient_bytes_per_worker"), kStorageWorkerTransient.id,
			64u, UINT64_MAX, 64u, 1ull * 1024ull * 1024ull,
			Metric::PeakLogicalBytes, Unit::Bytes, Policy::RestartRequired},
		{"storage.initialDecodeScratchBytes", makeMemorySourceId("flowui.tuning.storage.initial_decode_scratch_bytes"), kStorageDecodeTransient.id,
			64u, UINT64_MAX, 64u, 8ull * 1024ull * 1024ull,
			Metric::PeakLogicalBytes, Unit::Bytes, Policy::RestartRequired},
		{"storage.initialUploadStagingBytes", makeMemorySourceId("flowui.tuning.storage.initial_upload_staging_bytes"), kStorageUploadStaging.id,
			64u, UINT64_MAX, 64u, 16ull * 1024ull * 1024ull,
			Metric::PeakLogicalBytes, Unit::Bytes, Policy::RestartRequired},
	};
	result.push_back({"storage.initialInstanceBytesPerFrame", kRendererFramePayload.tuningTarget,
					  kRendererFramePayload.id, 256u, SIZE_MAX / 2ull, 256u, 1024ull * 1024ull,
					  Metric::LogicalLiveBytes, Unit::Bytes, Policy::RestartRequired});
#if FLOWUI_CONFIG_DEV_MEMORY_LEVEL >= 2
	for (const auto& definition : FlowUi::detail::initial_capacity_definitions) {
		if (!definition.storage_member.empty())
			continue;
		result.push_back(
			{std::string(definition.key), definition.id(), definition.id(), 0u, definition.maximum,
			 definition.alignment, definition.default_value, Metric::ObjectCount,
			 definition.unit == FlowUi::detail::InitialCapacityUnit::Bytes ? Unit::Bytes
																		   : Unit::Entries,
			 Policy::RestartRequired});
	}
#endif
	return result;
}

} // namespace FlowUi::devSystems::memory_sources

#endif
