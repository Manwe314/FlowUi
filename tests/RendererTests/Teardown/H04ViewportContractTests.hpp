#pragma once

#include "FlowUi/Private/Core/providerSelection/renderer/RendererServiceSelection.hpp"
#include "FlowUi/Private/Contracts/renderer/RendererViewportConcept.hpp"
#include "FlowUi/Private/Contracts/renderer/RendererViewportTypesConcept.hpp"
#include "FlowUi/Private/Core/managers/viewports/ViewportRegistry.hpp"

#include <cstdint>
#include <memory>
#include <type_traits>
#include <vector>

namespace FlowUi::test::h04ViewportContracts {
namespace renderer = detail::renderer;
namespace storage = detail::storage;
namespace managers = detail::manager_storage;
using SelectedService = renderer::ActiveRendererService;

// Declaration-only interfaces deliberately isolate structural requirements from provider bodies.
enum class OpaqueImageAccess : uint8_t { Undefined, Readable };
struct GraphicsFixture {
	using ImageAccessState = OpaqueImageAccess;
};
struct ImageFixture {
	storage::ImageHandle image{};
	storage::ImageViewHandle view{};
	uint64_t pendingFrameEpoch = 0;
	uint64_t contentRevision = 0;
	uint64_t pendingPreservedContentRevision = 0;
	uint32_t width = 0;
	uint32_t height = 0;
	OpaqueImageAccess layout = OpaqueImageAccess::Undefined;
	OpaqueImageAccess pendingLayout = OpaqueImageAccess::Undefined;
	bool initialized = false;
#if FLOW_UI_AGENTIC_WORKFLOW
	uint64_t agentic_producer_app_tick = 0;
	uint64_t agentic_producer_window_frame = 0;
	uint64_t agentic_producer_submission_serial = 0;
	uint64_t agentic_content_revision = 0;
	uint64_t agentic_pending_app_tick = 0;
	uint64_t agentic_pending_window_frame = 0;
	uint64_t agentic_pending_revision = 0;
	uint64_t agentic_pending_frame_epoch = 0;
#endif
};
struct CommandsFixture {};
struct PreparedFixture {};
struct OtherPreparedFixture {};
struct EncoderFixture {
	void appendDevMemorySamples(devSystems::MemorySampleSink&,
								const PreparedFixture*) const noexcept;
};
template <typename Image, typename Commands>
struct TargetsFixture {
	std::vector<Image> images{};
	std::vector<Commands> commands{};
	std::vector<TextureHandle> textures{};
	uint64_t generation = 0;
};
template <typename Image>
struct CaptureFixture {
	Image image{};
	TextureHandle texture{};
	uint64_t source_generation = 0;
	uint64_t source_frame = 0;
	uint64_t submission = 0;
	uint32_t frame_slot = 0;
	storage::PixelFormat format = storage::PixelFormat::Undefined;
	bool recorded = false;
};
template <typename Image = ImageFixture, typename Commands = CommandsFixture,
		  typename Prepared = PreparedFixture, typename EncoderType = EncoderFixture>
struct TypesFixture {
	using ImageResource = Image;
	using FrameCommands = Commands;
	using TargetGeneration = TargetsFixture<Image, Commands>;
	using PreparedFrame = Prepared;
	using Encoder = EncoderType;
	using DevCapture = CaptureFixture<Image>;
};
static_assert(renderer::RendererViewportTypesConcept<TypesFixture<>, GraphicsFixture>);
static_assert(renderer::RendererViewportTypesConcept<SelectedService::Manifest::ViewportTypes,
													 SelectedService::GraphicsTypes>);

#define FLOWUI_H04_VIEWPORT_IMAGE_FIELD(memberName)                                                \
	struct InvalidImage_##memberName : ImageFixture {                                              \
		void memberName() noexcept;                                                                \
	};                                                                                             \
	struct StaticImage_##memberName : ImageFixture {                                               \
		static inline decltype(ImageFixture::memberName) memberName{};                             \
	};                                                                                             \
	static_assert(!renderer::RendererViewportTypesConcept<TypesFixture<StaticImage_##memberName>,  \
														  GraphicsFixture>);                       \
	struct WrongImage_##memberName : ImageFixture {                                                \
		uint8_t memberName = 0;                                                                    \
	};                                                                                             \
	static_assert(!renderer::RendererViewportTypesConcept<TypesFixture<InvalidImage_##memberName>, \
														  GraphicsFixture>);                       \
	static_assert(!renderer::RendererViewportTypesConcept<TypesFixture<WrongImage_##memberName>,   \
														  GraphicsFixture>)
FLOWUI_H04_VIEWPORT_IMAGE_FIELD(image);
FLOWUI_H04_VIEWPORT_IMAGE_FIELD(width);
FLOWUI_H04_VIEWPORT_IMAGE_FIELD(height);
FLOWUI_H04_VIEWPORT_IMAGE_FIELD(initialized);
FLOWUI_H04_VIEWPORT_IMAGE_FIELD(pendingFrameEpoch);
FLOWUI_H04_VIEWPORT_IMAGE_FIELD(contentRevision);
FLOWUI_H04_VIEWPORT_IMAGE_FIELD(pendingPreservedContentRevision);
FLOWUI_H04_VIEWPORT_IMAGE_FIELD(layout);
FLOWUI_H04_VIEWPORT_IMAGE_FIELD(pendingLayout);

#if FLOW_UI_DEV_MODE
FLOWUI_H04_VIEWPORT_IMAGE_FIELD(view);
#endif
#if FLOW_UI_AGENTIC_WORKFLOW
FLOWUI_H04_VIEWPORT_IMAGE_FIELD(agentic_producer_app_tick);
FLOWUI_H04_VIEWPORT_IMAGE_FIELD(agentic_producer_window_frame);
FLOWUI_H04_VIEWPORT_IMAGE_FIELD(agentic_producer_submission_serial);
FLOWUI_H04_VIEWPORT_IMAGE_FIELD(agentic_content_revision);
FLOWUI_H04_VIEWPORT_IMAGE_FIELD(agentic_pending_app_tick);
FLOWUI_H04_VIEWPORT_IMAGE_FIELD(agentic_pending_window_frame);
FLOWUI_H04_VIEWPORT_IMAGE_FIELD(agentic_pending_revision);
FLOWUI_H04_VIEWPORT_IMAGE_FIELD(agentic_pending_frame_epoch);

#endif
#undef FLOWUI_H04_VIEWPORT_IMAGE_FIELD

#define FLOWUI_H04_VIEWPORT_MISSING_ALIAS(aliasName)   \
	struct MissingAlias_##aliasName : TypesFixture<> { \
	private:                                           \
		using aliasName = void;                        \
	};                                                 \
	static_assert(                                     \
		!renderer::RendererViewportTypesConcept<MissingAlias_##aliasName, GraphicsFixture>)
FLOWUI_H04_VIEWPORT_MISSING_ALIAS(ImageResource);
FLOWUI_H04_VIEWPORT_MISSING_ALIAS(FrameCommands);
FLOWUI_H04_VIEWPORT_MISSING_ALIAS(TargetGeneration);
FLOWUI_H04_VIEWPORT_MISSING_ALIAS(PreparedFrame);
FLOWUI_H04_VIEWPORT_MISSING_ALIAS(Encoder);

#if FLOW_UI_DEV_MODE
FLOWUI_H04_VIEWPORT_MISSING_ALIAS(DevCapture);
#endif
#undef FLOWUI_H04_VIEWPORT_MISSING_ALIAS

#define FLOWUI_H04_VIEWPORT_TARGET_FIELD(memberName)                                               \
	struct InvalidTargets_##memberName : TargetsFixture<ImageFixture, CommandsFixture> {           \
		void memberName() noexcept;                                                                \
	};                                                                                             \
	struct StaticTargets_##memberName : TargetsFixture<ImageFixture, CommandsFixture> {            \
		static inline decltype(TargetsFixture<ImageFixture, CommandsFixture>::memberName)          \
			memberName{};                                                                          \
	};                                                                                             \
	struct StaticTargetTypes_##memberName : TypesFixture<> {                                       \
		using TargetGeneration = StaticTargets_##memberName;                                       \
	};                                                                                             \
	static_assert(                                                                                 \
		!renderer::RendererViewportTypesConcept<StaticTargetTypes_##memberName, GraphicsFixture>); \
	struct WrongTargets_##memberName : TargetsFixture<ImageFixture, CommandsFixture> {             \
		uint8_t memberName = 0;                                                                    \
	};                                                                                             \
	struct InvalidTargetTypes_##memberName : TypesFixture<> {                                      \
		using TargetGeneration = InvalidTargets_##memberName;                                      \
	};                                                                                             \
	struct WrongTargetTypes_##memberName : TypesFixture<> {                                        \
		using TargetGeneration = WrongTargets_##memberName;                                        \
	};                                                                                             \
	static_assert(!renderer::RendererViewportTypesConcept<InvalidTargetTypes_##memberName,         \
														  GraphicsFixture>);                       \
	static_assert(                                                                                 \
		!renderer::RendererViewportTypesConcept<WrongTargetTypes_##memberName, GraphicsFixture>)
FLOWUI_H04_VIEWPORT_TARGET_FIELD(images);
FLOWUI_H04_VIEWPORT_TARGET_FIELD(commands);
FLOWUI_H04_VIEWPORT_TARGET_FIELD(textures);
FLOWUI_H04_VIEWPORT_TARGET_FIELD(generation);

#undef FLOWUI_H04_VIEWPORT_TARGET_FIELD

struct NoTargetsDefault : TargetsFixture<ImageFixture, CommandsFixture> {
	NoTargetsDefault() = delete;
};
struct NoTargetsMove : TargetsFixture<ImageFixture, CommandsFixture> {
	NoTargetsMove() noexcept = default;
	NoTargetsMove(NoTargetsMove&&) = delete;
};
struct NoTargetsAssignment : TargetsFixture<ImageFixture, CommandsFixture> {
	NoTargetsAssignment() noexcept = default;
	NoTargetsAssignment(NoTargetsAssignment&&) noexcept = default;
	NoTargetsAssignment& operator=(NoTargetsAssignment&&) = delete;
};
struct ThrowingTargetsDestructor : TargetsFixture<ImageFixture, CommandsFixture> {
	~ThrowingTargetsDestructor() noexcept(false);
};
#define FLOWUI_H04_VIEWPORT_TARGET_LIFETIME(typeName) \
	struct typeName##Types : TypesFixture<> {         \
		using TargetGeneration = typeName;            \
	};                                                \
	static_assert(!renderer::RendererViewportTypesConcept<typeName##Types, GraphicsFixture>)
FLOWUI_H04_VIEWPORT_TARGET_LIFETIME(NoTargetsDefault);
FLOWUI_H04_VIEWPORT_TARGET_LIFETIME(NoTargetsMove);
FLOWUI_H04_VIEWPORT_TARGET_LIFETIME(NoTargetsAssignment);
FLOWUI_H04_VIEWPORT_TARGET_LIFETIME(ThrowingTargetsDestructor);
#undef FLOWUI_H04_VIEWPORT_TARGET_LIFETIME

struct NoImageDefault : ImageFixture {
	NoImageDefault() = delete;
};
struct ThrowingImageDefault : ImageFixture {
	ThrowingImageDefault() noexcept(false);
};
struct NoImageMove : ImageFixture {
	NoImageMove() noexcept = default;
	NoImageMove(NoImageMove&&) = delete;
};
struct NoImageMoveAssignment : ImageFixture {
	NoImageMoveAssignment() noexcept = default;
	NoImageMoveAssignment(NoImageMoveAssignment&&) noexcept = default;
	NoImageMoveAssignment& operator=(NoImageMoveAssignment&&) = delete;
};
struct ThrowingImageDestructor : ImageFixture {
	~ThrowingImageDestructor() noexcept(false);
};
static_assert(
	!renderer::RendererViewportTypesConcept<TypesFixture<NoImageDefault>, GraphicsFixture>);
static_assert(
	!renderer::RendererViewportTypesConcept<TypesFixture<ThrowingImageDefault>, GraphicsFixture>);
static_assert(!renderer::RendererViewportTypesConcept<TypesFixture<NoImageMove>, GraphicsFixture>);
static_assert(
	!renderer::RendererViewportTypesConcept<TypesFixture<NoImageMoveAssignment>, GraphicsFixture>);
static_assert(!renderer::RendererViewportTypesConcept<TypesFixture<ThrowingImageDestructor>,
													  GraphicsFixture>);
struct NoCommandsDefault {
	NoCommandsDefault() = delete;
};
struct NoCommandsMove {
	NoCommandsMove() noexcept = default;
	NoCommandsMove(NoCommandsMove&&) = delete;
};
struct NoCommandsAssignment {
	NoCommandsAssignment() noexcept = default;
	NoCommandsAssignment(NoCommandsAssignment&&) noexcept = default;
	NoCommandsAssignment& operator=(NoCommandsAssignment&&) = delete;
};
struct ThrowingCommandsDestructor {
	~ThrowingCommandsDestructor() noexcept(false);
};
static_assert(!renderer::RendererViewportTypesConcept<TypesFixture<ImageFixture, NoCommandsDefault>,
													  GraphicsFixture>);
static_assert(!renderer::RendererViewportTypesConcept<TypesFixture<ImageFixture, NoCommandsMove>,
													  GraphicsFixture>);
static_assert(!renderer::RendererViewportTypesConcept<
			  TypesFixture<ImageFixture, NoCommandsAssignment>, GraphicsFixture>);
static_assert(!renderer::RendererViewportTypesConcept<
			  TypesFixture<ImageFixture, ThrowingCommandsDestructor>, GraphicsFixture>);
struct NoPreparedDefault {
	NoPreparedDefault() = delete;
};
struct NoPreparedMove {
	NoPreparedMove() noexcept = default;
	NoPreparedMove(NoPreparedMove&&) = delete;
};
struct NoPreparedAssignment {
	NoPreparedAssignment() noexcept = default;
	NoPreparedAssignment(NoPreparedAssignment&&) noexcept = default;
	NoPreparedAssignment& operator=(NoPreparedAssignment&&) = delete;
};
struct ThrowingPreparedDestructor {
	~ThrowingPreparedDestructor() noexcept(false);
};
static_assert(!renderer::RendererViewportTypesConcept<
			  TypesFixture<ImageFixture, CommandsFixture, NoPreparedDefault>, GraphicsFixture>);
static_assert(!renderer::RendererViewportTypesConcept<
			  TypesFixture<ImageFixture, CommandsFixture, NoPreparedMove>, GraphicsFixture>);
static_assert(!renderer::RendererViewportTypesConcept<
			  TypesFixture<ImageFixture, CommandsFixture, NoPreparedAssignment>, GraphicsFixture>);
static_assert(
	!renderer::RendererViewportTypesConcept<
		TypesFixture<ImageFixture, CommandsFixture, ThrowingPreparedDestructor>, GraphicsFixture>);
struct IncompleteEncoder;
struct IncompleteEncoderTypes : TypesFixture<> {
	using Encoder = IncompleteEncoder;
};
static_assert(!renderer::RendererViewportTypesConcept<IncompleteEncoderTypes, GraphicsFixture>);
struct ThrowingEncoderDestructor {
	~ThrowingEncoderDestructor() noexcept(false);
};
struct ThrowingEncoderTypes : TypesFixture<> {
	using Encoder = ThrowingEncoderDestructor;
};
static_assert(!renderer::RendererViewportTypesConcept<ThrowingEncoderTypes, GraphicsFixture>);

#if FLOW_UI_DEV_MODE
#define FLOWUI_H04_VIEWPORT_CAPTURE_FIELD(memberName)                                       \
	struct InvalidCapture_##memberName : CaptureFixture<ImageFixture> {                     \
		void memberName() noexcept;                                                         \
	};                                                                                      \
	struct StaticCapture_##memberName : CaptureFixture<ImageFixture> {                      \
		static inline decltype(CaptureFixture<ImageFixture>::memberName) memberName{};      \
	};                                                                                      \
	struct StaticCaptureTypes_##memberName : TypesFixture<> {                               \
		using DevCapture = StaticCapture_##memberName;                                      \
	};                                                                                      \
	static_assert(!renderer::RendererViewportTypesConcept<StaticCaptureTypes_##memberName,  \
														  GraphicsFixture>);                \
	struct WrongCapture_##memberName : CaptureFixture<ImageFixture> {                       \
		uint8_t memberName = 0;                                                             \
	};                                                                                      \
	struct InvalidCaptureTypes_##memberName : TypesFixture<> {                              \
		using DevCapture = InvalidCapture_##memberName;                                     \
	};                                                                                      \
	struct WrongCaptureTypes_##memberName : TypesFixture<> {                                \
		using DevCapture = WrongCapture_##memberName;                                       \
	};                                                                                      \
	static_assert(!renderer::RendererViewportTypesConcept<InvalidCaptureTypes_##memberName, \
														  GraphicsFixture>);                \
	static_assert(                                                                          \
		!renderer::RendererViewportTypesConcept<WrongCaptureTypes_##memberName, GraphicsFixture>)
FLOWUI_H04_VIEWPORT_CAPTURE_FIELD(image);
FLOWUI_H04_VIEWPORT_CAPTURE_FIELD(texture);
FLOWUI_H04_VIEWPORT_CAPTURE_FIELD(source_generation);
FLOWUI_H04_VIEWPORT_CAPTURE_FIELD(source_frame);
FLOWUI_H04_VIEWPORT_CAPTURE_FIELD(submission);
FLOWUI_H04_VIEWPORT_CAPTURE_FIELD(frame_slot);
FLOWUI_H04_VIEWPORT_CAPTURE_FIELD(format);
FLOWUI_H04_VIEWPORT_CAPTURE_FIELD(recorded);

#undef FLOWUI_H04_VIEWPORT_CAPTURE_FIELD
struct NoncopyableCapture : CaptureFixture<ImageFixture> {
	NoncopyableCapture() noexcept = default;
	NoncopyableCapture(NoncopyableCapture&&) noexcept = default;
	NoncopyableCapture& operator=(NoncopyableCapture&&) noexcept = default;
	NoncopyableCapture& operator=(const NoncopyableCapture&) = delete;
};
struct NoncopyableCaptureTypes : TypesFixture<> {
	using DevCapture = NoncopyableCapture;
};
static_assert(!renderer::RendererViewportTypesConcept<NoncopyableCaptureTypes, GraphicsFixture>);
static_assert(std::is_copy_assignable_v<TypesFixture<>::DevCapture>);
#else
struct NoDevelopmentCaptureTypes : TypesFixture<> {
	using DevCapture = void;
};
static_assert(renderer::RendererViewportTypesConcept<NoDevelopmentCaptureTypes, GraphicsFixture>);
struct NoDevelopmentImageView : ImageFixture {
	void view() noexcept;
};
static_assert(
	renderer::RendererViewportTypesConcept<TypesFixture<NoDevelopmentImageView>, GraphicsFixture>);
#endif

struct StorageFixture {};
struct DeviceFixture {};
struct RecordingFixture {};
using Targets = TypesFixture<>::TargetGeneration;
using Capture = TypesFixture<>::DevCapture;
/** Explicit test controller interface; implementations are never invoked. */
struct ControllerOperationsFixture {
	[[nodiscard]] Result<renderer::ViewportOutputConfiguration>
	viewportConfiguration(const NativeViewportCreateInfo*) const noexcept;
	[[nodiscard]] Targets buildTargets(uint32_t, uint32_t, storage::PixelFormat,
									   storage::ImageUsage);
	void discardUnpublished(Targets&&) noexcept;
	void reserveRetirement();
	void retireTargets(Targets&&);
	void collectRetired();
	void destroyEncoder(managers::ViewportRecord&);
	void prepareTargetCommands(managers::ViewportRecord&, const storage::FrameToken&);
	void prepareNativeInputs(managers::ViewportRecord&, const storage::FrameToken&);
	void encodeCommon(managers::ViewportRecord&, const storage::FrameToken&);
	[[nodiscard]] bool supports_dev_capture(storage::PixelFormat) const noexcept;
	[[nodiscard]] Capture create_dev_capture(uint32_t, uint32_t, storage::PixelFormat);
	[[nodiscard]] bool retire_dev_capture(Capture&) noexcept;
	void discard_dev_capture(Capture&) noexcept;
	void collect_dev_captures() noexcept;
#if FLOWUI_VIEWPORT_INTEROP
	void commitNativeAccesses(uint64_t) noexcept;
	void cancelNativeAccesses(uint64_t) noexcept;
#endif
};
struct ControllerFixture : managers::ViewportRegistry, ControllerOperationsFixture {
	ControllerFixture(StorageFixture&, DeviceFixture&, WindowId, uint32_t);
};
template <typename Controller = ControllerFixture, typename Types = TypesFixture<>>
struct RendererFixture {
	struct Manifest {
		using ViewportController = Controller;
		using DeviceContext = DeviceFixture;
		using ViewportTypes = Types;
	};
	using DeviceContext = DeviceFixture;
	using UiEncoder = typename Types::Encoder;
	using ViewportRecordingContext = RecordingFixture;
	struct WindowState {};
	[[nodiscard]] renderer::RendererViewportCapabilities viewportCapabilities() const noexcept;
	[[nodiscard]] Status validateViewport(const ViewPortCreateInfo&, PixelExtent) const noexcept;
	[[nodiscard]] Status prepareCommonViewport(WindowState&, ViewPortManager&,
											   const storage::FrameToken&) noexcept;
	[[nodiscard]] Status encodeCommonViewport(ViewPortManager&,
											  const storage::FrameToken&) noexcept;
	[[nodiscard]] Status recordViewport(ViewPortManager&, const RecordingFixture&) noexcept;
	void cancelViewport(ViewPortManager&, uint64_t) noexcept;
	[[nodiscard]] Status initializeViewportManager(ViewPortManager&, storage::StorageBinding&,
												   WindowId, uint32_t,
												   MissingVisualPolicy) noexcept;
	[[nodiscard]] Status beginViewportFrame(ViewPortManager&, uint32_t) noexcept;
	[[nodiscard]] Status destroyViewportManager(ViewPortManager&) noexcept;
};
static_assert(renderer::RendererViewportConcept<RendererFixture<>, StorageFixture>);
static_assert(renderer::RendererViewportConcept<SelectedService, storage::ActiveStorageSystem>);

#define FLOWUI_H04_VIEWPORT_BAD_RENDERER(typeName, declaration) \
	struct typeName : RendererFixture<> {                       \
		declaration;                                            \
	};                                                          \
	static_assert(!renderer::RendererViewportConcept<typeName, StorageFixture>)
FLOWUI_H04_VIEWPORT_BAD_RENDERER(MissingManagerInitialization,
								 void initializeViewportManager(ViewPortManager&,
																storage::StorageBinding&, WindowId,
																uint32_t,
																MissingVisualPolicy) = delete);
FLOWUI_H04_VIEWPORT_BAD_RENDERER(WrongManagerInitialization,
								 int initializeViewportManager(ViewPortManager&,
															   storage::StorageBinding&, WindowId,
															   uint32_t,
															   MissingVisualPolicy) noexcept);
FLOWUI_H04_VIEWPORT_BAD_RENDERER(ThrowingManagerInitialization,
								 Status initializeViewportManager(ViewPortManager&,
																  storage::StorageBinding&,
																  WindowId, uint32_t,
																  MissingVisualPolicy));
FLOWUI_H04_VIEWPORT_BAD_RENDERER(MissingManagerFrameStart,
								 void beginViewportFrame(ViewPortManager&, uint32_t) = delete);
FLOWUI_H04_VIEWPORT_BAD_RENDERER(WrongManagerFrameStart,
								 int beginViewportFrame(ViewPortManager&, uint32_t) noexcept);
FLOWUI_H04_VIEWPORT_BAD_RENDERER(ThrowingManagerFrameStart,
								 Status beginViewportFrame(ViewPortManager&, uint32_t));
FLOWUI_H04_VIEWPORT_BAD_RENDERER(MissingManagerDestruction,
								 void destroyViewportManager(ViewPortManager&) = delete);
FLOWUI_H04_VIEWPORT_BAD_RENDERER(WrongManagerDestruction,
								 int destroyViewportManager(ViewPortManager&) noexcept);
FLOWUI_H04_VIEWPORT_BAD_RENDERER(ThrowingManagerDestruction,
								 Status destroyViewportManager(ViewPortManager&));
FLOWUI_H04_VIEWPORT_BAD_RENDERER(WrongManagerInitializationArguments,
								 Status initializeViewportManager(ViewPortManager&, StorageFixture&,
																  WindowId, uint32_t,
																  MissingVisualPolicy) noexcept);
FLOWUI_H04_VIEWPORT_BAD_RENDERER(WrongManagerFrameArguments,
								 Status beginViewportFrame(StorageFixture&, uint32_t) noexcept);
FLOWUI_H04_VIEWPORT_BAD_RENDERER(WrongManagerDestructionArguments,
								 Status destroyViewportManager(StorageFixture&) noexcept);
FLOWUI_H04_VIEWPORT_BAD_RENDERER(ForeignServiceDevice, using DeviceContext = StorageFixture);
FLOWUI_H04_VIEWPORT_BAD_RENDERER(ForeignServiceEncoder, using UiEncoder = StorageFixture);

#undef FLOWUI_H04_VIEWPORT_BAD_RENDERER

#define FLOWUI_H04_VIEWPORT_BAD_CONTROLLER(typeName, declaration) \
	struct typeName : ControllerFixture {                         \
		using ControllerFixture::ControllerFixture;               \
		declaration;                                              \
	};                                                            \
	static_assert(!renderer::RendererViewportConcept<RendererFixture<typeName>, StorageFixture>)
FLOWUI_H04_VIEWPORT_BAD_CONTROLLER(MissingNegotiation,
								   void viewportConfiguration(const NativeViewportCreateInfo*)
									   const = delete);
FLOWUI_H04_VIEWPORT_BAD_CONTROLLER(WrongNegotiation,
								   int viewportConfiguration(const NativeViewportCreateInfo*)
									   const noexcept);
FLOWUI_H04_VIEWPORT_BAD_CONTROLLER(
	ThrowingNegotiation, Result<renderer::ViewportOutputConfiguration> viewportConfiguration(
							 const NativeViewportCreateInfo*) const);
FLOWUI_H04_VIEWPORT_BAD_CONTROLLER(
	MutableNegotiation, Result<renderer::ViewportOutputConfiguration> viewportConfiguration(
							const NativeViewportCreateInfo*) noexcept);
FLOWUI_H04_VIEWPORT_BAD_CONTROLLER(MissingTargetBuild,
								   void buildTargets(uint32_t, uint32_t, storage::PixelFormat,
													 storage::ImageUsage) = delete);
FLOWUI_H04_VIEWPORT_BAD_CONTROLLER(WrongTargetBuild,
								   int buildTargets(uint32_t, uint32_t, storage::PixelFormat,
													storage::ImageUsage));
FLOWUI_H04_VIEWPORT_BAD_CONTROLLER(WrongTargetFamily,
								   std::vector<TextureHandle> buildTargets(uint32_t, uint32_t,
																		   storage::PixelFormat,
																		   storage::ImageUsage));
FLOWUI_H04_VIEWPORT_BAD_CONTROLLER(MissingTargetDiscard,
								   void discardUnpublished(Targets&&) = delete);
FLOWUI_H04_VIEWPORT_BAD_CONTROLLER(WrongTargetDiscard, int discardUnpublished(Targets&&) noexcept);
FLOWUI_H04_VIEWPORT_BAD_CONTROLLER(ThrowingTargetDiscard, void discardUnpublished(Targets&&));
FLOWUI_H04_VIEWPORT_BAD_CONTROLLER(MissingRetirementReserve, void reserveRetirement() = delete);
FLOWUI_H04_VIEWPORT_BAD_CONTROLLER(WrongRetirementReserve, int reserveRetirement());
FLOWUI_H04_VIEWPORT_BAD_CONTROLLER(MissingTargetRetire, void retireTargets(Targets&&) = delete);
FLOWUI_H04_VIEWPORT_BAD_CONTROLLER(WrongTargetRetire, int retireTargets(Targets&&));
FLOWUI_H04_VIEWPORT_BAD_CONTROLLER(MissingRetirementCollect, void collectRetired() = delete);
FLOWUI_H04_VIEWPORT_BAD_CONTROLLER(WrongRetirementCollect, int collectRetired());
FLOWUI_H04_VIEWPORT_BAD_CONTROLLER(MissingEncoderDestroy,
								   void destroyEncoder(managers::ViewportRecord&) = delete);
FLOWUI_H04_VIEWPORT_BAD_CONTROLLER(WrongEncoderDestroy,
								   int destroyEncoder(managers::ViewportRecord&));
FLOWUI_H04_VIEWPORT_BAD_CONTROLLER(MissingTargetCommands,
								   void prepareTargetCommands(managers::ViewportRecord&,
															  const storage::FrameToken&) = delete);
FLOWUI_H04_VIEWPORT_BAD_CONTROLLER(WrongTargetCommands,
								   int prepareTargetCommands(managers::ViewportRecord&,
															 const storage::FrameToken&));
FLOWUI_H04_VIEWPORT_BAD_CONTROLLER(MissingNativeInputs,
								   void prepareNativeInputs(managers::ViewportRecord&,
															const storage::FrameToken&) = delete);
FLOWUI_H04_VIEWPORT_BAD_CONTROLLER(WrongNativeInputs,
								   int prepareNativeInputs(managers::ViewportRecord&,
														   const storage::FrameToken&));
FLOWUI_H04_VIEWPORT_BAD_CONTROLLER(MissingCommonEncode,
								   void encodeCommon(managers::ViewportRecord&,
													 const storage::FrameToken&) = delete);
FLOWUI_H04_VIEWPORT_BAD_CONTROLLER(WrongCommonEncode, int encodeCommon(managers::ViewportRecord&,
																	   const storage::FrameToken&));

struct WrongControllerConstructor : ControllerFixture {
	WrongControllerConstructor(StorageFixture&, RecordingFixture&, WindowId, uint32_t);
};
static_assert(!renderer::RendererViewportConcept<RendererFixture<WrongControllerConstructor>,
												 StorageFixture>);
struct ForeignRegistryController : ControllerOperationsFixture {
	ForeignRegistryController(StorageFixture&, DeviceFixture&, WindowId, uint32_t);
};
static_assert(
	!renderer::RendererViewportConcept<RendererFixture<ForeignRegistryController>, StorageFixture>);
struct ThrowingControllerDestructor : ControllerFixture {
	using ControllerFixture::ControllerFixture;
	~ThrowingControllerDestructor() noexcept(false);
};
static_assert(!renderer::RendererViewportConcept<RendererFixture<ThrowingControllerDestructor>,
												 StorageFixture>);

#if FLOW_UI_DEV_MODE
FLOWUI_H04_VIEWPORT_BAD_CONTROLLER(MissingCaptureSupport,
								   void supports_dev_capture(storage::PixelFormat) const = delete);
FLOWUI_H04_VIEWPORT_BAD_CONTROLLER(WrongCaptureSupport,
								   int supports_dev_capture(storage::PixelFormat) const noexcept);
FLOWUI_H04_VIEWPORT_BAD_CONTROLLER(ThrowingCaptureSupport,
								   bool supports_dev_capture(storage::PixelFormat) const);
FLOWUI_H04_VIEWPORT_BAD_CONTROLLER(MutableCaptureSupport,
								   bool supports_dev_capture(storage::PixelFormat) noexcept);
FLOWUI_H04_VIEWPORT_BAD_CONTROLLER(MissingCaptureCreate,
								   void create_dev_capture(uint32_t, uint32_t,
														   storage::PixelFormat) = delete);
FLOWUI_H04_VIEWPORT_BAD_CONTROLLER(WrongCaptureCreate,
								   int create_dev_capture(uint32_t, uint32_t,
														  storage::PixelFormat));
FLOWUI_H04_VIEWPORT_BAD_CONTROLLER(MissingCaptureRetire,
								   void retire_dev_capture(Capture&) = delete);
FLOWUI_H04_VIEWPORT_BAD_CONTROLLER(WrongCaptureRetire, int retire_dev_capture(Capture&) noexcept);
FLOWUI_H04_VIEWPORT_BAD_CONTROLLER(ThrowingCaptureRetire, bool retire_dev_capture(Capture&));
FLOWUI_H04_VIEWPORT_BAD_CONTROLLER(MissingCaptureDiscard,
								   void discard_dev_capture(Capture&) = delete);
FLOWUI_H04_VIEWPORT_BAD_CONTROLLER(WrongCaptureDiscard, int discard_dev_capture(Capture&) noexcept);
FLOWUI_H04_VIEWPORT_BAD_CONTROLLER(ThrowingCaptureDiscard, void discard_dev_capture(Capture&));
FLOWUI_H04_VIEWPORT_BAD_CONTROLLER(MissingCaptureCollect, void collect_dev_captures() = delete);
FLOWUI_H04_VIEWPORT_BAD_CONTROLLER(WrongCaptureCollect, int collect_dev_captures() noexcept);
FLOWUI_H04_VIEWPORT_BAD_CONTROLLER(ThrowingCaptureCollect, void collect_dev_captures());

#endif
#if FLOWUI_VIEWPORT_INTEROP
FLOWUI_H04_VIEWPORT_BAD_CONTROLLER(MissingNativeCommit,
								   void commitNativeAccesses(uint64_t) = delete);
FLOWUI_H04_VIEWPORT_BAD_CONTROLLER(WrongNativeCommit, int commitNativeAccesses(uint64_t) noexcept);
FLOWUI_H04_VIEWPORT_BAD_CONTROLLER(ThrowingNativeCommit, void commitNativeAccesses(uint64_t));
FLOWUI_H04_VIEWPORT_BAD_CONTROLLER(MissingNativeCancel,
								   void cancelNativeAccesses(uint64_t) = delete);
FLOWUI_H04_VIEWPORT_BAD_CONTROLLER(WrongNativeCancel, int cancelNativeAccesses(uint64_t) noexcept);
FLOWUI_H04_VIEWPORT_BAD_CONTROLLER(ThrowingNativeCancel, void cancelNativeAccesses(uint64_t));

#endif
#undef FLOWUI_H04_VIEWPORT_BAD_CONTROLLER

struct MissingEncoderObservation {};
struct WrongEncoderObservation {
	void appendDevMemorySamples(devSystems::MemorySampleSink&,
								const OtherPreparedFixture*) const noexcept;
};
struct WrongEncoderResult {
	int appendDevMemorySamples(devSystems::MemorySampleSink&,
							   const PreparedFixture*) const noexcept;
};
struct ThrowingEncoderObservation {
	void appendDevMemorySamples(devSystems::MemorySampleSink&, const PreparedFixture*) const;
};
struct MutableEncoderObservation {
	void appendDevMemorySamples(devSystems::MemorySampleSink&, const PreparedFixture*) noexcept;
};
#define FLOWUI_H04_VIEWPORT_ENCODER_OBSERVATION(typeName)                                        \
	renderer::RendererViewportConcept<                                                           \
		RendererFixture<ControllerFixture,                                                       \
						TypesFixture<ImageFixture, CommandsFixture, PreparedFixture, typeName>>, \
		StorageFixture>
#if FLOW_UI_DEV_MODE && FLOWUI_DEV_MEMORY_LEVEL >= 2
static_assert(!FLOWUI_H04_VIEWPORT_ENCODER_OBSERVATION(MissingEncoderObservation));
static_assert(!FLOWUI_H04_VIEWPORT_ENCODER_OBSERVATION(WrongEncoderObservation));
static_assert(!FLOWUI_H04_VIEWPORT_ENCODER_OBSERVATION(WrongEncoderResult));
static_assert(!FLOWUI_H04_VIEWPORT_ENCODER_OBSERVATION(ThrowingEncoderObservation));
static_assert(!FLOWUI_H04_VIEWPORT_ENCODER_OBSERVATION(MutableEncoderObservation));
#else
static_assert(FLOWUI_H04_VIEWPORT_ENCODER_OBSERVATION(MissingEncoderObservation));
static_assert(FLOWUI_H04_VIEWPORT_ENCODER_OBSERVATION(WrongEncoderObservation));
static_assert(FLOWUI_H04_VIEWPORT_ENCODER_OBSERVATION(WrongEncoderResult));
static_assert(FLOWUI_H04_VIEWPORT_ENCODER_OBSERVATION(ThrowingEncoderObservation));
static_assert(FLOWUI_H04_VIEWPORT_ENCODER_OBSERVATION(MutableEncoderObservation));
#endif
#undef FLOWUI_H04_VIEWPORT_ENCODER_OBSERVATION

struct AssociatedNativeRenderer {
	using GraphicsTypes = GraphicsFixture;
};
struct NativeApiFixture {
	using Renderer = AssociatedNativeRenderer;
	using GraphicsTypes = GraphicsFixture;
	static constexpr uint32_t contractRevision = renderer::nativeViewportContractRevision;
	struct CreateInfo {};
	struct Producer {};
	enum class ReleaseReason : uint8_t { Removed };
	[[nodiscard]] renderer::NativeViewportCapabilities nativeViewportCapabilities() const noexcept;
	[[nodiscard]] Status validateNativeViewport(const CreateInfo&) const noexcept;
	[[nodiscard]] Result<bool> registerNativeProducer(ViewPortManager&, ::FlowUi::ResourceKey,
													  const CreateInfo&,
													  std::unique_ptr<Producer>) noexcept;
	[[nodiscard]] Status prepareNativeViewport(ViewPortManager&,
											   const storage::FrameToken&) noexcept;
	[[nodiscard]] Result<bool> detachNativeViewport(ViewPortManager&, ::FlowUi::ResourceKey,
													ReleaseReason) noexcept;
};
static_assert(renderer::NativeViewportApiConcept<NativeApiFixture, AssociatedNativeRenderer>);
struct ForeignNativeRendererApi : NativeApiFixture {
	using Renderer = DeviceFixture;
};
struct ForeignNativeGraphicsApi : NativeApiFixture {
	using GraphicsTypes = DeviceFixture;
};
static_assert(
	!renderer::NativeViewportApiConcept<ForeignNativeRendererApi, AssociatedNativeRenderer>);
static_assert(
	!renderer::NativeViewportApiConcept<ForeignNativeGraphicsApi, AssociatedNativeRenderer>);

struct ManifestFixture {
	using Service = typename SelectedService::Manifest::Service;
	using GraphicsTypes = typename SelectedService::Manifest::GraphicsTypes;
	using ResourceOps = typename SelectedService::Manifest::ResourceOps;
	using ViewportTypes = typename SelectedService::Manifest::ViewportTypes;
	using ViewportController = typename SelectedService::Manifest::ViewportController;
	using DeviceContext = typename SelectedService::Manifest::DeviceContext;
	using CommandBuffer = typename SelectedService::Manifest::CommandBuffer;
	using Options = typename SelectedService::Manifest::Options;
	static constexpr uint32_t contractRevision = renderer::rendererServiceContractRevision;
	static constexpr uint32_t packetRevision = SelectedService::Manifest::packetRevision;
	static constexpr uint32_t commonViewportRevision =
		SelectedService::Manifest::commonViewportRevision;
	static constexpr uint32_t resourceOpsRevision = SelectedService::Manifest::resourceOpsRevision;
	static constexpr uint32_t storageBridgeRevision =
		renderer::rendererStorageBridgeContractRevision;
	static constexpr uint32_t platformBridgeRevision =
		SelectedService::Manifest::platformBridgeRevision;
	static constexpr auto requiredFeatures = SelectedService::Manifest::requiredFeatures;
	static constexpr auto supportedFeatures = SelectedService::Manifest::supportedFeatures;
	static constexpr auto providerIdentity = SelectedService::Manifest::providerIdentity;
	static constexpr bool visualRenderingAvailable =
		SelectedService::Manifest::visualRenderingAvailable;
	static constexpr bool nativeViewportAvailable =
		SelectedService::Manifest::nativeViewportAvailable;
	static constexpr auto initializationModel = SelectedService::Manifest::initializationModel;
};
static_assert(renderer::RendererManifestConcept<ManifestFixture>);
#define FLOWUI_H04_VIEWPORT_MANIFEST_ALIAS(aliasName)      \
	struct MissingManifest_##aliasName : ManifestFixture { \
	private:                                               \
		using aliasName = void;                            \
	};                                                     \
	static_assert(!renderer::RendererManifestConcept<MissingManifest_##aliasName>)
FLOWUI_H04_VIEWPORT_MANIFEST_ALIAS(ViewportController);
FLOWUI_H04_VIEWPORT_MANIFEST_ALIAS(DeviceContext);
FLOWUI_H04_VIEWPORT_MANIFEST_ALIAS(CommandBuffer);

#undef FLOWUI_H04_VIEWPORT_MANIFEST_ALIAS
struct StaleServiceManifest : ManifestFixture {
	static constexpr uint32_t contractRevision = 3u;
};
struct StaleStorageBridgeManifest : ManifestFixture {
	static constexpr uint32_t storageBridgeRevision = 1u;
};
struct MutableBridgeRevision : ManifestFixture {
	static inline uint32_t storageBridgeRevision = renderer::rendererStorageBridgeContractRevision;
};
struct WrongBridgeRevisionWidth : ManifestFixture {
	static constexpr uint64_t storageBridgeRevision =
		renderer::rendererStorageBridgeContractRevision;
};
static_assert(!renderer::RendererManifestConcept<StaleServiceManifest>);
static_assert(!renderer::RendererManifestConcept<StaleStorageBridgeManifest>);
static_assert(!renderer::RendererManifestConcept<MutableBridgeRevision>);
static_assert(!renderer::RendererManifestConcept<WrongBridgeRevisionWidth>);

/** A runtime-produced current revision has the right value/type but is not a package constant. */
[[nodiscard]] inline uint32_t runtimeRevisionValue(uint32_t revision) noexcept {
	return revision;
}
struct RuntimeServiceRevision : ManifestFixture {
	inline static const uint32_t contractRevision =
		runtimeRevisionValue(renderer::rendererServiceContractRevision);
};
struct RuntimeBridgeRevision : ManifestFixture {
	inline static const uint32_t storageBridgeRevision =
		runtimeRevisionValue(renderer::rendererStorageBridgeContractRevision);
};
static_assert(!renderer::RendererManifestConcept<RuntimeServiceRevision>);
static_assert(!renderer::RendererManifestConcept<RuntimeBridgeRevision>);

} // namespace FlowUi::test::h04ViewportContracts
