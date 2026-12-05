#!/usr/bin/env python3
"""Install, relocate, compile both header closures and execute the SDK-free public consumer."""
import argparse
import hashlib
import json
import os
import re
from pathlib import Path
import shutil
import subprocess

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("--build", required=True, type=Path)
parser.add_argument("--evidence", required=True, type=Path)
parser.add_argument("--compiler", default="/usr/bin/g++-12")
parser.add_argument("--keep-package", action="store_true")
parser.add_argument("--temporary-root", type=Path, help="Dedicated disposable storage, including goinfre")
parser.add_argument("--header-snapshot", type=Path)
parser.add_argument("--mixed-headers", type=Path)
parser.add_argument("--retire-build-archive", action="store_true",
                    help="Reclaim the producer archive after verifying its installed copy; retain all objects")
arguments = parser.parse_args()
source = Path(__file__).resolve().parent / "consumer"
repository = source.parents[3]
evidence = arguments.evidence.resolve()
verification_root = (repository / ".flowui/agentic/verification").resolve()
if not evidence.is_relative_to(verification_root):
    parser.error("Evidence must be stored under .flowui/agentic/verification")
evidence.mkdir(parents=True, exist_ok=True)
temporary = arguments.temporary_root.resolve() if arguments.temporary_root else evidence
if temporary == Path(temporary.anchor) or temporary == repository or temporary == verification_root:
    parser.error("Temporary root must be a dedicated task directory")
temporary.mkdir(parents=True, exist_ok=True)
original = temporary / "original-prefix"
relocated = temporary / "relocated-prefix"
consumer = temporary / "consumer-build"
for generated in (original, relocated, consumer):
    if generated.exists():
        shutil.rmtree(generated)
environment = dict(os.environ)
environment["TMPDIR"] = str(temporary / "tmp")
Path(environment["TMPDIR"]).mkdir(parents=True, exist_ok=True)
environment.pop("FLOWUI_RESOURCE_ROOT", None)
report = {"provider_build": str(arguments.build.resolve()), "results": [], "libraries": []}


def run(label, command):
    with (evidence / f"{label}.log").open("w") as output:
        result = subprocess.run(command, stdout=output, stderr=subprocess.STDOUT, env=environment)
    report["results"].append({"step": label, "command": command, "exit_code": result.returncode})
    (evidence / "result.json").write_text(json.dumps(report, indent=2) + "\n")
    if result.returncode:
        lines = (evidence / f"{label}.log").read_text(errors="replace").splitlines()
        failures = [line for line in lines if any(pattern in line for pattern in ("error:", "FAILED", "undefined reference", "No such file", "CMake Error"))]
        print("\n".join(failures[-12:] if failures else lines[-12:]))
        raise SystemExit(result.returncode)


run("install", ["cmake", "--install", str(arguments.build.resolve()), "--prefix", str(original)])
original.rename(relocated)
if arguments.header_snapshot:
    snapshot = arguments.header_snapshot.resolve()
    if not snapshot.is_relative_to(verification_root) or snapshot == verification_root or evidence.is_relative_to(snapshot):
        parser.error("Header snapshots must be stored under .flowui/agentic/verification")
    if snapshot.exists():
        shutil.rmtree(snapshot)
    shutil.copytree(relocated / "include", snapshot)
for library in sorted((relocated / "lib").glob("*")):
    if library.is_file() and library.suffix in (".a", ".so"):
        digest = hashlib.sha256()
        with library.open("rb") as content:
            while chunk := content.read(1024 * 1024):
                digest.update(chunk)
        report["libraries"].append({"name": library.name, "bytes": library.stat().st_size,
                                    "sha256": digest.hexdigest()})
if arguments.retire_build_archive:
    producer = arguments.build.resolve() / "flowui/libflowui.a"
    if not producer.is_relative_to(verification_root) or producer.is_symlink():
        raise SystemExit("Producer archive must be a physical verification-build artifact")
    copied = next((library for library in report["libraries"]
                   if library["name"] == producer.name), None)
    digest = hashlib.sha256()
    with producer.open("rb") as content:
        while chunk := content.read(1024 * 1024):
            digest.update(chunk)
    if not copied or digest.hexdigest() != copied["sha256"] or producer.stat().st_size != copied["bytes"]:
        raise SystemExit("Producer archive does not match its verified installed copy")
    report["retired_producer_archive"] = {"path": str(producer), **copied,
                                         "objects_and_cache_retained": True}
    (evidence / "result.json").write_text(json.dumps(report, indent=2) + "\n")
    producer.unlink()
run("configure", ["cmake", "-S", str(source), "-B", str(consumer), "-G", "Ninja",
                  f"-DCMAKE_CXX_COMPILER={arguments.compiler}", "-DCMAKE_BUILD_TYPE=Debug",
                  "-DCMAKE_CXX_FLAGS_DEBUG=-O0 -g0", f"-DCMAKE_PREFIX_PATH={relocated}"])
run("build", ["cmake", "--build", str(consumer), "-j2"])
run("test", ["ctest", "--test-dir", str(consumer), "--output-on-failure"])
if arguments.mixed_headers:
    mixed_headers = arguments.mixed_headers.resolve()
    configuration = (mixed_headers / "FlowUi/Public/Core/configuration/BuildConfig.hpp").read_text()
    expected_anchor = re.search(r"^#define FLOWUI_RENDERER_ABI_SYMBOL (\w+)$", configuration, re.M)
    if not expected_anchor:
        raise SystemExit("Mixed header fixture has no generated renderer ABI anchor")
    mixed = temporary / "mixed-profile-build"
    if mixed.exists():
        shutil.rmtree(mixed)
    run("mixed-configure", ["cmake", "-S", str(source), "-B", str(mixed), "-G", "Ninja",
                            f"-DCMAKE_CXX_COMPILER={arguments.compiler}", "-DCMAKE_BUILD_TYPE=Debug",
                            "-DCMAKE_CXX_FLAGS_DEBUG=-O0 -g0", f"-DCMAKE_PREFIX_PATH={relocated}",
                            f"-DFLOWUI_TEST_HEADER_OVERRIDE={mixed_headers}"])
    with (evidence / "mixed-build.log").open("w") as output:
        rejected = subprocess.run(["cmake", "--build", str(mixed), "-j2"], stdout=output,
                                  stderr=subprocess.STDOUT, env=environment)
    diagnostic = (evidence / "mixed-build.log").read_text(errors="replace")
    intended_rejection = rejected.returncode != 0 and expected_anchor.group(1) in diagnostic and "undefined reference" in diagnostic and "error:" not in diagnostic.replace("collect2: error:", "")
    report["mixed_profile_rejection"] = {"exit_code": rejected.returncode,
                                         "expected_anchor": expected_anchor.group(1),
                                         "intended_link_failure": intended_rejection}
    if not intended_rejection:
        (evidence / "result.json").write_text(json.dumps(report, indent=2) + "\n")
        print("\n".join(diagnostic.splitlines()[-12:]))
        raise SystemExit("Mixed profile was not rejected by its exact renderer ABI link anchor")
report["consumer_executables"] = []
for executable in (consumer / "flowui_recording_installed_consumer", consumer / "flowui_recording_profile_override"):
    digest = hashlib.sha256()
    with executable.open("rb") as content:
        while chunk := content.read(1024 * 1024):
            digest.update(chunk)
    report["consumer_executables"].append({"name": executable.name, "bytes": executable.stat().st_size,
                                            "sha256": digest.hexdigest()})
report["relocated_from_original_prefix"] = True
report["public_consumer_uses_only_packaged_resources"] = True
report["ordinary_and_authoring_header_closures"] = True
report["mixed_profile_build_artifacts"] = []
if arguments.mixed_headers:
    for executable in (mixed / "flowui_recording_installed_consumer", mixed / "flowui_recording_profile_override"):
        if executable.is_file():
            digest = hashlib.sha256()
            with executable.open("rb") as content:
                while chunk := content.read(1024 * 1024):
                    digest.update(chunk)
            report["mixed_profile_build_artifacts"].append({"name": executable.name,
                "bytes": executable.stat().st_size, "sha256": digest.hexdigest(), "executed": False})
(evidence / "result.json").write_text(json.dumps(report, indent=2) + "\n")
if not arguments.keep_package:
    shutil.rmtree(relocated)
    for executable in (consumer / "flowui_recording_installed_consumer", consumer / "flowui_recording_profile_override"):
        if executable.exists():
            executable.unlink()
    if arguments.mixed_headers:
        for executable in (mixed / "flowui_recording_installed_consumer", mixed / "flowui_recording_profile_override"):
            if executable.exists():
                executable.unlink()
print(f"Installed public/authoring closure and relocated application passed: {evidence}")
