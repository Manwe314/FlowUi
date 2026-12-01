"""Compile valid and intentionally incompatible provider/translator fixtures."""

import argparse
from pathlib import Path
import subprocess
import tempfile


PREAMBLE = r'''
#include "FlowUi/Private/platformProviderService/PlatformProviderServiceConcept.hpp"
#include "FlowUi/Private/platformProviderService/providers/glfw/GlfwPlatformProviderService.hpp"
#include "FlowUi/Public/input/InputTranslatorConcept.hpp"
using namespace FlowUi;
using namespace FlowUi::detail::platform;
using Default = GlfwPlatformProviderService;
static_assert(PlatformProviderServiceConcept<Default>);
static_assert(!std::is_move_constructible_v<Default::WindowState>);

struct AlternateRuntime {
    Status initialize(const PlatformConfig&);
    Status pollEvents();
    void shutdown() noexcept;
    Status validate() const noexcept;
    bool ready() const noexcept;
};
static_assert(PlatformRuntimeConcept<AlternateRuntime>);
static_assert(!PlatformWindowConcept<GlfwWindow, AlternateRuntime>);

struct MissingPump : Default { Status pollEvents() = delete; };
struct MissingTarget : Default { PresentationTarget presentationTarget(const WindowState&) const noexcept = delete; };
struct MissingSnapshot : Default { HostTargetSnapshot hostTargetSnapshot(const WindowState&) const noexcept = delete; };
struct MissingTargetValidation : Default { Status validatePresentationTarget(const PresentationTarget&) const noexcept = delete; };
struct WrongDimensions : Default { PixelExtent windowExtent(const WindowState&) const noexcept; };
struct MutableRevision : Default { static inline std::uint32_t contractRevision = platformContractRevision; };
struct MissingRuntime { using PlatformWindow = GlfwWindow; };
struct WrongRevision : Default { static constexpr auto contractRevision = platformContractRevision + 1; };
struct WrongResult : Default { bool pollEvents(); };
struct WrongConst : Default { bool isFocused(WindowState&) const noexcept; };
struct WrongNoexcept : Default { void quiesceWindow(WindowState&); };
struct WrongRuntimeConnection : Default { using PlatformRuntime = AlternateRuntime; };
struct WrongInputConnection : Default { using PlatformWindowInput = GlfwWindow; };
struct WrongBindingConnection : Default { using EventBinding = GlfwWindowInput; };
struct OnlyComponentAliases {
    using PlatformRuntime = GlfwRuntime;
    using PlatformWindow = GlfwWindow;
    using PlatformWindowInput = GlfwWindowInput;
    using EventBinding = GlfwEventBinding;
    using WindowState = GlfwWindowState;
};
struct ValidTranslator {
    Status initialize(const InputTranslatorContext&);
    Status poll(const InputTranslatorContext&, InputSink&);
    void resetTarget(WindowId, InputSink&) noexcept;
    void shutdown() noexcept;
};
static_assert(InputTranslatorConcept<ValidTranslator>);
struct TranslatorMissingPoll : ValidTranslator { Status poll(const InputTranslatorContext&, InputSink&) = delete; };
struct TranslatorWrongReset : ValidTranslator { void resetTarget(WindowId, InputSink&); };
'''


BRIDGE_PREAMBLE = r'''
#include "FlowUi/Private/renderer/providers/vulkan/vulkanPlatformBridge/VulkanPlatformBridge.hpp"
using namespace FlowUi;
using namespace FlowUi::detail::renderer;
using namespace FlowUi::detail::platform;
using DefaultBridge = VulkanPlatformBridge<>;
using DefaultPlatform = GlfwPlatformProviderService;
struct BridgeMissingRequirements : DefaultBridge {
    Result<BootstrapRequirements> queryRequirements(DefaultPlatform&, const PresentationTarget&) noexcept = delete;
};
struct BridgeWrongPlatform : DefaultBridge { using PlatformService = GlfwWindow; };
struct BridgeWrongManifest : DefaultBridge { using RendererManifest = GlfwWindow; };
struct BridgeMissingAttach : DefaultBridge {
    Result<Attachment> attach(DefaultPlatform&, const PresentationTarget&, BootstrapContext&) noexcept = delete;
};
struct BridgeWrongNativeView : DefaultBridge { bool nativeView(const Attachment&) const noexcept; };
struct BridgeThrowingRefresh : DefaultBridge {
    Result<AttachmentUpdate> refresh(DefaultPlatform&, const PresentationTarget&, Attachment&, const HostTargetSnapshot&);
};
struct BridgeWrongRevision : DefaultBridge { static constexpr std::uint32_t contractRevision = rendererPlatformBridgeRevision + 1; };
struct BridgeMutableRevision : DefaultBridge { static inline std::uint32_t contractRevision = rendererPlatformBridgeRevision; };
'''


def compile_fixture(arguments, path, expression, should_pass, preamble=PREAMBLE):
    path.write_text(preamble + f'\nstatic_assert({expression}, "INTENDED_CONTRACT_REJECTION");\n')
    command = [arguments.compiler, "-std=c++23", "-fsyntax-only",
               f"-I{arguments.build / 'include'}", f"-I{arguments.source / 'include'}",
               f"-I{arguments.source / 'external'}", str(path)]
    result = subprocess.run(command, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
    if should_pass:
        if result.returncode != 0:
            raise AssertionError(f"Valid provider fixture failed:\n{result.stdout[-10000:]}")
    elif result.returncode == 0 or "INTENDED_CONTRACT_REJECTION" not in result.stdout:
        raise AssertionError(f"Expected concept diagnostic for {expression}:\n{result.stdout[-10000:]}")


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--source", type=Path, required=True)
    parser.add_argument("--build", type=Path, required=True)
    parser.add_argument("--compiler", required=True)
    arguments = parser.parse_args()
    evidence = arguments.source / ".flowui/agentic/verification/concepts-phase1/concepts"
    evidence.mkdir(parents=True, exist_ok=True)
    provider_failures = ("MissingPump", "MissingTarget", "MissingSnapshot", "MissingTargetValidation", "WrongDimensions", "MutableRevision", "MissingRuntime", "WrongRevision",
                         "WrongResult", "WrongConst", "WrongNoexcept", "WrongRuntimeConnection", "WrongInputConnection",
                         "WrongBindingConnection", "OnlyComponentAliases")
    with tempfile.TemporaryDirectory(prefix="compile-", dir=evidence) as directory:
        path = Path(directory) / "Concept.cpp"
        compile_fixture(arguments, path, "PlatformProviderServiceConcept<Default>", True)
        for fixture in provider_failures:
            compile_fixture(arguments, path, f"PlatformProviderServiceConcept<{fixture}>", False)
        for fixture in ("TranslatorMissingPoll", "TranslatorWrongReset"):
            compile_fixture(arguments, path, f"InputTranslatorConcept<{fixture}>", False)
        compile_fixture(arguments, path, "RendererPlatformBridgeConcept<DefaultBridge, VulkanRendererManifest, DefaultPlatform>", True, BRIDGE_PREAMBLE)
        bridge_failures = ("BridgeMissingRequirements", "BridgeWrongPlatform", "BridgeWrongManifest", "BridgeMissingAttach",
                           "BridgeWrongNativeView", "BridgeThrowingRefresh", "BridgeWrongRevision", "BridgeMutableRevision")
        for fixture in bridge_failures:
            compile_fixture(arguments, path, f"RendererPlatformBridgeConcept<{fixture}, VulkanRendererManifest, DefaultPlatform>", False, BRIDGE_PREAMBLE)
        forbidden = Path(directory) / "forbidden" / "vulkan"
        forbidden.mkdir(parents=True)
        (forbidden / "vulkan.h").write_text('#error "Neutral platform headers must not include the Vulkan SDK"\n')
        path.write_text(PREAMBLE)
        neutral_command = [arguments.compiler, "-std=c++23", "-fsyntax-only", f"-I{forbidden.parent}",
                           f"-I{arguments.build / 'include'}", f"-I{arguments.source / 'include'}",
                           f"-I{arguments.source / 'external'}", str(path)]
        neutral = subprocess.run(neutral_command, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
        if neutral.returncode != 0:
            raise AssertionError(f"Graphics-neutral platform header boundary failed:\n{neutral.stdout[-10000:]}")
    print("Neutral platform SDK boundary passed; valid provider/pair accepted; 25 intended provider/translator/pair contract failures rejected.")


if __name__ == "__main__":
    main()
