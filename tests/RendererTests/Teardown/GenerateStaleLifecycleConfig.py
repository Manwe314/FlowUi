#!/usr/bin/env python3
"""Derive a synthetic same-profile pre-H03 ABI config from the captured original CMake tag."""
import argparse
import hashlib
import json
from pathlib import Path
import re

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("--build", type=Path, required=True)
parser.add_argument("--baseline-diff", type=Path, required=True)
parser.add_argument("--output", type=Path, required=True)
arguments = parser.parse_args()
repository = Path(__file__).resolve().parents[3]
current_source = (repository / "CMakeLists.txt").read_text()
baseline_source = arguments.baseline_diff.read_text()
current_template = re.search(
    r'string\(SHA256 FLOWUI_RENDERER_ABI_HASH\s+"([^"\n]+)"', current_source).group(1)
baseline_template = re.search(
    r'^\+\s+"(renderer2;storage10;[^"\n]*)"\)', baseline_source, re.M).group(1)
current_prefix = "renderer3;storage-contract4;storage11;"
baseline_prefix = "renderer2;storage10;"
if (not current_template.startswith(current_prefix) or
        current_template.removeprefix(current_prefix) !=
        baseline_template.removeprefix(baseline_prefix)):
    parser.error("The exact captured baseline differs beyond the intended lifecycle/storage tags")
build = arguments.build.resolve()
configuration = (build / "flowui/include/FlowUi/Public/Core/configuration/BuildConfig.hpp").read_text()
cache = dict(re.findall(r"^([^#/:\n][^:\n]*):[^=\n]*=(.*)$",
                        (build / "CMakeCache.txt").read_text(), re.M))
macros = dict(re.findall(r"^#define\s+(\w+)\s+([^\n]*)$", configuration, re.M))
aliases = {
    "FLOWUI_RENDERER_MANIFEST_HEADER": "FLOWUI_RENDERER_TYPES_HEADER",
    "FLOWUI_RENDERER_SERVICE_HEADER": "FLOWUI_CONFIG_RENDERER_SERVICE_HEADER",
    "FLOWUI_RENDERER_FORWARD_HEADER": "FLOWUI_CONFIG_RENDERER_FORWARD_HEADER",
    "FLOWUI_RENDERER_NATIVE_FORWARD_HEADER": "FLOWUI_CONFIG_RENDERER_NATIVE_FORWARD_HEADER",
    "FLOWUI_RENDERER_PLATFORM_BRIDGE_HEADER": "FLOWUI_CONFIG_RENDERER_PLATFORM_BRIDGE_HEADER",
    "FLOWUI_PLATFORM_PROVIDER_HEADER": "FLOWUI_CONFIG_PLATFORM_PROVIDER_HEADER",
    "FLOWUI_PLATFORM_PROVIDER_TYPE": "FLOWUI_CONFIG_PLATFORM_PROVIDER_TYPE",
    "FLOWUI_STORAGE_SYSTEM_HEADER": "FLOWUI_CONFIG_STORAGE_SYSTEM_HEADER",
    "FLOWUI_STORAGE_SYSTEM_TYPE": "FLOWUI_CONFIG_STORAGE_SYSTEM_TYPE",
    "FLOWUI_PUBLIC_VULKAN_INTEROP_VALUE": "FLOWUI_VIEWPORT_INTEROP",
}
values = {}
for variable in re.findall(r"\$\{(\w+)\}", current_template):
    macro = aliases.get(variable, variable.removesuffix("_VALUE"))
    value = cache.get(variable, macros.get(macro))
    if value is None:
        parser.error(f"Cannot recover configured ABI component {variable}")
    values[variable] = value.strip('"')


def expand(template):
    return re.sub(r"\$\{(\w+)\}", lambda match: values[match.group(1)], template)


current_tag = expand(current_template)
baseline_tag = expand(baseline_template)
current_identity = hashlib.sha256(current_tag.encode()).hexdigest()[:16]
baseline_identity = hashlib.sha256(baseline_tag.encode()).hexdigest()[:16]
expected_current = f"flowui_renderer_abi_{current_identity}"
if macros["FLOWUI_RENDERER_ABI_SYMBOL"] != expected_current:
    parser.error("Recovered current tag does not hash to the actual generated library ABI anchor")
synthetic = re.sub(r"^#define FLOWUI_RENDERER_ABI_SYMBOL \w+$",
                   f"#define FLOWUI_RENDERER_ABI_SYMBOL flowui_renderer_abi_{baseline_identity}",
                   configuration, flags=re.M)
synthetic = re.sub(r"^#define FLOWUI_RENDERER_ABI_ID \S+$",
                   f"#define FLOWUI_RENDERER_ABI_ID 0x{baseline_identity}ull", synthetic, flags=re.M)
target = arguments.output / "FlowUi/Public/Core/configuration/BuildConfig.hpp"
target.parent.mkdir(parents=True, exist_ok=True)
target.write_text(synthetic)
report = {
    "fixture_kind": "synthetic stale lifecycle generated config; same profile; not old full headers",
    "baseline_diff": str(arguments.baseline_diff),
    "baseline_diff_sha256": hashlib.sha256(arguments.baseline_diff.read_bytes()).hexdigest(),
    "current_tag_template": current_template, "baseline_tag_template": baseline_template,
    "current_expanded_tag": current_tag, "baseline_expanded_tag": baseline_tag,
    "verified_current_anchor": expected_current,
    "expected_stale_anchor": f"flowui_renderer_abi_{baseline_identity}",
    "fixture_sha256": hashlib.sha256(synthetic.encode()).hexdigest(),
    "only_generated_abi_symbol_and_identity_changed": True,
}
(arguments.output / "provenance.json").write_text(json.dumps(report, indent=2) + "\n")
print(f"Synthetic same-profile stale lifecycle anchor: {report['expected_stale_anchor']}")
