#!/usr/bin/env python3
"""Build a reviewed FlowUi profile, reconcile CTest results or replay one failure."""
import argparse
from datetime import datetime, timezone
import hashlib
import json
import os
from pathlib import Path
import re
import shlex
import subprocess
import sys
from uuid import uuid4
from zipfile import BadZipFile

sys.dont_write_bytecode = True
from evidence import SCHEMA, inventory, read_bundle, reconcile, write_json
from profiles import PROFILES, CONSUMER, INSTALLED, RECORDING, obligations, portable_case

ROOT = Path(__file__).resolve().parents[2]
DEFAULT_OUTPUT = ROOT / ".flowui/agentic/verification/tests"


def digest(paths):
    checksum = hashlib.sha256()
    for path in sorted(paths):
        checksum.update(path.name.encode())
        with path.open("rb") as stream:
            for block in iter(lambda: stream.read(1024 * 1024), b""):
                checksum.update(block)
    return checksum.hexdigest()


def source_identity():
    def git(*args):
        process = subprocess.run(["git", *args], cwd=ROOT, capture_output=True, text=True)
        return process.stdout.strip() if process.returncode == 0 else None

    inputs = [file for folder in ("tests/apps", "tests/corpus", "tests/workloads", "tests/baselines", "assets")
              for file in (ROOT / folder).rglob("*") if file.is_file() and "__pycache__" not in file.parts]
    return {"revision": git("rev-parse", "HEAD") or "archive",
            "dirty": bool(git("status", "--short")), "fixtures": digest(inputs)}


def flags(profile, sdk, directory):
    features = profile.features
    options = {"CMAKE_BUILD_TYPE": profile.mode, "CMAKE_EXPORT_COMPILE_COMMANDS": "ON",
               "CMAKE_POSITION_INDEPENDENT_CODE": "ON"}
    if profile.source == ".":
        options.update(FLOWUI_BUILD_TESTS="ON", BUILD_SHARED_LIBS="ON" if "shared" in features else "OFF",
                       FLOWUI_BROWSER="OFF", FLOWUI_DEV_MODE="OFF", FLOWUI_DEV_CAPTURE_CLAY="OFF",
                       FLOWUI_AGENTIC_WORKFLOW="OFF", FLOWUI_VIEWPORT_INTEROP="ON",
                       FLOWUI_FSELI="ON", FLOWUI_ICON_MANAGER="ON", FLOWUI_RUNTIME_FONT_BAKING="OFF")
        if sys.platform == "linux" and "browser" not in features and "shared" not in features:
            options["FLOWUI_REQUIRE_VULKAN_TEST_DEVICE"] = "OFF" if profile.portable else "ON"
        if "dev" in features:
            options["FLOWUI_TEST_VISUAL_BASELINE"] = os.environ.get("FLOWUI_TEST_VISUAL_BASELINE", "")
            options.update(FLOWUI_DEV_MODE="ON", FLOWUI_AGENTIC_WORKFLOW="ON",
                           FLOWUI_DEV_CAPTURE_CLAY="ON" if "clay" in features else "OFF",
                           FLOWUI_VERIFICATION_OUTPUT_DIRECTORY=str(directory / "live"))
        if "browser" in features:
            options.update(FLOWUI_BROWSER="ON", FLOWUI_INSTALL="OFF", FLOWUI_VIEWPORT_INTEROP="OFF")
        if "no-interop" in features:
            options["FLOWUI_VIEWPORT_INTEROP"] = "OFF"
    if profile.source == RECORDING:
        options.update(FLOWUI_TEST_CPU_NATIVE_VIEWPORT="OFF", RESOURCE_TEST_DEFER_PREPARATION="OFF",
                       FLOWUI_TEST_FUZZ="OFF", FLOWUI_FSELI="ON", FLOWUI_ICON_MANAGER="ON",
                       FLOWUI_RUNTIME_FONT_BAKING="OFF")
    if profile.source == INSTALLED:
        options["FLOWUI_TEST_EXPECTED_LIBRARY"] = "SHARED_LIBRARY" if "shared" in features else "STATIC_LIBRARY"
    if profile.source == CONSUMER:
        options["RESOURCE_TEST_CONSUMPTION"] = "Installed" if profile.sdk else "Source"
    if profile.sdk:
        if sdk is None:
            raise ValueError("This profile requires --sdk pointing at a relocated installation")
        options.update(CMAKE_PREFIX_PATH=str(sdk.resolve(strict=True)), CMAKE_FIND_USE_PACKAGE_REGISTRY="OFF")
    else:
        options["FLOWUI_BAKED_CHANGES"] = "ON" if "baked" in features else "OFF"
    if "cpu" in features:
        options["FLOWUI_TEST_CPU_NATIVE_VIEWPORT"] = "ON"
    if "deferred" in features:
        options["RESOURCE_TEST_DEFER_PREPARATION"] = "ON"
    if "minimal" in features:
        options.update(FLOWUI_FSELI="OFF", FLOWUI_ICON_MANAGER="OFF")
    if "font" in features:
        options["FLOWUI_RUNTIME_FONT_BAKING"] = "ON"
    if profile.instrumentation:
        mode = profile.instrumentation
        if mode == "coverage":
            extra = "-fprofile-instr-generate -fcoverage-mapping"
        else:
            if mode == "fuzzer":
                if profile.source == RECORDING:
                    options["FLOWUI_TEST_FUZZ"] = "ON"
                mode = "fuzzer-no-link,address,undefined"
            extra = f"-fsanitize={mode} -fno-sanitize-recover=all -fno-omit-frame-pointer"
        options.update(CMAKE_CXX_FLAGS=extra, CMAKE_CXX_FLAGS_DEBUG="-g1")
    return options


def command(args, log, env, cwd=ROOT, timeout=1800):
    print("+", shlex.join(map(str, args)), flush=True)
    with log.open("w", encoding="utf-8") as stream:
        process = subprocess.run(args, cwd=cwd, env=env, stdout=stream, stderr=subprocess.STDOUT,
                                 timeout=timeout)
    if process.returncode:
        lines = log.read_text(errors="replace").splitlines()
        failures = [line for line in lines if re.search(r"error:|CMake Error|FAILED:", line)]
        print("\n".join((failures or lines)[-8:]), file=sys.stderr)
        raise RuntimeError(f"{log.name} exited {process.returncode}")


def coverage_report(directory, build, ctest, env):
    merged = directory / "tests.profdata"
    command(["llvm-profdata", "merge", "-sparse", *directory.glob("*.profraw"), "-o", merged],
            directory / "merge.log", env)
    discovery = json.loads(subprocess.check_output(ctest[:3] + ["--show-only=json-v1"], env=env))
    objects = sorted({case["command"][0] for case in discovery["tests"]
                      if Path(case["command"][0]).is_relative_to(build)})
    options = [objects[0], *[f"-object={name}" for name in objects[1:]], f"-instr-profile={merged}",
               "-ignore-filename-regex=/(tests|external|generated)/"]
    report_command = ["llvm-cov", "report", *options, "-show-branch-summary", "--dump"]
    print("+", shlex.join(report_command), flush=True)
    with (directory / "mapping.log").open("wb") as diagnostics:
        report = subprocess.run(report_command, stdout=subprocess.PIPE, stderr=diagnostics,
                                check=True, timeout=300, env=env)
    table = report.stdout.decode("utf-8", errors="replace").splitlines()
    diagnostics = (directory / "mapping.log").read_text(errors="replace").splitlines()
    mismatches = [line for line in diagnostics if line.startswith("hash-mismatch:")]
    if any(not line.endswith("hash = 0x0") for line in mismatches):
        raise ValueError("LLVM reports incompatible function profiles. Inspect mapping.log")
    command(["llvm-cov", "export", *options, "--format=lcov", "--skip-functions"],
            directory / "branches.info", env)
    missing = {}
    source = None
    with (directory / "branches.info").open() as stream:
        for line in stream:
            if line.startswith("SF:"):
                name = Path(line[3:].strip())
                source = None
                if name.is_relative_to(ROOT / "src") or name.is_relative_to(ROOT / "include"):
                    source = str(name.relative_to(ROOT))
            elif source and line.startswith("BRDA:"):
                number, block, branch, taken = line[5:].strip().split(",")
                if taken in ("-", "0"):
                    missing.setdefault(source, {}).setdefault(number, []).append(f"{block}.{branch}")
    start = next((index for index, line in enumerate(table) if line.startswith("Filename")), None)
    if start is None or not any(line.startswith("TOTAL") for line in table):
        raise ValueError("LLVM did not produce a coverage summary")
    with (directory / "coverage.txt").open("w") as report:
        for line in table[start:]:
            report.write(line.replace(str(build).lstrip("/") + "/", "$BUILD/")
                         .replace(str(ROOT).lstrip("/") + "/", "") + "\n")
        if mismatches:
            report.write(f"\n{len(mismatches)} zero-hash mappings had no matching counter. "
                         "Inspect mapping.log before interpreting percentages.\n")
        report.write("\nUntaken branches by source line and block.branch\n")
        for filename, lines in sorted(missing.items()):
            report.write(f"\n{filename}\n")
            for number, branches in lines.items():
                report.write(f"  {number}  {', '.join(branches)}\n")


def configure(args, profile, directory, env):
    options = flags(profile, args.sdk, directory)
    stable = {key: value for key, value in options.items() if key != "FLOWUI_VERIFICATION_OUTPUT_DIRECTORY"}
    identity = [stable, env.get("CC"), env.get("CXX"), profile.source]
    key = hashlib.sha256(json.dumps(identity, sort_keys=True).encode()).hexdigest()[:16]
    build = args.build_dir or args.output / "builds" / f"{args.profile}-{key}"
    build = build.resolve()
    source = ROOT / profile.source
    if "baked" in profile.features:
        # FlowUi reads the active manifest relative to CMAKE_SOURCE_DIR.
        # Expose only source inputs, never a developer's saved changes.
        source = build / "clean-source"
        source.mkdir(parents=True, exist_ok=True)
        if (source / ".flowui").exists():
            raise ValueError("The baked build requires a clean source view")
        for name in ("CMakeLists.txt", "assets", "cmake", "docs", "external", "include", "shaders", "src", "tests", "tools"):
            target = source / name
            if not target.exists():
                target.symlink_to(ROOT / name, target_is_directory=(ROOT / name).is_dir())
            if target.resolve() != (ROOT / name).resolve():
                raise ValueError(f"Stale source input {name}")
    configure = ["emcmake"] if "browser" in profile.features else []
    configure += ["cmake", "-S", source, "-B", build, "-G", "Ninja"]
    command(configure + [f"-D{key}={value}" for key, value in options.items()], directory / "configure.log", env)
    cache = (build / "CMakeCache.txt").read_text()
    compiler_flags = re.search(r"^CMAKE_CXX_FLAGS:[^=]+=(.*)$", cache, re.M)[1]
    if not profile.instrumentation and re.search(r"-fsanitize=|-fprofile-instr-generate", compiler_flags):
        raise ValueError("Use a separate build directory for instrumentation")
    command(["cmake", "--build", build, "-j", str(args.jobs)], directory / "build.log", env)
    if profile.sdk:
        installed = re.search(r"^FlowUi_DIR:[^=]+=(.*)$", cache, re.M)
        if not installed or not Path(installed[1]).resolve().is_relative_to(args.sdk.resolve()):
            raise ValueError("FlowUi was loaded from outside the requested SDK")
        stable["CMAKE_PREFIX_PATH"] = "$SDK"
    if stable.get("FLOWUI_TEST_VISUAL_BASELINE"):
        references = Path(stable["FLOWUI_TEST_VISUAL_BASELINE"])
        stable["FLOWUI_TEST_VISUAL_BASELINE"] = digest([references / "references.json"])
    stable["CMAKE_CXX_FLAGS"] = compiler_flags.replace(str(ROOT), ".").replace(str(Path.home()), "$HOME")
    compiler = next((build / "CMakeFiles").glob("*/CMakeCXXCompiler.cmake"))
    stable.update(re.findall(r'set\((CMAKE_CXX_COMPILER_(?:ID|VERSION)) "([^"]+)"\)', compiler.read_text()))
    return build, stable


def discover(args, directory, env, replay):
    profile = PROFILES[args.profile]
    build, settings = configure(args, profile, directory, env)
    ctest = ["ctest", "--test-dir", str(build)]
    data = json.loads(subprocess.check_output([*ctest, "--show-only=json-v1"], env=env))["tests"]
    required = obligations(profile)
    allowed = {name for name in required if not profile.portable or portable_case(name)}
    selected = {args.case} if args.case else allowed
    inventory(required, data, selected)
    if not selected <= allowed:
        raise ValueError("Requested case is outside this profile")
    metadata = {}
    hashes = {}

    def public_argument(value):
        if args.sdk:
            value = value.replace(str(args.sdk.resolve()), "$SDK")
        if settings.get("FLOWUI_TEST_VISUAL_BASELINE"):
            value = value.replace(env["FLOWUI_TEST_VISUAL_BASELINE"], "$BASELINE")
        for path, replacement in ((directory, "$RUN"), (build, "$BUILD"), (ROOT, "."), (Path.home(), "$HOME")):
            value = value.replace(str(path), replacement)
        return value

    for case in data:
        if case["name"] not in selected:
            continue
        invocation = case["command"]
        program = Path(invocation[0])
        files = [Path(arg) for arg in invocation if Path(arg).is_absolute() and Path(arg).is_file()]
        if program not in files:
            raise ValueError(f"Missing test executable for {case['name']}")
        for file in files:
            if file not in hashes:
                hashes[file] = digest([file])
        arguments = {key[2:]: invocation[index+1] for index, key in enumerate(invocation[:-1])
                     if key in ("--case", "--revision", "--seed")}
        properties = {item["name"]: item["value"] for item in case.get("properties", [])}
        metadata[case["name"]] = {"binary": hashes[program], "arguments": arguments,
                                  "command": [public_argument(arg) for arg in invocation],
                                  "inputs": [hashes[file] for file in files[1:]],
                                  "requiresChecks": (program.resolve().is_relative_to(build)
                                                     or case["name"] == "flowui.app.editor.installed"),
                                  "labels": properties.get("LABELS", []), "timeout": properties.get("TIMEOUT", 120)}
        if case["name"] == "flowui.app.editor.generated":
            seed = replay["metadata"]["seed"] if replay else int(env.get("FLOWUI_TEST_TRACE_SEED", invocation[-1]))
            if type(seed) is not int or not 0 <= seed <= 0xffffffff:
                raise ValueError("The generated trace seed must fit in an unsigned 32-bit integer")
            metadata[case["name"]]["seed"] = seed
            env["FLOWUI_TEST_TRACE_SEED"] = str(seed)
            if replay and "trace" in replay:
                env["FLOWUI_TEST_TRACE"] = replay["trace"]
    identity = source_identity()
    identity["configuration"] = settings
    prefix = args.sdk.resolve() if profile.sdk else build if profile.source == "." else build / "flowui"
    configuration = prefix / "include/FlowUi/Public/Core/BootStrap/configuration/BuildConfig.hpp"
    identity["effective"] = dict(re.findall(r"^#define FLOWUI_CONFIG_(\w+) (\d+)$",
                                            configuration.read_text(), re.M))
    if not identity["effective"]:
        raise ValueError("Missing effective build configuration")
    for key, actual in identity["effective"].items():
        expected = settings.get("FLOWUI_" + key)
        if expected in ("ON", "OFF") and actual != str(int(expected == "ON")):
            raise ValueError(f"Requested {key}={expected}, effective value is {actual}")
    if profile.sdk:
        identity["sdk"] = digest(file for file in prefix.rglob("*") if file.is_file())
    if replay:
        if (replay["identity"] != identity or replay["metadata"] != metadata[args.case]):
            raise ValueError("Revision, fixtures, binary or configuration changed since capture")
    plan = {"schema": SCHEMA, "run": directory.name, "profile": args.profile,
            "partial": bool(args.case), "identity": identity, "metadata": metadata,
            "discovered": sorted(case["name"] for case in data), "required": required,
            "selected": {name: required[name] for name in sorted(selected)}}
    write_json(directory / "plan.json", plan)
    return build, ctest, plan


def exercise(args, directory, replay):
    profile = PROFILES[args.profile]
    env = dict(os.environ, TMPDIR=str(directory), TEMP=str(directory), TMP=str(directory),
               PYTHONDONTWRITEBYTECODE="1", FLOWUI_TEST_SOURCE_FONT=str(ROOT / "assets/fonts/Inter-VariableFont_opsz,wght.ttf"),
               FLOWUI_BROWSER_EVIDENCE=str(directory / "browser"),
               FLOWUI_FUZZ_EVIDENCE=str(directory),
               LLVM_PROFILE_FILE=str(directory / "%m-%p.profraw"))
    env.pop("FLOWUI_TEST_TRACE", None)
    if replay:
        env.pop("FLOWUI_TEST_TRACE_SEED", None)
    build, ctest, plan = discover(args, directory, env, replay)
    selected = plan["selected"]
    if args.command == "plan":
        print("\n".join(selected))
        return 0
    if len(selected) != len(plan["required"]):
        ctest += ["-R", "^(" + "|".join(re.escape(name) for name in selected) + ")$"]
    ctest += ["-j", str(args.jobs), "--output-on-failure", "--no-tests=error", "--timeout", "120",
              "--test-output-size-passed", "16777216", "--test-output-size-failed", "16777216",
              "--output-junit", str(directory / "tests.xml")]
    print("+", shlex.join(ctest), flush=True)
    with (directory / "ctest.log").open("w") as stream:
        status = subprocess.run(ctest, stdout=stream, stderr=subprocess.STDOUT, env=env).returncode
    xml = directory / "tests.xml"
    if xml.exists():
        text = xml.read_text(errors="replace")
        for path, replacement in ((directory, "$RUN"), (build, "$BUILD"), (ROOT, "."), (Path.home(), "$HOME")):
            text = text.replace(str(path), replacement)
        xml.write_text(text)
    summary = reconcile(directory, plan, status)
    if summary["errors"]:
        print("\n".join(summary["errors"][:8]), file=sys.stderr)
        first = next((row for row in summary["results"] if row["status"] != "pass"), None)
        if first:
            bundle = directory / "cases" / first["case"] / "replay.zip"
            rerun = ["python3", "tests/ci/run.py", "replay", "--bundle", str(bundle),
                     "--output", str(args.output), "--build-dir", str(build)]
            if args.sdk:
                rerun += ["--sdk", str(args.sdk)]
            print(shlex.join(rerun))
            if replay:
                result = json.loads((bundle.parent / "result.json").read_text())
                if any(result[key] != replay[key] for key in ("status", "reason", "entered", "completed")):
                    print("Different first failure from captured run", file=sys.stderr)
                    return 2
                print("Reproduced original failure", file=sys.stderr)
        return status or 1
    if replay:
        print("Original failure did not reproduce", file=sys.stderr)
        return 1
    if profile.instrumentation == "coverage":
        coverage_report(directory, build, ctest, env)
    print(f"{len(selected)} cases verified ({'focused' if args.case else args.profile})")
    return 0


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("command", choices=["plan", "run", "replay"])
    parser.add_argument("--profile", choices=PROFILES)
    parser.add_argument("--case")
    parser.add_argument("--bundle", type=Path)
    parser.add_argument("--jobs", type=int, default=3)
    parser.add_argument("--sdk", type=Path)
    parser.add_argument("--build-dir", type=Path, help="Reuse a matching CMake tree")
    parser.add_argument("--output", type=Path, default=DEFAULT_OUTPUT)
    args = parser.parse_args()
    replay = None
    if args.command == "replay":
        if not args.bundle or args.profile or args.case:
            parser.error("replay requires --bundle and derives the profile and case from that bundle")
        replay = read_bundle(args.bundle)
        args.profile, args.case = replay["profile"], replay["case"]
    if args.profile not in PROFILES or args.jobs < 1:
        parser.error("choose a profile and a positive job count")
    if args.case is not None and not args.case.strip():
        parser.error("an empty case filter would match the whole profile")
    args.output = args.output.resolve()
    directory = args.output / args.profile / (datetime.now(timezone.utc).strftime("%Y%m%dT%H%M%SZ-") + uuid4().hex[:8])
    directory.mkdir(parents=True)
    print("Evidence", directory, flush=True)
    try:
        return exercise(args, directory, replay)
    except (OSError, RuntimeError, ValueError, subprocess.SubprocessError) as error:
        write_json(directory / "summary.json", {"profile": args.profile, "run": directory.name,
                   "errors": [str(error)], "status": "inconclusive"})
        raise


if __name__ == "__main__":
    try:
        sys.exit(main())
    except (OSError, RuntimeError, ValueError, KeyError, TypeError, BadZipFile, subprocess.SubprocessError) as error:
        sys.exit(f"Verification blocked: {error}")
