#!/usr/bin/env python3
"""Compile the configured renderer header closure and identity-preserving contract negatives.

Probe files and shadow headers are temporary children of the configured build directory.
Only command receipts and compressed compiler diagnostics are retained in --evidence.
"""

import argparse
from concurrent.futures import ThreadPoolExecutor
import gzip
import hashlib
import json
from pathlib import Path
import re
import shlex
import subprocess
import sys
import tempfile


CONCEPT_HEADERS = (
    "FlowUi/Private/Contracts/renderer/RendererContractTypes.hpp",
    "FlowUi/Private/Contracts/renderer/RendererRuntimeTypes.hpp",
    "FlowUi/Private/Contracts/renderer/RendererManifestConcept.hpp",
    "FlowUi/Private/Contracts/renderer/RendererServiceRuntimeConcept.hpp",
    "FlowUi/Private/Contracts/renderer/RendererServiceWorkConcept.hpp",
    "FlowUi/Private/Contracts/renderer/RendererStorageBridgeConcept.hpp",
    "FlowUi/Private/Contracts/renderer/RendererViewportTypesConcept.hpp",
    "FlowUi/Private/Contracts/renderer/RendererViewportConcept.hpp",
    "FlowUi/Private/Contracts/renderer/RendererConcept.hpp",
    "FlowUi/Private/Core/providerSelection/renderer/RendererServiceSelection.hpp",
)

SELECTION_HEADER = "FlowUi/Private/Core/providerSelection/renderer/RendererServiceSelection.hpp"
CONCEPT_HEADER = "FlowUi/Private/Contracts/renderer/RendererConcept.hpp"

PACKAGE_ASSERTION = """
namespace renderer = FlowUi::detail::renderer;
using Service = renderer::ActiveRendererService;
using Storage = FlowUi::detail::storage::ActiveStorageSystem;
static_assert(renderer::RendererConcept<
    Service, FlowUi::detail::platform::ActivePlatformProviderService,
    Storage, renderer::ActiveRendererPlatformBridge>, "H04 complete selected package");
"""

DOMAIN_ASSERTIONS = {
    "RendererStorageBridgeConcept":
        "renderer::RendererStorageBridgeConcept<Service::ResourceOps, "
        "Service::GraphicsTypes, Service>",
    "RendererServiceWorkConcept": "renderer::RendererServiceWorkConcept<Service>",
    "RendererWindowRuntimeConcept": "renderer::RendererWindowRuntimeConcept<Service>",
    "RendererSubmissionAuthorityConcept":
        "renderer::RendererSubmissionAuthorityConcept<Service>",
    "RendererViewportConcept": "renderer::RendererViewportConcept<Service, Storage>",
}


def configuredCommand(buildDirectory):
    """Use a real target's compiler, includes, and definitions without overriding its profile."""
    entries = json.loads((buildDirectory / "compile_commands.json").read_text())
    preferred = (
        "/RendererTests/Teardown/LifecycleContractTests.cpp",
        "/RendererTests/recording/main.cpp",
        "/RendererTests/RendererServiceContractTests.cpp",
        "/FlowUi/Private/Core/application/AppRuntime.cpp",
    )
    entry = next((candidate for suffix in preferred for candidate in entries
                  if candidate["file"].replace("\\", "/").endswith(suffix)), None)
    if entry is None:
        raise ValueError("No configured renderer/application compiler command found")
    arguments = entry.get("arguments") or shlex.split(entry["command"])
    command = []
    skipNext = False
    source = Path(entry["file"])
    for argument in arguments:
        if skipNext:
            skipNext = False
            continue
        if argument in ("-o", "-c", "-MF", "-MT", "-MQ"):
            skipNext = True
            continue
        if argument in ("-MD", "-MMD", "-MP"):
            continue
        if argument == str(source):
            continue
        command.append(argument)
    if not command:
        raise ValueError("Configured compiler command is empty")
    return command, Path(entry["directory"])


def includeDirectories(command, workingDirectory):
    result = []
    arguments = iter(command[1:])
    for argument in arguments:
        if argument in ("-I", "-isystem", "-iquote"):
            value = next(arguments)
        elif argument.startswith("-I"):
            value = argument[2:]
        else:
            continue
        path = Path(value)
        result.append(path if path.is_absolute() else workingDirectory / path)
    return result


def locateHeader(spelling, searchDirectories):
    for directory in searchDirectories:
        candidate = directory / spelling
        if candidate.is_file():
            return candidate.resolve()
    raise ValueError(f"Configured include path cannot resolve {spelling}")


def compileCase(case, command, workingDirectory, evidenceDirectory, timeout):
    arguments = list(command)
    if case.get("shadow"):
        arguments.insert(1, "-I" + str(case["shadow"]))
        arguments.insert(2, "-I" + str(case["original_directory"]))
    arguments += ["-fsyntax-only", str(case["source"])]
    try:
        completed = subprocess.run(arguments, cwd=workingDirectory, text=True,
                                   stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                                   timeout=timeout)
        exitCode = completed.returncode
        diagnostics = completed.stdout
    except subprocess.TimeoutExpired as failure:
        exitCode = 124
        output = failure.stdout or ""
        diagnostics = output.decode(errors="replace") if isinstance(output, bytes) else output
        diagnostics += "\nH04 compiler timeout\n"
    expectedFailure = case.get("expected_failure", False)
    requiredDiagnostic = case.get("required_diagnostic")
    passed = exitCode == 0 if not expectedFailure else (
        exitCode not in (0, 124) and requiredDiagnostic in diagnostics)
    logName = case["name"] + ".log.gz"
    with gzip.open(evidenceDirectory / logName, "wt") as stream:
        stream.write(diagnostics)
    result = {
        "name": case["name"],
        "matrix": case["matrix"],
        "expected_failure": expectedFailure,
        "required_diagnostic": requiredDiagnostic,
        "exit_code": exitCode,
        "passed": passed,
        "command": arguments,
        "diagnostics": [line for line in diagnostics.splitlines()
                        if "error:" in line or "H04 contract boundary" in line][:12],
        "log": logName,
    }
    if not passed:
        print(f"FAIL {case['name']}: compiler exit {exitCode}", flush=True)
        for line in result["diagnostics"]:
            print(line, flush=True)
    return result


def addSourceCase(cases, temporaryDirectory, name, sourceText, matrix, **properties):
    source = temporaryDirectory / (name + ".cpp")
    source.write_text(sourceText)
    cases.append({"name": name, "source": source, "matrix": matrix, **properties})


def renamedMember(text, member):
    result, count = re.subn(r"\b" + re.escape(member) + r"\b", "h04Removed" + member, text)
    if count == 0:
        raise ValueError(f"Mutation did not find required declaration {member}")
    return result


def foreignAlias(text, alias):
    """Change one selected type identity without changing manifest/service registration."""
    pattern = r"(\busing\s+" + re.escape(alias) + r"\s*=\s*)[^;]+;"
    result, count = re.subn(pattern, r"\1unsigned char;", text)
    if count != 1:
        raise ValueError(f"Expected one selected {alias} alias; found {count}")
    return result


def renamedAcceptedField(text, member):
    fieldType = "PresentableOutput" if member == "output" else "storage::SubmissionToken"
    pattern = r"(\b" + re.escape(fieldType) + r"\s+)" + member + r"(\s*\{\s*\}\s*;)"
    aggregate = re.search(r"(\bstruct AcceptedSubmission\s*\{)(.*?)(\n\s*\};)", text, re.DOTALL)
    if aggregate is None:
        raise ValueError("Missing concrete AcceptedSubmission aggregate")
    changedBody, count = re.subn(pattern, r"\1h04Removed" + member + r"\2", aggregate.group(2))
    if count != 1:
        raise ValueError(f"Expected one accepted {member} member; found {count}")
    return text[:aggregate.start(2)] + changedBody + text[aggregate.end(2):]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--build", required=True, type=Path)
    parser.add_argument("--source", required=True, type=Path)
    parser.add_argument("--evidence", required=True, type=Path)
    parser.add_argument("--jobs", type=int, default=2)
    parser.add_argument("--timeout", type=int, default=90)
    parser.add_argument("--compiler", help="Use another supported compiler with the configured flags")
    options = parser.parse_args()
    if options.jobs < 1 or options.timeout < 1:
        parser.error("--jobs and --timeout must be positive")
    buildDirectory = options.build.resolve()
    sourceDirectory = options.source.resolve()
    evidenceDirectory = options.evidence.resolve()
    evidenceDirectory.mkdir(parents=True, exist_ok=True)
    (evidenceDirectory / "result.json").unlink(missing_ok=True)
    command, workingDirectory = configuredCommand(buildDirectory)
    configuredCompiler = command[0]
    if options.compiler:
        compilerPosition = 1 if Path(command[0]).name in ("ccache", "sccache") else 0
        command[compilerPosition] = options.compiler
    directories = includeDirectories(command, workingDirectory)
    caseResults = []
    config = {}
    fingerprints = {}
    with tempfile.TemporaryDirectory(prefix="h04-contract-", dir=buildDirectory) as scratch:
        temporaryDirectory = Path(scratch)
        configurationSource = temporaryDirectory / "configuration.cpp"
        configurationSource.write_text('#include "FlowUi/Public/Core/configuration/BuildConfig.hpp"\n')
        configurationCommand = command + ["-E", "-dM", str(configurationSource)]
        configured = subprocess.run(configurationCommand, cwd=workingDirectory, text=True,
                                    stdout=subprocess.PIPE, stderr=subprocess.PIPE,
                                    timeout=options.timeout)
        if configured.returncode:
            raise ValueError("Configured BuildConfig preprocessing failed:\n" + configured.stderr)
        macros = dict(re.findall(r"^#define\s+(\w+)\s+(.*)$", configured.stdout, re.MULTILINE))
        factNames = ("FLOWUI_CONFIG_CUSTOM_RENDERER", "FLOW_UI_DEV_MODE",
                     "FLOW_UI_AGENTIC_WORKFLOW", "FLOWUI_DEV_MEMORY_LEVEL",
                     "FLOWUI_VIEWPORT_INTEROP")
        config = {name: macros.get(name) for name in factNames}
        custom = macros.get("FLOWUI_CONFIG_CUSTOM_RENDERER", "0") != "0"
        developer = macros.get("FLOW_UI_DEV_MODE", "0") != "0"
        native = macros.get("FLOWUI_VIEWPORT_INTEROP", "0") != "0"
        serviceSpelling = (macros["FLOWUI_CONFIG_RENDERER_SERVICE_HEADER"].strip('"') if custom
                           else "FlowUi/Private/Providers/renderer/vulkan/vulkanService/VulkanRendererService.hpp")
        serviceHeader = locateHeader(serviceSpelling, directories)
        serviceText = serviceHeader.read_text()
        fingerprints[str(serviceHeader.relative_to(sourceDirectory))] = hashlib.sha256(
            serviceHeader.read_bytes()).hexdigest()
        cases = []
        for header in CONCEPT_HEADERS:
            located = locateHeader(header, directories)
            fingerprints[str(located.relative_to(sourceDirectory))] = hashlib.sha256(
                located.read_bytes()).hexdigest()
            addSourceCase(cases, temporaryDirectory, "header-" + Path(header).stem,
                          f'#include "{header}"\n', ["B01"])

        orders = {
            "concept-first": [CONCEPT_HEADER, serviceSpelling, SELECTION_HEADER],
            "provider-first": [serviceSpelling, CONCEPT_HEADER, SELECTION_HEADER],
            "selection-only": [SELECTION_HEADER],
            "public-umbrella": ["FlowUi.hpp"],
            "provider-authoring": [SELECTION_HEADER,
                                   "FlowUi/Private/Contracts/renderer/RendererViewportTypesConcept.hpp"],
        }
        for name, headers in orders.items():
            sourceText = "".join(f'#include "{header}"\n' for header in headers)
            if name != "public-umbrella":
                sourceText += PACKAGE_ASSERTION
            addSourceCase(cases, temporaryDirectory, name, sourceText, ["B02", "C01"])

        methodDomains = {
            "initializeSharedResources": "RendererStorageBridgeConcept",
            "releaseSharedResources": "RendererStorageBridgeConcept",
            "cancelFrame": "RendererServiceWorkConcept",
            "recordFrame": "RendererServiceWorkConcept",
            "initializeViewportManager": "RendererViewportConcept",
            "beginViewportFrame": "RendererViewportConcept",
            "destroyViewportManager": "RendererViewportConcept",
        }
        if developer:
            methodDomains["presentationMode"] = "RendererWindowRuntimeConcept"
        mutations = [(name, serviceSpelling, renamedMember(serviceText, name), domain)
                     for name, domain in methodDomains.items()]
        for member in ("receipt", "output"):
            mutations.append(("accepted-" + member, serviceSpelling,
                              renamedAcceptedField(serviceText, member),
                              "RendererSubmissionAuthorityConcept"))
        if native:
            controllerSpelling = "FlowUi/Private/Providers/renderer/vulkan/vulkanViewPort/ViewportStorageController.hpp"
            controllerHeader = locateHeader(controllerSpelling, directories)
            fingerprints[str(controllerHeader.relative_to(sourceDirectory))] = hashlib.sha256(
                controllerHeader.read_bytes()).hexdigest()
            for name in ("commitNativeAccesses", "cancelNativeAccesses"):
                mutations.append((name, controllerSpelling,
                                  renamedMember(controllerHeader.read_text(), name),
                                  "RendererViewportConcept"))
        for name, header, changedText, domain in mutations:
            caseName = "missing-" + name
            shadow = temporaryDirectory / caseName
            destination = shadow / header
            destination.parent.mkdir(parents=True)
            destination.write_text(changedText)
            marker = "H04 contract boundary " + domain
            sourceText = f'#include "{SELECTION_HEADER}"\n' + PACKAGE_ASSERTION
            sourceText += f'static_assert({DOMAIN_ASSERTIONS[domain]}, "{marker}");\n'
            addSourceCase(cases, temporaryDirectory, caseName, sourceText, ["C19"],
                          shadow=shadow,
                          original_directory=locateHeader(header, directories).parent,
                          expected_failure=True, required_diagnostic=marker)

        manifestSpelling = (macros["FLOWUI_RENDERER_TYPES_HEADER"].strip('"') if custom
                            else "FlowUi/Private/Providers/renderer/vulkan/VulkanRendererTypes.hpp")
        aliasMutations = (
            ("viewport-controller", manifestSpelling, "ViewportController",
             "H04 selected viewport controller family"),
            ("device-context", manifestSpelling, "DeviceContext",
             "H04 selected device context family"),
            ("command-buffer", manifestSpelling, "CommandBuffer",
             "H04 selected command buffer family"),
            ("viewport-encoder", serviceSpelling, "UiEncoder",
             "H04 selected viewport encoder family"),
        )
        for name, header, alias, marker in aliasMutations:
            original = locateHeader(header, directories)
            fingerprints[str(original.relative_to(sourceDirectory))] = hashlib.sha256(
                original.read_bytes()).hexdigest()
            caseName = "foreign-" + name
            shadow = temporaryDirectory / caseName
            destination = shadow / header
            destination.parent.mkdir(parents=True)
            destination.write_text(foreignAlias(original.read_text(), alias))
            addSourceCase(cases, temporaryDirectory, caseName,
                          f'#include "{SELECTION_HEADER}"\n' + PACKAGE_ASSERTION, ["C18"],
                          shadow=shadow, original_directory=original.parent,
                          expected_failure=True, required_diagnostic=marker)

        with ThreadPoolExecutor(max_workers=options.jobs) as executor:
            futures = [executor.submit(compileCase, case, command, workingDirectory,
                                       evidenceDirectory, options.timeout) for case in cases]
            caseResults = [future.result() for future in futures]
    report = {
        "build": str(buildDirectory),
        "configured_compiler": command[0],
        "original_configured_compiler": configuredCompiler,
        "compiler_override": options.compiler,
        "configuration": config,
        "source_sha256": fingerprints,
        "case_count": len(caseResults),
        "passed": all(result["passed"] for result in caseResults),
        "cases": caseResults,
        "temporary_outputs_removed": True,
    }
    (evidenceDirectory / "result.json").write_text(json.dumps(report, indent=2) + "\n")
    passedCount = sum(result["passed"] for result in caseResults)
    print(f"H04 header closure: {passedCount}/{len(caseResults)} checks passed; "
          "temporary probes removed.")
    return 0 if report["passed"] else 1


if __name__ == "__main__":
    try:
        sys.exit(main())
    except (OSError, ValueError, subprocess.SubprocessError) as failure:
        print(f"H04 header closure failed: {failure}", file=sys.stderr)
        sys.exit(1)
