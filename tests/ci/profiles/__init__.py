"""Reviewed obligations. No CMake output or executable is consulted here."""
from dataclasses import dataclass
import platform

RECORDING = "tests/RuntimeVerification/Recording"
INSTALLED = "tests/RuntimeVerification/InstalledConsumer"
CONSUMER = "tests/RuntimeVerification/Resources/Consumer"
PROVIDERS = "tests/probes/providers"
SCHEMA_FUZZ = "tests/probes/schema"


@dataclass(frozen=True)
class Profile:
    source: str
    mode: str = "Release"
    features: tuple = ()
    instrumentation: str = ""
    sdk: bool = False
    portable: bool = False


PROFILES = {
    "recording-debug": Profile(RECORDING, "Debug"),
    "recording-release": Profile(RECORDING),
    "recording-deferred-debug": Profile(RECORDING, "Debug", ("deferred",)),
    "recording-deferred-release": Profile(RECORDING, features=("deferred",)),
    "recording-minimal": Profile(RECORDING, "Debug", ("minimal",)),
    "recording-font": Profile(RECORDING, features=("font",)),
    "recording-viewport": Profile(RECORDING, "Debug", ("cpu",)),
    "asan": Profile(RECORDING, "Debug", instrumentation="address,undefined"),
    "tsan": Profile(RECORDING, "Debug", instrumentation="thread"),
    "coverage": Profile(RECORDING, "Debug", instrumentation="coverage"),
    "fuzz": Profile(RECORDING, "Debug", instrumentation="fuzzer"),
    "fuzz-schema": Profile(SCHEMA_FUZZ, "Debug", instrumentation="fuzzer"),
    "native-portable": Profile(".", portable=True),
    "native-release": Profile("."),
    "native-debug": Profile(".", "Debug"),
    "native-dev": Profile(".", "Debug", ("dev", "clay")),
    "native-dev-no-clay": Profile(".", "Debug", ("dev",)),
    "native-baked": Profile(".", features=("baked",)),
    "native-shared": Profile(".", features=("shared",)),
    "native-no-interop": Profile(".", features=("no-interop",)),
    "installed": Profile(INSTALLED, sdk=True),
    "installed-shared": Profile(INSTALLED, features=("shared",), sdk=True),
    "resources-source": Profile(CONSUMER),
    "resources-installed": Profile(CONSUMER, sdk=True),
    "providers": Profile(PROVIDERS),
    "browser": Profile(".", features=("browser",)),
}


def obligations(profile):
    """Map each required process to its mandatory independent observations."""
    source = profile.source
    flags = profile.features
    linux = platform.system() == "Linux"
    required = {}

    def add(family, ids, checkpoint=True):
        for suffix in ids.split():
            name = "flowui." + family + "." + suffix
            if name in required:
                raise ValueError(f"duplicate requirement {name}")
            required[name] = [suffix] if checkpoint else []

    def editor(journeys):
        for journey in journeys.split():
            checkpoints = ["ready", "verified", "retired"]
            if journey == "reorder":
                checkpoints += ["select", "edit", "sort", "scroll", "menu", "dismiss"]
            if journey in ("installed", "save-retry"):
                checkpoints.append("reopened")
            if journey == "installed":
                checkpoints.append("relocated")
            if journey == "popup.dismiss":
                checkpoints += ["select", "menu", "dismiss"]
            if journey == "churn":
                checkpoints.append("fallback")
            required["flowui.app.editor." + journey] = checkpoints

    if source == INSTALLED:
        add("runtime", "installed")
        for kind in ("input", "header", "abi"):
            required[f"flowui.runtime.installed.{kind}_mismatch"] = ["mismatch"]
        add("resources", "C06")
        if linux:
            editor("installed")
        return required
    if source == CONSUMER:
        add("resources", "I01 I02 I04 I05")
        if linux:
            add("resources", "I09" if profile.sdk else "I06 I09")
        return required
    if source == PROVIDERS:
        add("providers", "custom_app")
        return required
    if source == SCHEMA_FUZZ:
        add("fuzz", "schema")
        return required
    if source == ".":
        add("cmake", "settings reference", False)
        if "browser" in flags:
            add("runtime", "browser")
            required["flowui.runtime.browser"] += ["initial.blend_clip", "resized.blend_clip"]
            return required
        add("cmake", "embedded", False)
        if "baked" in flags:
            add("cmake", "manifest", False)
        add("runtime", "api_contract")
        required["flowui.runtime.native_lifecycle"] = ["retired"]
        if "shared" not in flags:
            add("runtime", "texture_capacity")
            if linux:
                required["flowui.runtime.native_faults"] = ["presentation.retry", "retired"]
            required["flowui.renderer.presentation"] = ["testFailedWaitNeverCreatesProof"]
            if "no-interop" not in flags:
                required["flowui.renderer.native_viewport"] = ["uniqueInPassOwnership"]
        if linux:
            editor("smoke reorder popup.activate popup.dismiss save-retry")
        add("resources", " ".join(f"K{number:02}" for number in range(1, 10)))
        add("resources", " ".join(f"N{number:02}" for number in range(1, 12)))
        add("resources", "Q04 N12" if platform.system() == "Windows" else "Q04 N13")
        if platform.system() == "Darwin":
            add("resources", "N14")
        if "dev" in flags:
            add("resources", "M15")
            add("dev", "capacity catalogue changes diagnostics performance reporting theme timeline")
            add("agentic", "image interaction schema transport verification visual live_cli verification_live")
            required["flowui.agentic.live_cli"].append("mcp")
            add("agentic", "knowledge", False)
    else:
        required["flowui.storage.recording"] = ["storage.authority", "storage.retirement",
                                                "storage.staging", "storage.publication", "storage.recording"]
        if profile.instrumentation == "thread":
            return required
        if profile.instrumentation == "fuzzer":
            add("fuzz", "values")
        add("suite", "integrity")
        if "cpu" in flags:
            add("runtime.recording", "viewport_pixels")
        required["flowui.renderer.resources"] = ["testDeterministicFailures"]
        required["flowui.runtime.recording.recovery"] = ["attachment.retry", "upload.retry", "recovery"]
        add("runtime.recording", "launch allocation renderer_options frame windows wake clipboard suspension pointer teardown")
        required["flowui.runtime.recording.teardown"] += [
            "drain.graphics", "drain.acquisition", "drain.presentation", "drain.children",
            "drain.references", "drain.target", "drain.roots"]
        if "minimal" not in flags:
            add("runtime.recording", "fsel_pointer")
            editor("smoke reorder popup.activate popup.dismiss save-retry restore churn generated")
        add("resources", "P10 C03 C10 C11 R01 R02 R03 R04 R10 R11 registration font_policy")
        required["flowui.resources.registration"] += [
            "images", "image.lookup", "image.rollback", "image.replace", "image.recreate",
            "fonts", "font.variants", "font.rollback", "font.retry", "font.paths", "font.bytes"]
        required["flowui.resources.font_policy"] += ["default.discovery", "default.rejection", "default.fallback"]
        if "minimal" not in flags:
            required["flowui.resources.registration"] += ["icons", "icon.identity", "icon.sources"]
        if "font" in flags:
            required["flowui.resources.registration"].append("source_font")
        if "deferred" in flags:
            add("resources", "R05 R06 R07 R08 R09")
    add("resources", "B03")
    for group, count in (("P", 9), ("L", 12)):
        add("resources", " ".join(f"{group}{number:02}" for number in range(1, count + 1)))
    values = "actions defaults errors identity input storage corpus".split()
    if "minimal" not in flags:
        values.append("numeric")
    if "dev" in flags:
        values.append("schema")
    if platform.system() != "Windows":
        values.append("element_diagnostics")
    for name in values:
        required["flowui.values." + name] = ["values." + name]
    if "shared" not in flags:
        required["flowui.provider.font_asset"] = ["testNormalizedContract"]
        required["flowui.provider.font_codec"] = ["testExistingBakedAsset", "testInvalidFormatsAndPayloads"]
        required["flowui.renderer.viewport"] = ["geometryOwnershipAndUnits", "painterOrderAndFrozenClips",
                                                "latchedFailuresAndNoPartialPublication"]
        if "minimal" not in flags:
            required["flowui.provider.icon_raster"] = ["testParseAndDimensionFailures"]
    return required


def portable_case(name):
    return not name.startswith(("flowui.app.", "flowui.runtime.native_", "flowui.runtime.texture_capacity"))
