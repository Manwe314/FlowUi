#include "FlowUi/Private/Core/managers/storage/ResourceKeyNormalization.hpp"
#include "FlowUi/Public/Core/graphics/TextureRef.hpp"
#include "TestHarness.hpp"
#include <array>
#include <iostream>
#include <string>
#include <type_traits>
#if FLOW_UI_DEV_MODE
#include "FlowUi/Private/Core/application/AppRuntime.hpp"
#include "devSystems/devMonitoringAndReporting/errors/DevError.hpp"
#include "devSystems/devMonitoringAndReporting/reporting/DevDiagnosticsReporting.hpp"
#include "devSystems/devMonitoringAndReporting/reporting/DevErrorReporting.hpp"
#endif
namespace {
using namespace FlowUi;
namespace managerStorage = FlowUi::detail::managerStorage;
constexpr ResourceKey save{"save"};
constexpr auto staticTexture = TextureRef::fromStable(ResourceDomain::Image, "hero");
static_assert(staticTexture.sourceKey.value == ResourceKey{"hero"}.value);
static_assert(save.value == 0x096a5e18bf857c28ull);
static_assert(ResourceKey{"a"}.value == 0xaf63dc4c8601ec8cull);
static_assert(ResourceKey{"hello"}.value == 0xa430d84680aabd0bull);
static_assert(ResourceKey{""}.value == 0);
static_assert(ResourceKey{"a\0b"}.value ==
			  ResourceKey::fromName(std::string_view{"a\0b", 3}).value);
static_assert(std::is_trivially_copyable_v<ResourceKey>);
static_assert(std::is_trivially_destructible_v<ResourceKey>);
static_assert(std::is_trivially_copyable_v<TextureRef>);
static_assert(!std::is_convertible_v<std::string_view, ResourceKey>);
static_assert(!std::is_constructible_v<ResourceKey, uint64_t>);
void constructionAndScope() {
	std::string runtimeName = "save";
	FLOWUI_CHECK(ResourceKey::fromName(runtimeName).value == save.value);
	const std::array<ResourceDomain, 9> domains{
		ResourceDomain::Image,		ResourceDomain::Icon,	  ResourceDomain::Font,
		ResourceDomain::AppAction,	ResourceDomain::UiAction, ResourceDomain::Shortcut,
		ResourceDomain::InputField, ResourceDomain::Theme,	  ResourceDomain::Viewport};
	for (const auto domain : domains) {
		const auto qualified = save.withDomain(domain).inWindow(42);
		FLOWUI_CHECK(qualified.value == save.value);
		const auto normalized = managerStorage::normalizeResourceKey(
			save, domain, managerStorage::ResourceScope::WindowLocal, 42);
		FLOWUI_CHECK(normalized && normalized->name == save.value && normalized->window == 42);
		FLOWUI_CHECK(!managerStorage::normalizeResourceKey(
			qualified, domain, managerStorage::ResourceScope::AppShared));
		FLOWUI_CHECK(!managerStorage::normalizeResourceKey(
			qualified, domain, managerStorage::ResourceScope::WindowLocal, 43));
	}
	FLOWUI_CHECK(!managerStorage::normalizeResourceKey({}, ResourceDomain::Image,
													   managerStorage::ResourceScope::AppShared));
	FLOWUI_CHECK(!managerStorage::normalizeResourceKey(save.withDomain(ResourceDomain::Icon),
													   ResourceDomain::Image,
													   managerStorage::ResourceScope::AppShared));
	FLOWUI_CHECK(!ResourceKey::fromValue(save.value, 0));
	FLOWUI_CHECK(ResourceKey::fromValue(save.value, ResourceKeyFormatVersion).value == save.value);
	const char highBytes[]{static_cast<char>(0xff), static_cast<char>(0x80)};
	FLOWUI_CHECK(ResourceKey::fromName(std::string_view{highBytes, 2}).value ==
				 0x0a9a2607b6f6e56aull);
	std::cout << "ResourceKey size=" << sizeof(ResourceKey) << " alignment=" << alignof(ResourceKey)
			  << " TextureRef size=" << sizeof(TextureRef) << '\n';
}
void retainedSource() {
	std::string mutableName = "retained-runtime-texture";
	const auto source = TextureRef::fromStable(ResourceDomain::Image,
											   ResourceKey::fromName(mutableName).inWindow(12));
	mutableName.assign(512, 'x');
	FLOWUI_CHECK(source.sourceKey.value == ResourceKey{"retained-runtime-texture"}.value);
	FLOWUI_CHECK(source.sourceKey.window == 12);
#if FLOW_UI_DEV_MODE
	FLOWUI_CHECK(source.sourceKey.debugName == "retained-runtime-texture");
	auto collision = ResourceKey::fromName("unregistered-conflicting-spelling");
	collision.value = source.sourceKey.value;
	FLOWUI_CHECK(!managerStorage::validateResourceKey(collision));
#else
	auto sameToken = ResourceKey::fromValue(source.sourceKey.value, ResourceKeyFormatVersion);
	FLOWUI_CHECK(managerStorage::validateResourceKey(sameToken));
#endif
}
#if FLOW_UI_DEV_MODE
void handledOutcomeWithoutAppObserver() {
	devSystems::DevErrorMonitoring monitoring{};
	if (monitoring.config().level == devSystems::DevErrorCaptureLevel::Disabled)
		return;
	devSystems::DevErrorReporting reporting(monitoring);
	const auto error = makeError(ErrorCode::ResourceNotFound, ErrorSite::ImageLookup);
	managerStorage::reportResourceRequestFailure(
		ErrorEventView{.error = error,
					   .kind = ErrorEventKind::Resolved,
					   .resolution = ErrorResolution::Skipped},
		ResourceKey{"standalone-handled-miss"}.withDomain(ResourceDomain::Image));
	const auto pending = monitoring.resourceRequestSnapshot();
	FLOWUI_CHECK(pending.size() == 1);
	reporting.consumeThrough(1);
	const auto investigation = reporting.diagnostics_investigation();
	FLOWUI_CHECK(investigation && investigation->occurrences.size() == 1);
	const auto& occurrence = investigation->occurrences.front();
	FLOWUI_CHECK(occurrence.id == pending.front().occurrence);
	FLOWUI_CHECK(occurrence.resolution == ErrorResolution::Skipped);
	FLOWUI_CHECK(occurrence.steps.size() == 2);
	FLOWUI_CHECK(occurrence.resourceRequests.size() == 1);
}
void handledOutcomeThroughAppObserverIsNotDuplicated() {
	devSystems::DevErrorMonitoring monitoring{};
	if (monitoring.config().level == devSystems::DevErrorCaptureLevel::Disabled)
		return;
	devSystems::DevErrorReporting reporting(monitoring);
	uint32_t reported = 0;
	detail::app_runtime::AppErrorObserver observer(
		ErrorObserverConfig{.sink = {.userData = &reported,
									 .callback =
										 [](void* destination, const ErrorEventView&) noexcept {
											 ++*static_cast<uint32_t*>(destination);
										 }},
							.mode = ErrorReportingMode::SinkOnly},
		&monitoring);
	managerStorage::reportResourceRequestFailure(
		ErrorEventView{.error = makeError(ErrorCode::ResourceNotFound, ErrorSite::ImageLookup),
					   .kind = ErrorEventKind::Resolved,
					   .resolution = ErrorResolution::UsedFallback},
		ResourceKey{"observer-handled-miss"}.withDomain(ResourceDomain::Image));
	reporting.consumeThrough(1);
	const auto investigation = reporting.diagnostics_investigation();
	FLOWUI_CHECK(reported == 1 && investigation && investigation->occurrences.size() == 1);
	const auto& occurrence = investigation->occurrences.front();
	FLOWUI_CHECK(occurrence.steps.size() == 2 && occurrence.resourceRequests.size() == 1);
	FLOWUI_CHECK(occurrence.resolution == ErrorResolution::UsedFallback);
}
void retainedCollisionStillReachesValidation() {
	devSystems::DevErrorMonitoring monitoring{};
	const auto registered =
		managerStorage::retainResourceKey(ResourceKey{"registered-collision-fixture"});
	auto conflict = ResourceKey::fromName("unregistered-collision-fixture");
	conflict.value = registered.value;
	const auto retained = managerStorage::retainResourceKey(conflict);
	FLOWUI_CHECK(retained.value == registered.value);
	FLOWUI_CHECK(retained.debugName == "unregistered-collision-fixture");
	FLOWUI_CHECK(!managerStorage::normalizeResourceKey(retained, ResourceDomain::Image,
													   managerStorage::ResourceScope::AppShared));
	if (monitoring.config().level != devSystems::DevErrorCaptureLevel::Disabled) {
		const auto evidence = monitoring.resourceRequestSnapshot();
		FLOWUI_CHECK(evidence.size() == 1);
		FLOWUI_CHECK(evidence.front().requestedName == "unregistered-collision-fixture");
		FLOWUI_CHECK(evidence.front().error.subject == registered.value);
	}
}
void knownCollisionBudgetFailureStaysRejected() {
	const auto registered =
		managerStorage::retainResourceKey(ResourceKey{"collision-budget-fixture"});
	const std::string tooLong(8u * 1024u * 1024u + 1u, 'b');
	auto conflict = ResourceKey::fromName(tooLong);
	conflict.value = registered.value;
	const auto previousDrops = managerStorage::droppedResourceSpellings();
	const auto rejected = managerStorage::retainResourceKey(conflict);
	FLOWUI_CHECK(!rejected && rejected.debugName.empty());
	FLOWUI_CHECK(managerStorage::droppedResourceSpellings() == previousDrops + 1);
}
void ownedTextSurvivesRecordRingExhaustion() {
	devSystems::DevErrorMonitoring monitoring(
		devSystems::DevErrorConfig{.producerRecordCapacity = 1});
	if (monitoring.config().level == devSystems::DevErrorCaptureLevel::Disabled)
		return;
	devSystems::DevErrorReporting reporting(monitoring, {.retainedOccurrenceCapacity = 1});
	auto attachment = monitoring.attachCurrentThread("resource-ring-exhaustion");
	const auto error = makeError(ErrorCode::ResourceNotFound, ErrorSite::ImageLookup);
	FLOWUI_CHECK(monitoring.recordRaised(error, {}));
	const auto occurrence =
		monitoring.recordResourceRequest(error, "orphan-request-keeps-exact-name");
	FLOWUI_CHECK(occurrence != 0 && monitoring.qualitySnapshot().droppedEvents != 0);
	reporting.consumeThrough(1);
	const auto investigation = reporting.diagnostics_investigation();
	FLOWUI_CHECK(investigation && investigation->occurrences.size() == 1);
	const auto& recovered = investigation->occurrences.front();
	FLOWUI_CHECK(recovered.id == occurrence && recovered.resourceRequests.size() == 1);
	FLOWUI_CHECK(recovered.resourceRequests.front().requestedName ==
				 "orphan-request-keeps-exact-name");
	FLOWUI_CHECK(
		(static_cast<uint16_t>(recovered.flags) &
		 static_cast<uint16_t>(devSystems::DevErrorRecordFlag::CausalHistoryUnavailable)) != 0);
	FLOWUI_CHECK(reporting.status().retainedOccurrences == 1);
}
void ownedRequestEvidence() {
	devSystems::DevErrorMonitoring monitoring{};
	if (monitoring.config().level == devSystems::DevErrorCaptureLevel::Disabled)
		return;
	std::string requestedName(512, 'q');
	requestedName += "misspelling";
	const auto error = makeError(ErrorCode::ResourceNotFound, ErrorSite::ImageLookup);
	managerStorage::captureResourceRequestFailure(
		error, ResourceKey::fromName(requestedName).withDomain(ResourceDomain::Image),
		"size=64x32");
	requestedName.assign(1, 'x');
	auto evidence = monitoring.resourceRequestSnapshot();
	FLOWUI_CHECK(evidence.size() == 1 && evidence.front().requestedName.size() == 523);
	FLOWUI_CHECK(evidence.front().requestedName.ends_with("misspelling"));
	FLOWUI_CHECK(evidence.front().qualifiers == "size=64x32" && evidence.front().occurrence != 0);
	managerStorage::captureResourceRequestFailure(error, "another-miss");
	const auto repeated = monitoring.resourceRequestSnapshot();
	FLOWUI_CHECK(repeated.size() == 2 && repeated[0].occurrence != repeated[1].occurrence);
	const std::string oversizedName(1024u * 1024u + 1u, 'z');
	managerStorage::captureResourceRequestFailure(error, ResourceKey::fromName(oversizedName));
	FLOWUI_CHECK(monitoring.droppedResourceRequests() == 1);
	monitoring.clearResourceRequests();
	FLOWUI_CHECK(monitoring.resourceRequestSnapshot().empty());
	FLOWUI_CHECK(evidence.front().requestedName.ends_with("misspelling"));
}
#endif
} // namespace
int main() {
	FlowUi::test::Runner runner;
	runner.run("deterministic resource tokens and scope", constructionAndScope);
	runner.run("retained numeric texture source", retainedSource);
#if FLOW_UI_DEV_MODE
	runner.run("owned exact request evidence and budget", ownedRequestEvidence);
	runner.run("handled request resolution without an App observer",
			   handledOutcomeWithoutAppObserver);
	runner.run("App observer preserves one handled request occurrence",
			   handledOutcomeThroughAppObserverIsNotDuplicated);
	runner.run("retained collisions remain diagnosable", retainedCollisionStillReachesValidation);
	runner.run("owned request text survives producer ring exhaustion",
			   ownedTextSurvivesRecordRingExhaustion);
	runner.run("known collisions stay invalid when spelling budget is exhausted",
			   knownCollisionBudgetFailureStaysRejected);
#endif
	return runner.finish();
}
