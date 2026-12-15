#include "FlowUi/Private/Core/providerSelection/renderer/RendererServiceSelection.hpp"
#include "FlowUi/Public/Core/application/RendererBuildInfo.hpp"
#include "FlowUi/Public/Providers/renderer/vulkan/Configuration.hpp"
#include "FlowUi/Public/Core/managers/ViewPortManager.hpp"
#include "../RuntimeVerification/PublicFixture.hpp"
#include "TestHarness.hpp"

#include <type_traits>

namespace {
namespace renderer = FlowUi::detail::renderer;
using Service = renderer::ActiveRendererService;
static_assert(
	renderer::RendererConcept<Service, FlowUi::detail::platform::ActivePlatformProviderService,
							  FlowUi::detail::storage::ActiveStorageSystem,
							  renderer::ActiveRendererPlatformBridge>);
static_assert(FlowUi::detail::render::renderPacketRevision == 4u);
static_assert(renderer::rendererServiceContractRevision == 6u);
static_assert(renderer::rendererViewportContractRevision == 5u);
static_assert(!std::is_default_constructible_v<FlowUi::detail::render::FinalizedRenderPacket>);
static_assert(!std::is_constructible_v<FlowUi::detail::render::FinalizedRenderPacket,
									   FlowUi::detail::render::RenderPacket>);
static_assert(
	std::is_same_v<decltype(std::declval<FlowUi::detail::render::FinalizedRenderPacket&>().view()),
				   const FlowUi::detail::render::RenderPacket&>);
static_assert(!std::is_copy_constructible_v<Service::PresentableOutput>);
static_assert(std::is_nothrow_move_constructible_v<Service::PresentableOutput>);
static_assert(!std::is_constructible_v<FlowUi::detail::storage::CompletionProof,
									   FlowUi::detail::storage::SubmissionToken>);

template <typename Base>
struct ManifestFacts {
	using Service = typename Base::Service;
	using GraphicsTypes = typename Base::GraphicsTypes;
	using ResourceOps = typename Base::ResourceOps;
	using ViewportTypes = typename Base::ViewportTypes;
	using ViewportController = typename Base::ViewportController;
	using DeviceContext = typename Base::DeviceContext;
	using CommandBuffer = typename Base::CommandBuffer;
	using Options = typename Base::Options;
	static constexpr uint32_t contractRevision = Base::contractRevision;
	static constexpr uint32_t packetRevision = Base::packetRevision;
	static constexpr uint32_t commonViewportRevision = Base::commonViewportRevision;
	static constexpr uint32_t resourceOpsRevision = Base::resourceOpsRevision;
	static constexpr auto requiredFeatures = Base::requiredFeatures;
	static constexpr auto supportedFeatures = Base::supportedFeatures;
	static constexpr uint32_t storageBridgeRevision = Base::storageBridgeRevision;
	static constexpr uint32_t platformBridgeRevision = Base::platformBridgeRevision;
	static constexpr std::string_view providerIdentity = Base::providerIdentity;
	static constexpr bool nativeViewportAvailable = Base::nativeViewportAvailable;
	static constexpr bool visualRenderingAvailable = Base::visualRenderingAvailable;
	static constexpr bool mayDeferInitializationCancel = false;
	static constexpr bool mayDeferWindowAttach = false;
	static constexpr bool mayDeferSharedResources = false;
	static constexpr bool mayDeferWindowCreation = false;
	static constexpr bool mayDeferViewportInitialization = false;
	static constexpr bool mayDeferWindowCancel = false;
	static constexpr bool usesStartupUploadTickets = false;
	static constexpr bool mayDeferFrameStart = false;
	static constexpr bool mayDeferWindowDrain = false;
	static constexpr bool mayDeferTerminalRelease = false;
	static constexpr auto initializationModel = Base::initializationModel;
};
struct MutableRevision : ManifestFacts<Service::Manifest> {
	static inline uint32_t contractRevision = 1;
};
struct OldServiceRevision : ManifestFacts<Service::Manifest> {
	static constexpr uint32_t contractRevision = 1u;
};
struct OldPacketRevision : ManifestFacts<Service::Manifest> {
	static constexpr uint32_t packetRevision = 2u;
};
struct WrongPacketRevision : ManifestFacts<Service::Manifest> {
	static constexpr uint32_t packetRevision = 999;
};
struct MissingRequiredFeature : ManifestFacts<Service::Manifest> {
	static constexpr auto supportedFeatures = renderer::RendererFeature::None;
};
struct WrongRevision : ManifestFacts<Service::Manifest> {
	static constexpr uint32_t storageBridgeRevision = 999;
};
struct MutableCapability : ManifestFacts<Service::Manifest> {
	static inline bool nativeViewportAvailable = true;
};
struct EmptyIdentity : ManifestFacts<Service::Manifest> {
	static constexpr std::string_view providerIdentity{};
};
static_assert(renderer::RendererManifestConcept<ManifestFacts<Service::Manifest>>);
static_assert(!renderer::RendererManifestConcept<MutableRevision>);
static_assert(!renderer::RendererManifestConcept<WrongRevision>);
static_assert(!renderer::RendererManifestConcept<WrongPacketRevision>);
static_assert(!renderer::RendererManifestConcept<OldServiceRevision>);
static_assert(!renderer::RendererManifestConcept<OldPacketRevision>);
static_assert(!renderer::RendererManifestConcept<MissingRequiredFeature>);
static_assert(!renderer::RendererManifestConcept<MutableCapability>);
static_assert(!renderer::RendererManifestConcept<EmptyIdentity>);

void ownedStartupOptionsAndCompiledIdentity() {
	Service service;
	FlowUi::vulkan::Options options;
	options.requiredDeviceExtensions.emplace_back("VK_test_owned_requirements");
	options.requiredFeatures.geometryShader = VK_TRUE;
	FLOWUI_CHECK(service.configureOptions(options));
	options.requiredDeviceExtensions.front().assign("caller_replaced_this_string");
	options.requiredFeatures.geometryShader = VK_FALSE;
	FLOWUI_CHECK(service.deviceContext().options.requiredDeviceExtensions.front() ==
				 "VK_test_owned_requirements");
	FLOWUI_CHECK(service.deviceContext().options.requiredFeatures.geometryShader == VK_TRUE);
	options.requiredFeatures.geometryShader = 2u;
	FLOWUI_CHECK(!service.configureOptions(options));
	FLOWUI_CHECK(service.deviceContext().options.requiredFeatures.geometryShader == VK_TRUE);
	options.requiredDeviceExtensions.front().clear();
	FLOWUI_CHECK(!service.configureOptions(options));
	FLOWUI_CHECK(service.deviceContext().options.requiredDeviceExtensions.front() ==
				 "VK_test_owned_requirements");
	const auto information = FlowUi::rendererBuildInformation();
	FLOWUI_CHECK(information.providerIdentity == Service::Manifest::providerIdentity);
	FLOWUI_CHECK(information.contractRevision == Service::Manifest::contractRevision);
	FLOWUI_CHECK(information.nativeViewportAvailable == (FLOWUI_VIEWPORT_INTEROP != 0));
}

void acquiredOwnershipMovesAndAbandonsExactlyOnce() {
	struct Probe {
		const renderer::FrameAcquisition* current = nullptr;
		uint32_t abandoned = 0;
		bool valid = true;
	} probe;
	const auto hook = +[](void* context, const renderer::FrameAcquisition* owner,
						  renderer::AcquisitionLifetimeAction action) noexcept {
		auto& observed = *static_cast<Probe*>(context);
		if (action == renderer::AcquisitionLifetimeAction::Relocated)
			observed.current = owner;
		else {
			observed.valid &= observed.current == owner;
			++observed.abandoned;
			observed.current = nullptr;
		}
	};
	{
		renderer::FrameAcquisition first{7u, 0u, renderer::FrameAcquisitionState::Ready};
		renderer::RendererAcquisitionAccess::attach(first, &probe, hook);
		renderer::FrameAcquisition second(std::move(first));
		FLOWUI_CHECK(!first && second && probe.current == &second);
		renderer::FrameAcquisition third;
		third = std::move(second);
		FLOWUI_CHECK(!second && third && probe.current == &third);
	}
	FLOWUI_CHECK(probe.valid && probe.abandoned == 1u && probe.current == nullptr);
	{
		renderer::FrameAcquisition accepted;
		renderer::RendererAcquisitionAccess::attach(accepted, &probe, hook);
		renderer::RendererAcquisitionAccess::consume(accepted);
		probe.current = nullptr;
		FLOWUI_CHECK(!accepted);
	}
	FLOWUI_CHECK(probe.abandoned == 1u);
}

void invalidConfigurationsFailBeforeHostAcquisition() {
	FlowUi::AppConfig configuration;
	const auto checkRejected = [&] {
		const auto result = FlowUi::run(configuration, FlowUi::test::runtime::buildFixture);
		FLOWUI_CHECK(FlowUi::test::runtime::rejected(result).code ==
					 FlowUi::ErrorCode::RendererConfigurationInvalid);
	};
	for (const uint32_t count : {0u, FlowUi::maximumRendererFramesInFlight + 1u, UINT32_MAX}) {
		configuration.renderer.framesInFlight = count;
		checkRejected();
	}
	configuration.renderer.framesInFlight = FlowUi::maximumRendererFramesInFlight;
	configuration.renderer.initializationModel = FlowUi::RendererInitializationModel::Immediate;
	FLOWUI_CHECK(renderer::validateRendererConfiguration(configuration.renderer));
	configuration.renderer.presentMode = static_cast<FlowUi::PresentMode>(255u);
	checkRejected();
	configuration.renderer.presentMode = FlowUi::PresentMode::Fifo;
	configuration.renderer.initializationModel =
		static_cast<FlowUi::RendererInitializationModel>(255u);
	checkRejected();
}

void rejectsUnownedWorkBeforeNativeAccess() {
	Service service;
	Service::WindowState window{};
	FlowUi::ViewPortManager viewports;
	const auto initial = service.runtimeSnapshot();
	FLOWUI_CHECK(initial.state == renderer::RendererDomainState::Uninitialized);
	FLOWUI_CHECK(!initial.storageAttached);
	FLOWUI_CHECK(!service.drawable(window));
	FLOWUI_CHECK(!service.beginFrame(window));
	FLOWUI_CHECK(!service.acquireFrame(window, FlowUi::MainWindowId));
	FLOWUI_CHECK(!service.submit(window, {}, 0));
	FLOWUI_CHECK(service.cancelFrame(window, {}, viewports));
	FLOWUI_CHECK(service.runtimeSnapshot().state == renderer::RendererDomainState::Uninitialized);
}

void failedPresentationConsumesItsCapability() {
	Service service;
	Service::WindowState window{};
	Service::PresentableOutput output{};
	const auto presented = service.present(window, std::move(output));
	FLOWUI_CHECK(!presented);
	FLOWUI_CHECK(!output);
	Service::PresentableOutput moved(std::move(output));
	FLOWUI_CHECK(!moved);
	FLOWUI_CHECK(!output);
	FLOWUI_CHECK(service.runtimeSnapshot().state == renderer::RendererDomainState::Uninitialized);
}

void bootstrapRejectsDetachedTypedHostTransactionally() {
	Service service;
	FlowUi::detail::platform::ActivePlatformProviderService platform;
	FlowUi::detail::platform::ActivePlatformProviderService::WindowState host{};
	renderer::ActiveRendererPlatformBridge bridge;
	Service::WindowState window{};
	const auto initialized =
		service.initializeDomain(bridge, platform, platform.presentationTarget(host), window, {});
	FLOWUI_CHECK(!initialized);
	FLOWUI_CHECK(service.runtimeSnapshot().state == renderer::RendererDomainState::Uninitialized);
	FLOWUI_CHECK(!service.resourceOps().ready());
	FLOWUI_CHECK(service.drainDomain());
	FLOWUI_CHECK(service.destroyDrained());
	FLOWUI_CHECK(service.runtimeSnapshot().state == renderer::RendererDomainState::Destroyed);
	FLOWUI_CHECK(service.destroyDrained());
}
} // namespace

int main() {
	FlowUi::test::Runner runner;
	runner.run("invalid renderer configuration rejects before host acquisition",
			   invalidConfigurationsFailBeforeHostAcquisition);
	runner.run("Owned startup requirements and linked renderer identity",
			   ownedStartupOptionsAndCompiledIdentity);
	runner.run("Acquired image move and abandonment ownership",
			   acquiredOwnershipMovesAndAbandonsExactlyOnce);
	runner.run("unowned work is rejected before native access",
			   rejectsUnownedWorkBeforeNativeAccess);
	runner.run("presentation failure consumes output authority",
			   failedPresentationConsumesItsCapability);
	runner.run("detached bootstrap rolls back without native acquisition",
			   bootstrapRejectsDetachedTypedHostTransactionally);
	return runner.finish();
}
