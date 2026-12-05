#pragma once
#include "FlowUi/Public/Core/configuration/BuildConfig.hpp"
#if FLOWUI_VIEWPORT_INTEROP
#error \
	"The recording renderer provides common viewport traces and does not provide native graphics interop."
#endif
namespace FlowUi::test::recording_resources {
struct UnavailableNativeInterop;
struct UnavailableNativeCreateInfo;
/** Opaque ownership interface; no native producer can be registered in this selected package. */
class UnavailableNativeProducer {
public:
	virtual ~UnavailableNativeProducer() = default;

protected:
	UnavailableNativeProducer() noexcept = default;
};
} // namespace FlowUi::test::recording_resources
namespace FlowUi {
using NativeViewportInterop = test::recording_resources::UnavailableNativeInterop;
using NativeViewportCreateInfo = test::recording_resources::UnavailableNativeCreateInfo;
using NativeViewportProducer = test::recording_resources::UnavailableNativeProducer;
} // namespace FlowUi
