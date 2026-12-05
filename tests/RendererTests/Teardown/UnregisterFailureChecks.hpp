#pragma once

/** Arm an actual CPU frame only after native target release, at the unregister boundary. */
struct UnregisterFailureProbe {
	Ledger* ledger;
	detail::storage::ActiveStorageSystem* storage;
	detail::storage::FrameToken frame{};
	WindowId window;
	bool armed = true;
	bool failedToArm = false;
	UnregisterFailureProbe(Ledger& observed, detail::storage::ActiveStorageSystem& resources,
						   WindowId target) noexcept
		: ledger(&observed), storage(&resources), window(target) {}
	~UnregisterFailureProbe() noexcept {
		returnFrame();
		recording::lifecycleEventSink = {ledger, &Ledger::observe};
	}
	void returnFrame() noexcept {
		if (frame) {
			storage->cancelFrame(frame);
			frame = {};
		}
	}
	static void observe(void* context, const recording::LifecycleEvent& event) noexcept {
		auto& probe = *static_cast<UnregisterFailureProbe*>(context);
		Ledger::observe(probe.ledger, event);
		if (!probe.armed || event.kind != Event::AttachmentReleased || event.window != probe.window)
			return;
		probe.armed = false;
		try {
			probe.frame =
				probe.storage->beginFrame(probe.window, {.frameSlot = 0, .frameNumber = 991});
		} catch (...) {
			probe.failedToArm = true;
		}
	}
};

void actualUnregisterFailureRetainsHostAndRegistrationUntilRetry() {
	Ledger ledger;
	TraceScope scope(ledger);
	auto app = application();
	const auto secondary = test::requireValue(app.createWindowLikeMain());
	auto& provider = service();
	auto& storage = storageFor(app);
#if FLOWUI_TEST_WRAP_UNREGISTER
	test::unregisterArgumentProbe::ScopedProbe argumentProbe{storage, secondary};
#endif
	draw(app, secondary);
	const auto* host =
		static_cast<recording::RecordingWindowState*>(test::requireValue(app.nativeWindowHandle()));
	const auto hostsBefore = host->liveHostWindowCount();
	FLOWUI_CHECK(provider.windowForTesting(secondary)->lastSubmissionSerial >
				 storage.completedSerial());
	// Complete a later submission from another window. Its global watermark must
	// never replace the target window's independently captured accepted last use.
	draw(app);
	FLOWUI_CHECK(
		provider.drainWindow(*provider.windowForTesting(app.mainWindowId()), app.mainWindowId()));
	UnregisterFailureProbe probe{ledger, storage, secondary};
	recording::lifecycleEventSink = {&probe, &UnregisterFailureProbe::observe};
	ledger.clear();
	const auto failed = app.destroyWindow(secondary);
	FLOWUI_CHECK(!probe.armed && !probe.failedToArm && probe.frame);
	FLOWUI_CHECK(!failed && failed.error().code == ErrorCode::StoragePublicationFailed &&
				 failed.error().site == ErrorSite::StorageUnregisterWindow);
	FLOWUI_CHECK(app.hasWindow(secondary) && host->liveHostWindowCount() == hostsBefore);
	FLOWUI_CHECK(provider.resourceOps().ready() && !provider.windowForTesting(secondary));
	FLOWUI_CHECK(ledger.occurrences(Event::AttachmentReleased) == 1u &&
				 ledger.occurrences(Event::HostReleased) == 0u &&
				 ledger.occurrences(Event::RootsDestroyed) == 0u);
	const auto targetReleaseCalls =
		provider.terminalBoundaryCallCount(Service::TerminalBoundary::TargetRelease);
	probe.returnFrame();
	FLOWUI_CHECK(app.destroyWindow(secondary));
	FLOWUI_CHECK(!app.hasWindow(secondary) && host->liveHostWindowCount() + 1u == hostsBefore);
	FLOWUI_CHECK(ledger.occurrences(Event::AttachmentReleased) == 1u &&
				 ledger.occurrences(Event::HostReleased) == 1u &&
				 ledger.occurrences(Event::RootsDestroyed) == 0u);
	FLOWUI_CHECK(provider.terminalBoundaryCallCount(Service::TerminalBoundary::TargetRelease) ==
				 targetReleaseCalls);
	FLOWUI_CHECK(ledger.first(Event::AttachmentReleased, secondary) <
				 ledger.first(Event::HostReleased, secondary));
	bool storageRegistrationRemoved = false;
	try {
		const auto unexpectedFrame = storage.beginFrame(secondary, {.frameSlot = 0});
		storage.cancelFrame(unexpectedFrame);
	} catch (const FlowUiException& failure) {
		storageRegistrationRemoved = failure.error().code == ErrorCode::InvalidWindowId &&
									 failure.error().site == ErrorSite::StorageLookupWindow;
	}
	FLOWUI_CHECK(storageRegistrationRemoved);
#if FLOWUI_TEST_WRAP_UNREGISTER
	const auto& observed = argumentProbe.observe();
	FLOWUI_CHECK(!observed.overflow && observed.successfulCommitCount == 1u &&
				 observed.callCount == 2u);
	FLOWUI_CHECK(!observed.calls[0].returned && observed.calls[1].returned);
	for (size_t attempt = 0; attempt < observed.callCount; ++attempt)
		FLOWUI_CHECK(observed.calls[attempt].expectedAcceptedSerial == observed.acceptedSerial &&
					 observed.calls[attempt].argument == observed.acceptedSerial &&
					 observed.calls[attempt].completedWatermark > observed.acceptedSerial);
	std::puts("H03PASS S06.exact-unregister-arguments-failed-and-retry");
#else
	std::puts("H03_UNAVAILABLE S06.exact-unregister-arguments requires supported static Linux ABI");
#endif
	FLOWUI_CHECK(app.runFrame([](UiManager&, WindowId) {}));
}
