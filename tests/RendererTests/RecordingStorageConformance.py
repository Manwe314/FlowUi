"""Compile the real storage implementation against an SDK-free selected graphics family."""

import argparse
import json
from pathlib import Path
import shutil
import subprocess


def run_checked(command, log):
    result = subprocess.run(command, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
    log.write_text(result.stdout)
    if result.returncode:
        raise RuntimeError(f"Command failed ({result.returncode}); see {log}\n{result.stdout[-5000:]}")
    return result.stdout


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--source", type=Path, required=True)
    parser.add_argument("--build", type=Path, required=True)
    parser.add_argument("--compiler", required=True)
    args = parser.parse_args()
    args.build.mkdir(parents=True, exist_ok=True)
    records = []
    for development, mapping in ((0, 0), (0, 1), (1, 0), (1, 1)):
        variant = f"dev-{development}-mapping-{mapping}"
        build = args.build / variant
        run_checked(["cmake", "-S", str(args.source / "tests/RendererTests/RecordingStorage"),
                     "-B", str(build), "-G", "Ninja", f"-DCMAKE_CXX_COMPILER={args.compiler}",
                     "-DCMAKE_BUILD_TYPE=Debug", "-DCMAKE_CXX_FLAGS_DEBUG=-O0",
                     f"-DFLOWUI_RECORDING_DEV_MODE={development}", f"-DFLOWUI_RECORDING_DIRECT_MAPPING={mapping}"],
                    args.build / f"configure-{variant}.log")
        run_checked(["cmake", "--build", str(build), "-j2"],
                    args.build / f"build-{variant}.log")
        run_checked(["ctest", "--test-dir", str(build), "--output-on-failure"],
                    args.build / f"ctest-{variant}.log")
        dependencies = run_checked(["ninja", "-C", str(build), "-t", "deps"],
                                   args.build / f"dependencies-{variant}.log")
        forbidden = [line for line in dependencies.splitlines()
                     if "/vulkan/" in line or "/GLFW/" in line or "vk_mem_alloc.h" in line]
        if forbidden:
            raise AssertionError(f"Recording storage imported native SDK dependencies: {forbidden}")
        binary = build / "flowui_recording_storage_tests"
        native_symbols = []
        if shutil.which("nm"):
            symbols = run_checked(["nm", "-u", str(binary)],
                                  args.build / f"symbols-{variant}.log")
            native_symbols = [line for line in symbols.splitlines()
                              if line.split() and line.split()[-1].startswith(("vk", "glfw"))]
            if native_symbols:
                raise AssertionError(f"Recording storage retained native API symbols: {native_symbols}")
        records.append({"development": development, "direct_mapping": mapping, "configure_exit": 0, "build_exit": 0,
                        "ctest_exit": 0, "native_sdk_dependencies": forbidden,
                        "native_api_symbols": native_symbols})
    (args.build / "results.json").write_text(json.dumps(records, indent=2) + "\n")
    print("Actual storage recording conformance passed in production and development builds; no native SDK dependencies.")


if __name__ == "__main__":
    main()
