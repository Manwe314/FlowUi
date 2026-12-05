#pragma once

#include "FlowUi/Public/Core/application/Flow.hpp"
#include "TestHarness.hpp"
#include "recording/RecordingPlatformProvider.hpp"
#include "recording/RecordingRendererService.hpp"

#include <functional>
#include <string>

namespace FlowUi::test::recording_resources {

/** Exercise named dispatch and instance cleanup through the CPU host's actual input ingress. */
inline void verifyNamedShortcutResources(App& app) {
	const WindowId mainWindow = app.mainWindowId();
	const WindowId secondWindow =
		test::requireValue(app.createWindow(WindowConfigOverrides{.width = 240, .height = 160}));
	auto& mainShortcuts = test::requireValue(app.ui(mainWindow)).get().shortcuts();
	auto& secondShortcuts = test::requireValue(app.ui(secondWindow)).get().shortcuts();
	const auto frame = [&app](WindowId window) {
		RendererService::activeService()->advanceCompletions();
		FLOWUI_CHECK(app.pollEvents());
		FLOWUI_CHECK(app.beginFrame(window));
		FLOWUI_CHECK(app.endFrame(window));
		FLOWUI_CHECK(app.drawFrame(window));
	};
	const auto keyTransition = [&app](WindowId window, Key key, bool pressed) {
		auto* host =
			static_cast<RecordingWindowState*>(test::requireValue(app.nativeWindowHandle(window)));
		FLOWUI_CHECK(
			host->queueInputForTest(KeyEvent{.target = window, .key = key, .pressed = pressed}));
	};

	const ShortcutChord chord{.key = keyCode(Key::F6)};
	int mainInvocations = 0;
	int removedInvocations = 0;
	int anonymousInvocations = 0;
	int secondInvocations = 0;
	ShortcutId originalId = 0;
	std::string registeredName = "recording.named.primary";
	const auto original = mainShortcuts.registerShortcut(
		ResourceKey::fromName(registeredName), chord, ShortcutScope::Global, 100,
		[&](const ShortcutContext&) {
			++mainInvocations;
			FLOWUI_CHECK(test::requireValue(mainShortcuts.unregisterShortcut(originalId)));
			FLOWUI_CHECK(
				test::requireValue(mainShortcuts.unregisterShortcut("recording.named.removed")));
			return false;
		});
	FLOWUI_CHECK(original);
	originalId = *original;
	registeredName.assign(512, 'x');
	FLOWUI_CHECK(!mainShortcuts.registerShortcut("recording.named.primary", chord,
												 ShortcutScope::Global, 100,
												 [](const ShortcutContext&) { return true; }));
	FLOWUI_CHECK(mainShortcuts.registerShortcut(
		"recording.named.removed", chord, ShortcutScope::Global, 50, [&](const ShortcutContext&) {
			++removedInvocations;
			return true;
		}));
	const auto anonymous = mainShortcuts.registerShortcut(chord, ShortcutScope::Global, 0,
														  [&](const ShortcutContext&) {
															  ++anonymousInvocations;
															  return true;
														  });
	FLOWUI_CHECK(anonymous);
	FLOWUI_CHECK(secondShortcuts.registerShortcut(
		"recording.named.primary", chord, ShortcutScope::Global, 100, [&](const ShortcutContext&) {
			++secondInvocations;
			return true;
		}));
	FLOWUI_CHECK(test::requireValue(mainShortcuts.findShortcut("recording.named.primary")) ==
				 originalId);
	FLOWUI_CHECK(test::requireValue(mainShortcuts.findShortcut(
					 ResourceKey{"recording.named.primary"}.inWindow(mainWindow))) == originalId);
	const auto foreignWindow =
		mainShortcuts.findShortcut(ResourceKey{"recording.named.primary"}.inWindow(secondWindow));
	FLOWUI_CHECK(!foreignWindow && foreignWindow.error().code == ErrorCode::ResourceWindowMismatch);
	const auto foreignDomain = mainShortcuts.findShortcut(
		ResourceKey{"recording.named.primary"}.withDomain(ResourceDomain::Image));
	FLOWUI_CHECK(!foreignDomain && foreignDomain.error().code == ErrorCode::ResourceKindMismatch);
	frame(mainWindow);
	frame(secondWindow);
	keyTransition(mainWindow, Key::F6, true);
	frame(mainWindow);
	FLOWUI_CHECK(mainInvocations == 1 && removedInvocations == 0 && anonymousInvocations == 1);
	FLOWUI_CHECK(secondInvocations == 0);
	FLOWUI_CHECK(test::requireValue(mainShortcuts.findShortcut("recording.named.primary")) == 0);
	keyTransition(secondWindow, Key::F6, true);
	frame(secondWindow);
	FLOWUI_CHECK(secondInvocations == 1);
	keyTransition(mainWindow, Key::F6, false);
	frame(mainWindow);
	const auto replacement = mainShortcuts.registerShortcut(
		"recording.named.primary", chord, ShortcutScope::Global, 100, [&](const ShortcutContext&) {
			++mainInvocations;
			return true;
		});
	FLOWUI_CHECK(replacement && *replacement != originalId);
	FLOWUI_CHECK(!test::requireValue(mainShortcuts.unregisterShortcut(originalId)));
	FLOWUI_CHECK(test::requireValue(mainShortcuts.findShortcut("recording.named.primary")) ==
				 *replacement);
	keyTransition(mainWindow, Key::F6, true);
	frame(mainWindow);
	FLOWUI_CHECK(mainInvocations == 2 && anonymousInvocations == 1);
	FLOWUI_CHECK(test::requireValue(mainShortcuts.unregisterShortcut("recording.named.primary")));
	FLOWUI_CHECK(!test::requireValue(mainShortcuts.unregisterShortcut("recording.named.primary")));
	FLOWUI_CHECK(test::requireValue(mainShortcuts.unregisterShortcut(*anonymous)));
	FLOWUI_CHECK(test::requireValue(secondShortcuts.unregisterShortcut("recording.named.primary")));

	int actionInvocations = 0;
	int unavailableFallbacks = 0;
	auto& actions = test::requireValue(app.actions()).get().appActions();
	const auto action = actions.bind(
		"recording.named.shortcut-action", [](int& count) noexcept { ++count; },
		std::ref(actionInvocations));
	FLOWUI_CHECK(action);
	const ShortcutChord actionChord{.key = keyCode(Key::F7)};
	FLOWUI_CHECK(mainShortcuts.registerShortcut("recording.named.action.first", actionChord,
												ShortcutScope::Global, 100, *action,
												ShortcutHandling::PassThrough));
	FLOWUI_CHECK(mainShortcuts.registerShortcut("recording.named.action.second", actionChord,
												ShortcutScope::Global, 50, *action,
												ShortcutHandling::Consume));
	const auto unavailableFallback = mainShortcuts.registerShortcut(
		actionChord, ShortcutScope::Global, 0, [&](const ShortcutContext&) {
			++unavailableFallbacks;
			return true;
		});
	FLOWUI_CHECK(unavailableFallback);
	keyTransition(mainWindow, Key::F7, true);
	frame(mainWindow);
	FLOWUI_CHECK(actionInvocations == 2 && unavailableFallbacks == 0);
	keyTransition(mainWindow, Key::F7, false);
	frame(mainWindow);
	FLOWUI_CHECK(test::requireValue(
		actions.setAvailability("recording.named.shortcut-action", {.enabled = false})));
	keyTransition(mainWindow, Key::F7, true);
	frame(mainWindow);
	FLOWUI_CHECK(actionInvocations == 2 && unavailableFallbacks == 1);
	FLOWUI_CHECK(
		test::requireValue(mainShortcuts.unregisterShortcut("recording.named.action.first")));
	FLOWUI_CHECK(
		test::requireValue(mainShortcuts.unregisterShortcut("recording.named.action.second")));
	FLOWUI_CHECK(test::requireValue(mainShortcuts.unregisterShortcut(*unavailableFallback)));
	FLOWUI_CHECK(test::requireValue(actions.unbind("recording.named.shortcut-action")));
	keyTransition(mainWindow, Key::F6, false);
	keyTransition(mainWindow, Key::F7, false);
	frame(mainWindow);
	RendererService::activeService()->advanceCompletions();
	FLOWUI_CHECK(app.destroyWindow(secondWindow));
}

} // namespace FlowUi::test::recording_resources
