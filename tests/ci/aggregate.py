"""Plan hosted jobs, stage public evidence and check every required result again."""

import argparse
from collections import Counter
import copy
import hashlib
import json
from pathlib import Path
import shutil
import sys
import tempfile
import zlib

from evidence import SCHEMA
from profiles import PROFILES, obligations, portable_case
from run import ROOT, digest as input_digest


PR = ("recording-debug", "recording-deferred-release", "asan", "native-portable")
MAIN = ("recording-release", "recording-deferred-debug", "recording-minimal", "recording-font",
        "coverage", "providers", "recording-viewport", "native-debug", "native-release", "native-shared", "native-baked",
        "native-no-interop", "native-dev", "native-dev-no-clay", "resources-source", "browser")
NIGHTLY = ("tsan", "fuzz", "fuzz-schema", "windows")
PACKAGES = {"native-release": ("installed", "resources-installed"),
            "native-shared": ("installed-shared",)}
HARDWARE = ("native-debug", "native-release", "native-dev", "native-dev-no-clay",
            "native-baked", "native-no-interop")
GENERATED = "flowui.app.editor.generated"
VISUAL = {"records-visual": {"body", "activate"}, "developer-visual": {"catalogue", "inspect"}}
BROWSER = {"initial": (400, 240), "resized": (640, 360)}


def slots(cadence):
    jobs = PR
    if cadence != "pr":
        jobs += MAIN
    if cadence in ("nightly", "release"):
        jobs += NIGHTLY
    return jobs


def profiles(job):
    if job == "hardware":
        return HARDWARE
    return ("recording-debug" if job == "windows" else job, *PACKAGES.get(job, ()))


def require(condition, reason):
    if not condition:
        raise ValueError(reason)


def checksum(path):
    digest = hashlib.sha256()
    with path.open("rb") as stream:
        for chunk in iter(lambda: stream.read(1024 * 1024), b""):
            digest.update(chunk)
    return digest.hexdigest()


def stage(root, destination, job):
    """Select reports explicitly. Never upload a build, live store or private socket."""
    destination.mkdir(parents=True, exist_ok=True)
    for profile in profiles(job):
        for run in (root / profile).glob("*/summary.json"):
            directory = run.parent
            target = destination / profile / directory.name
            target.mkdir(parents=True)
            for name in ("summary.json", "summary.md", "plan.json", "tests.xml", "coverage.txt"):
                path = directory / name
                if path.is_file() and not path.is_symlink():
                    shutil.copyfile(path, target / name)
            for pattern in ("cases/*/result.json", "cases/*/events.jsonl", "cases/*/replay.zip", "live/*/*.diff.ppm",
                            "live/*/*.comparison.json", "live/*/verification-live-results.json",
                            "live/*/records-visual.ppm", "live/*/developer-visual.ppm",
                            "browser/initial.png", "browser/resized.png"):
                for path in directory.glob(pattern):
                    if path.is_file() and not path.is_symlink() and path.resolve().is_relative_to(directory.resolve()):
                        output = target / path.relative_to(directory)
                        output.parent.mkdir(exist_ok=True, parents=True)
                        shutil.copyfile(path, output)
    if job in PACKAGES:
        source = root / "sdk.tar.gz"
        if source.exists():
            shutil.copyfile(source, destination / source.name)
            given = (root / "sdk.sha256").read_text().strip()
            require(checksum(source) == given, f"{job} package changed after installation")
            (destination / "sdk.sha256").write_text(given + "\n")
            sdk = root / "relocated SDK"
            files = [file for file in sdk.rglob("*") if file.is_file()]
            require(files, "Missing relocated package")
            (destination / "sdk.contents.sha256").write_text(input_digest(files) + "\n")
    if job == "hardware" and (root / "benchmark.json").is_file():
        shutil.copyfile(root / "benchmark.json", destination / "benchmark.json")


def expected(job, profile):
    config = PROFILES[profile]
    registered = obligations(config)
    if job == "windows":
        # The diagnostic checks require GCC or Clang spelling.
        registered.pop("flowui.values.element_diagnostics", None)
    if config.portable:
        registered = {name: checks for name, checks in registered.items() if portable_case(name)}
    return registered


def verify_captures(path, result, hardware):
    profile, case = result["profile"], result["case"]
    if case == "flowui.runtime.browser":
        for name, dimensions in BROWSER.items():
            source = path / "browser" / f"{name}.png"
            image = source.read_bytes()
            require(result["artifacts"][str(source.relative_to(path))] == checksum(source) and
                    image.endswith(b"IEND\xaeB`\x82") and
                    image.startswith(b"\x89PNG\r\n\x1a\n\x00\x00\x00\rIHDR") and
                    tuple(int.from_bytes(image[start:start+4], "big") for start in (16, 20)) == dimensions,
                    f"{name} browser screenshot is invalid")
    if case != "flowui.agentic.verification_live":
        return
    captures = list(path.glob("live/*/records-visual.ppm"))
    require(len(captures) == 1, f"{profile} missing or ambiguous visual evidence")
    directory = captures[0].parent
    for name, regions in VISUAL.items():
        source = directory / f"{name}.ppm"
        header = b"P6\n1100 720\n255\n"
        require(result["artifacts"][str(source.relative_to(path))] == checksum(source)
                and source.stat().st_size == len(header) + 1100 * 720 * 3 and source.read_bytes().startswith(header),
                f"{profile} {name} has invalid image or dimensions")
        if hardware:
            comparison = json.loads((directory / f"{name}.comparison.json").read_text())
            require(isinstance(comparison, dict) and (regions | {"window"}).issubset(comparison),
                    f"{profile} {name} missing protected regions")


def verify(job, profile, revision, path, plan, report, trace_seed=None):
    for record in (plan, report):
        require(record["schema"] == SCHEMA and record["profile"] == profile and
                record["run"] == path.name and record["partial"] is False,
                f"{job}/{profile} stale, focused or foreign run")
    identity = plan["identity"]
    require(identity["revision"] == revision and identity["dirty"] is False,
            f"{profile} wrong revision or dirty checkout")
    if job == "hardware":
        settings = identity["configuration"]
        require(settings.get("FLOWUI_REQUIRE_VULKAN_TEST_DEVICE") == "ON",
                "Qualified desktop ran without a required Vulkan device")
        if "dev" in PROFILES[profile].features:
            require(settings.get("FLOWUI_TEST_VISUAL_BASELINE"),
                    "Qualified desktop ran without its reviewed visual references")
    required = expected(job, profile)
    require(required and plan["selected"] == required, f"{profile} incomplete selection")
    if trace_seed is not None and GENERATED in required:
        require(plan["metadata"][GENERATED]["seed"] == trace_seed, f"{profile} stale nightly trace seed")
    require(report["errors"] == [] and
            Counter(row["case"] for row in report["results"]) == Counter(required.keys()),
            f"{profile} errors, missing or duplicate cases")
    for row in report["results"]:
        case = row["case"]
        require(row["status"] == "pass", f"{profile} {case} is {row['status']}")
        folder = path / "cases" / case
        result = json.loads((folder / "result.json").read_text())
        require(result["schema"] == SCHEMA and result["profile"] == profile and
                result["run"] == path.name and result["case"] == case and
                result["metadata"] == plan["metadata"][case] and
                result["eventsHash"] == checksum(folder / "events.jsonl") and
                result["identity"] == identity and result["status"] == "pass",
                f"{profile} {case} missing or stale result")
        require(set(required[case]).issubset(result["checkpoints"]),
                f"{profile} {case} missing checkpoints")
        verify_captures(path, result, job == "hardware")


def aggregate(root, cadence, revision, hardware, *, trace_seed=None, publish=True):
    if cadence == "nightly":
        require(trace_seed is not None and 0 <= trace_seed < 2**32, "nightly requires a uint32 trace seed")
    required = slots(cadence)
    if hardware or cadence == "release":
        required += ("hardware",)
    errors = []
    packages = {}
    for job in required:
        directory = root / f"verify-{job}"
        try:
            require(directory.is_dir(), f"missing job {job}")
            for profile in profiles(job):
                matches = list((directory / profile).glob("*/summary.json"))
                require(len(matches) == 1, f"{profile} expected one summary, found {len(matches)}")
                summary = matches[0]
                plan = json.loads((summary.parent / "plan.json").read_text())
                verify(job, profile, revision, summary.parent, plan, json.loads(summary.read_text()), trace_seed)
                if profile == "coverage":
                    require((summary.parent / "coverage.txt").stat().st_size, "no coverage evidence")
                if PROFILES[profile].sdk:
                    require((directory / "sdk.contents.sha256").read_text().strip() == plan["identity"]["sdk"],
                            f"{profile} tested a different SDK")
            if job in PACKAGES:
                archive = directory / "sdk.tar.gz"
                digest = checksum(archive)
                require(archive.stat().st_size and digest == (directory / "sdk.sha256").read_text().strip(),
                        f"{job} package checksum mismatch")
                packages[job] = digest
            if job == "hardware" and cadence in ("nightly", "release") and (ROOT / "Benchmark/run.py").is_file():
                benchmark = json.loads((directory / "benchmark.json").read_text())
                counts = benchmark["counts"]
                require(benchmark["revision"] == revision and benchmark["planHash"] and
                        counts["complete"] > 0 and sum(counts.values()) == counts["complete"],
                        "hardware benchmark incomplete or from a different revision")
        except (OSError, ValueError, KeyError, TypeError) as error:
            errors.append(f"{job} {error}")
    if publish:
        print(json.dumps({"revision": revision, "trace_seed": trace_seed, "required": required, "packages": packages,
                          "errors": errors}, indent=2))
    require(not errors, "required verification failed")


def self_test():
    with tempfile.TemporaryDirectory() as temporary:
        exercise_aggregate(Path(temporary))
    require({profile for job in slots("release") for profile in profiles(job)} == set(PROFILES),
            "Profile catalog and release matrix diverged")
    print("[checkpoint] aggregate")


def simulated_artifacts(directory, case):
    images = []
    if case == "flowui.runtime.browser":
        def chunk(name, data):
            return len(data).to_bytes(4, "big") + name + data + zlib.crc32(name + data).to_bytes(4, "big")

        (directory / "browser").mkdir()
        for name, (width, height) in BROWSER.items():
            path = directory / "browser" / f"{name}.png"
            header = width.to_bytes(4, "big") + height.to_bytes(4, "big") + bytes((8, 0, 0, 0, 0))
            pixels = zlib.compress(bytes((width + 1) * height))
            path.write_bytes(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", header) + chunk(b"IDAT", pixels) + chunk(b"IEND", b""))
            images.append(path)
    if case == "flowui.agentic.verification_live":
        live = directory / "live" / "sample"
        live.mkdir(parents=True)
        for name, regions in VISUAL.items():
            path = live / f"{name}.ppm"
            path.write_bytes(b"P6\n1100 720\n255\n" + bytes(1100 * 720 * 3))
            images.append(path)
            comparison = {region: {"changed": 0, "fraction": 0} for region in regions | {"window"}}
            (live / f"{name}.comparison.json").write_text(json.dumps(comparison))
    return {str(image.relative_to(directory)): checksum(image) for image in images}


def simulate(job, profile, directory):
    directory.mkdir(parents=True)
    selected = expected(job, profile)
    metadata = dict(schema=SCHEMA, profile=profile, run=directory.name, partial=False, selected=selected,
                    metadata={case: {"seed": 42} if case == GENERATED else {} for case in selected},
                    identity={"revision": "head", "dirty": False, "sdk": "tested",
                              "configuration": {"FLOWUI_TEST_VISUAL_BASELINE": "approved",
                                                "FLOWUI_REQUIRE_VULKAN_TEST_DEVICE": "ON"}})
    results = []
    for case, checkpoints in selected.items():
        folder = directory / "cases" / case
        folder.mkdir(parents=True)
        row = dict(case=case, status="pass")
        history = folder / "events.jsonl"
        history.touch()
        record = dict(row, checkpoints=checkpoints, metadata=metadata["metadata"][case],
                      eventsHash=checksum(history), artifacts=simulated_artifacts(directory, case),
                      **{key: metadata[key] for key in ("schema", "profile", "run", "identity")})
        (folder / "result.json").write_text(json.dumps(record))
        results.append(row)
    report = dict(metadata, results=results, errors=[])
    (directory / "plan.json").write_text(json.dumps(metadata))
    (directory / "summary.json").write_text(json.dumps(report))
    if profile == "coverage":
        (directory / "coverage.txt").write_text("coverage")
    return metadata, report


def exercise_aggregate(root):
    sample = "recording-debug"
    directory = root / sample / "one"
    plan, report = simulate(sample, sample, directory)
    verify(sample, sample, "head", directory, plan, report)
    for change in ({"errors": ["timeout"]}, {"partial": True}, {"run": "previous"},
                   {"results": []}, {"results": report["results"] * 2}):
        try:
            verify(sample, sample, "head", directory, plan, {**report, **change})
        except ValueError:
            continue
        raise RuntimeError(f"Bad report accepted for {list(change)}")
    skipped = copy.deepcopy(report)
    skipped["results"][0]["status"] = "skipped"
    for record, summary in ((plan, skipped), ({**plan, "selected": {}}, report),
                            ({**plan, "identity": {"revision": "other"}}, report)):
        try:
            verify(sample, sample, "head", directory, record, summary)
        except ValueError:
            continue
        raise RuntimeError("Bad case status, selection or revision accepted")
    (directory / "store.secret").touch()
    stage(root, root / "artifacts", sample)
    require(not list((root / "artifacts").rglob("store.secret")), "private file staged")
    staged = root / "artifacts" / sample / "one"
    verify(sample, sample, "head", staged, plan, report)
    path = staged / "cases" / "flowui.suite.integrity" / "result.json"
    path.write_text(json.dumps(dict(json.loads(path.read_text()), checkpoints=[])))
    try:
        verify(sample, sample, "head", staged, plan, report)
    except ValueError:
        pass
    else:
        raise RuntimeError("Accepted a pass without checkpoint evidence")
    for job in slots("release") + ("hardware",):
        output = root / f"verify-{job}"
        for profile in profiles(job):
            simulate(job, profile, output / profile / "one")
        if job == "hardware":
            (output / "benchmark.json").write_text(json.dumps({
                "revision": "head", "counts": {"complete": 1}, "planHash": "sample"}))
        if job in PACKAGES:
            archive = output / "sdk.tar.gz"
            archive.write_bytes(b"tested")
            (output / "sdk.sha256").write_text(checksum(archive))
            (output / "sdk.contents.sha256").write_text("tested")
    aggregate(root, "release", "head", True, publish=False)
    aggregate(root, "nightly", "head", True, trace_seed=42, publish=False)
    try:
        aggregate(root, "nightly", "head", True, trace_seed=43, publish=False)
    except ValueError:
        pass
    else:
        raise RuntimeError("Accepted stale generated traces")
    for relative in ("verify-native-shared/sdk.tar.gz", "verify-native-release/sdk.contents.sha256",
                     "verify-browser/browser/one/browser/resized.png",
                     "verify-hardware/native-dev/one/live/sample/records-visual.comparison.json"):
        artifact = root / relative
        original = artifact.read_bytes()
        artifact.write_bytes(b"{}")
        try:
            aggregate(root, "release", "head", True, publish=False)
        except ValueError:
            artifact.write_bytes(original)
        else:
            raise RuntimeError(f"Substituted {relative} passed release checks")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("command", choices=["matrix", "stage", "check", "self-test"])
    parser.add_argument("--cadence", choices=["pr", "main", "nightly", "release"], default="pr")
    parser.add_argument("--job", choices=(*slots("release"), "hardware"))
    parser.add_argument("--revision")
    parser.add_argument("--root", type=Path)
    parser.add_argument("--output", type=Path)
    parser.add_argument("--hardware", action="store_true")
    parser.add_argument("--trace-seed", type=int)
    args = parser.parse_args()
    if args.command == "matrix":
        print(json.dumps({"include": [{"job": name, "runner": "windows-2022" if name == "windows"
                                       else "ubuntu-24.04"} for name in slots(args.cadence)]}))
    elif args.command == "self-test":
        self_test()
    elif args.command == "stage" and args.job and args.root and args.output:
        stage(args.root, args.output, args.job)
    elif args.command == "check" and args.root and args.revision:
        aggregate(args.root, args.cadence, args.revision, args.hardware, trace_seed=args.trace_seed)
    else:
        parser.error("stage needs job, root and output. check needs root and revision")


if __name__ == "__main__":
    try:
        main()
    except (OSError, ValueError) as error:
        sys.exit(str(error))
