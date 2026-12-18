"""Independent, disposable builds of the library, two edits and an installed SDK consumer."""

import csv
from html import escape
import os
from pathlib import Path
import shutil
import signal
from statistics import median
import subprocess
import sys
import tempfile
import threading
import time

from .build import command, machine, source_identity, store_json
from .catalog import ROOT, canonical, decode, file_hash, require, sha256

EDITS = {"leaf": "src/FlowUi/Public/Core/BootStrap/Run.cpp",
         "header": "include/FlowUi/Public/Core/BootStrap/Run.hpp"}
INPUTS = ("CMakeLists.txt", "LICENSE", "assets", "cmake", "external", "include", "src",
          "shaders", "tools")


def _bytes(path):
    return sum(file.stat().st_size for file in path.rglob("*")
               if file.is_file() and not file.is_symlink())


def _snapshot(source, target):
    """Freeze actual build inputs, including local edits and initialized nested submodules."""
    for name in INPUTS:
        path = source / name
        if path.is_dir():
            shutil.copytree(path, target / name,
                            ignore=shutil.ignore_patterns(".git", "build", "Build", "__pycache__"))
        else:
            shutil.copy2(path, target / name)
    for dependency in ("plutosvg/plutovg", "msdf-atlas-gen/msdfgen"):
        require((target / "external" / dependency / "CMakeLists.txt").is_file(),
                f"initialize recursive submodule {dependency}")
    return sha256(canonical({str(path.relative_to(target)): file_hash(path)
                             for path in target.rglob("*") if path.is_file()}))


def _command(command_line, output, phase, env, timer):
    log = output / f"{phase}.log"
    costs = output / f"{phase}.resources"
    args = list(map(str, command_line))
    if timer:
        args = [timer, "-o", str(costs), "-f", "%U %S %M", *args]
    with log.open("xb") as stream:
        def terminate():
            if child.poll() is None:
                try:
                    if os.name == "posix":
                        os.killpg(child.pid, signal.SIGKILL)
                    else:
                        child.kill()
                except ProcessLookupError:
                    pass

        # A timed wait on POSIX polls with exponential backoff. That quantizes
        # very short no-op samples. A separate deadline lets wait() block instead.
        watchdog = threading.Timer(3600, terminate)
        start = time.perf_counter_ns()
        child = subprocess.Popen(args, cwd=output, env=env, stdout=stream, stderr=subprocess.STDOUT,
                                 start_new_session=os.name == "posix")
        watchdog.start()
        try:
            code = child.wait()
            elapsed = time.perf_counter_ns() - start
        finally:
            watchdog.cancel()
            watchdog.join()
            if child.poll() is None:
                terminate()
                child.wait()
    row = {"phase": phase, "elapsedNs": elapsed, "exitCode": code,
           "cpuSeconds": None, "peakChildRssKiB": None}
    if timer and costs.exists() and not code:
        user, system, rss = costs.read_text().split()
        row.update(cpuSeconds=float(user) + float(system), peakChildRssKiB=int(rss))
    store_json(output / f"{phase}.json", {"schemaVersion": 1, "command": args, **row})
    require(code == 0, f"{phase} returned {code}, see {output.name}/{log.name}")
    return row


def _dependencies(build, source):
    entries = subprocess.check_output(["ninja", "-C", build, "-t", "deps"], text=True)
    names = {str(source / path): phase for phase, path in EDITS.items()}
    dependencies = {phase: set() for phase in EDITS}
    for line in entries.splitlines():
        if ": #deps " in line:
            obj = line.split(": #deps ", 1)[0]
        elif line.strip() in names:
            dependencies[names[line.strip()]].add(obj)
    require(len(dependencies["leaf"]) == 1 and dependencies["header"],
            "Ninja did not record the edited dependencies")
    return dependencies


def _sample(source, directory, options, jobs, timer):
    directory.mkdir()
    with tempfile.TemporaryDirectory(dir=directory) as temporary:
        root = Path(temporary)
        work = root / "work"
        src, build = work / "source", work / "build"
        prefix, consumer = root / "sdk", root / "consumer"
        shutil.copytree(source, src)
        env = dict(os.environ, CCACHE_DISABLE="1", LC_ALL="C", TMPDIR=temporary)
        build_args = ["cmake", "--build", build, "-j", str(jobs)]
        parameters = ["-G", "Ninja", "-DCMAKE_EXPORT_COMPILE_COMMANDS=ON",
                      "-DCMAKE_POSITION_INDEPENDENT_CODE=ON", "-DFETCHCONTENT_FULLY_DISCONNECTED=ON",
                      "-DCMAKE_C_COMPILER_LAUNCHER=", "-DCMAKE_CXX_COMPILER_LAUNCHER="]
        rows = []

        def measure(phase, args, expected=None):
            ledger = build / ".ninja_log"
            before = ledger.stat().st_size if ledger.exists() else 0
            row = _command(args, directory, phase, env, timer)
            graph = consumer if phase == "consumer" else build
            objects, edges = set(), []
            if phase in ("consumer", "clean", "noop", *EDITS):
                with (graph / ".ninja_log").open("rb") as stream:
                    stream.seek(0 if phase == "consumer" else before)
                    for line in stream.read().decode().splitlines():
                        if line.startswith("#"):
                            continue
                        entry = line.split("\t")[3]
                        edges.append(entry)
                        if entry.endswith((".o", ".obj")):
                            objects.add(entry)
                row["translationUnits"] = len(objects)
                store_json(directory / f"{phase}.edges.json",
                           {"schemaVersion": 1, "edges": edges, "expectedObjects": sorted(expected or [])})
                if expected is not None:
                    require(objects == expected, f"{phase} rebuilt unexpected translation units")
                else:
                    require(objects, f"{phase} compiled no translation units")
                if phase == "noop":
                    require(not edges, "immediate rebuild was not a no-op")
            rows.append(row)

        measure("configure", ["cmake", "-S", src, "-B", build, *parameters,
                              f"-DCMAKE_INSTALL_PREFIX={prefix}", *options])
        measure("clean", build_args)
        measure("stage", ["cmake", "--install", build])
        measure("noop", build_args, set())
        measure("consumerConfigure", ["cmake", "-S", ROOT / "cmake/InstalledConsumer",
                                      "-B", consumer, *parameters, options[0],
                                      f"-DCMAKE_PREFIX_PATH={prefix}"])
        measure("consumer", ["cmake", "--build", consumer, "-j", str(jobs)])
        for label, graph in (("library", build), ("consumer", consumer)):
            with (directory / f"{label}.commands.txt").open("xb") as stream:
                subprocess.run(["ninja", "-C", graph, "-t", "commands"], stdout=stream, check=True)
            shutil.copyfile(graph / "CMakeCache.txt", directory / f"{label}.cmake.txt")
        binary = consumer / "bin" / ("flowui_bench_sdk.exe" if os.name == "nt" else "flowui_bench_sdk")
        assets = next(prefix.rglob("fonts/Inter.arfont"), None)
        require(assets and binary.is_file(), "missing installed assets or consumer executable")
        sizes = {"installedBytes": _bytes(prefix), "assetBytes": _bytes(assets.parent.parent),
                 "executableBytes": binary.stat().st_size}
        expected = _dependencies(build, src)
        # Ninja records absolute paths. Restore each prepared clone under the same private
        # path so that both edits start from the exact clean graph and timestamps.
        baseline = root / "prepared"
        work.rename(baseline)
        for phase, name in EDITS.items():
            shutil.copytree(baseline, work, symlinks=True)
            os.utime(src / name)
            measure(phase, build_args, expected[phase])
            work.rename(root / phase)
    return rows, sizes


def _publish(output, summary, rows, plots):
    fields = ("repeat", "phase", "elapsedNs", "cpuSeconds", "peakChildRssKiB", "exitCode",
              "translationUnits", "installedBytes", "executableBytes", "assetBytes")
    with (output / "phases.csv").open("x", encoding="utf-8", newline="") as stream:
        writer = csv.DictWriter(stream, fieldnames=fields)
        writer.writeheader()
        writer.writerows(rows)
    summary["samplesHash"] = file_hash(output / "phases.csv")
    title = f"FlowUi build cost · {summary['variant']} · {summary['jobs']} parallel jobs"
    parts = ['<!doctype html><meta charset="utf-8"><title>Build cost</title>',
             '<style>body{font:16px system-ui;color:#183852;margin:2em auto;max-width:1000px}'
             'td,th{padding:.45em 1em;text-align:right}img{width:100%}</style>',
             f"<h1>{escape(title)}</h1><p>{summary['completed']} of {summary['repeats']} builds complete.</p>",
             '<p><a href="plan.json">Plan</a> · <a href="phases.csv">Samples</a> · '
             '<a href="summary.json">Summary</a></p>']
    if rows and plots:
        try:
            plot = subprocess.run([sys.executable, "-B", ROOT / "Analyzer/buildplots.py", output, title],
                                  env=dict(os.environ, MPLCONFIGDIR=str(output / ".matplotlib")),
                                  capture_output=True, timeout=90)
            if plot.returncode:
                (output / "plot-errors.log").write_bytes(plot.stderr)
                summary.update(status="failed", plotError="Build chart failed. See plot-errors.log")
            else:
                parts.append('<a href="build.svg"><img src="build.png" alt="Seconds by build phase '
                             'and installed bytes"></a>')
        except (OSError, subprocess.SubprocessError) as error:
            summary.update(status="failed", plotError=str(error))
    if rows:
        parts.append("<table><tr><th>Phase</th><th>Median wall seconds</th><th>Translation units</th></tr>")
        for phase in dict.fromkeys(row["phase"] for row in rows):
            matching = [item for item in rows if item["phase"] == phase]
            value = median(item["elapsedNs"] for item in matching) / 1e9
            parts.append(f'<tr><td>{phase}</td><td>{value:.4f}</td>'
                         f'<td>{matching[0].get("translationUnits", "—")}</td></tr>')
        parts.append("</table>")
    for key in ("error", "plotError"):
        if key in summary:
            parts.append("<p>" + escape(summary[key]) + "</p>")
    store_json(output / "summary.json", summary)
    (output / "index.html").write_text("".join(parts), encoding="utf-8")


def report(output: Path, plots=True) -> int:
    """Rebuild the cost report offline, cross-checking each successful phase against its receipt."""
    from Analyzer.report import _new_output

    plan = decode((output / "plan.json").read_bytes())
    summary = decode((output / "summary.json").read_bytes())
    require(plan["case"] == summary["case"] == "build.cost"
            and all(plan[key] == summary[key] for key in ("jobs", "variant", "repeats"))
            and summary["samplesHash"] == file_hash(output / "phases.csv"),
            "changed build experiment")
    with (output / "phases.csv").open(encoding="utf-8", newline="") as stream:
        rows = list(csv.DictReader(stream, strict=True))
    phases = ("configure", "clean", "stage", "noop", "consumerConfigure", "consumer", "leaf", "header")
    require(len(rows) == len(phases) * summary["completed"], "incomplete build evidence")
    for index, row in enumerate(rows):
        repeat, position = divmod(index, len(phases))
        phase = phases[position]
        saved = decode((output / f"repeat-{repeat:02d}" / f"{phase}.json").read_bytes())
        require(row["phase"] == saved["phase"] == phase and int(row["repeat"]) == repeat
                and int(row["elapsedNs"]) == saved["elapsedNs"]
                and int(row["exitCode"]) == saved["exitCode"] == 0, "phase identity mismatch")
        for key in ("installedBytes", "assetBytes", "executableBytes", "elapsedNs"):
            row[key] = int(row[key])
    target = _new_output(output)
    shutil.copyfile(output / "plan.json", target / "plan.json")
    summary.pop("plotError", None)
    summary["status"] = "complete" if summary["completed"] == plan["repeats"] else "failed"
    _publish(target, summary, rows, plots)
    print(f"Build report  {target / 'index.html'}")
    return 0 if summary["status"] == "complete" else 4


def run(output: Path, source: Path, variant: str, jobs: int, repeats: int = 5, plots=True) -> int:
    """Benchmark one build variant with fresh, private input trees per repetition."""
    source, output = source.resolve(), output.resolve()
    require(variant in ("static", "shared", "symbols", "baker"), "invalid build variant")
    require(1 <= jobs <= 256 and 1 <= repeats <= 100, "invalid jobs or repeats")
    require(not any(output.is_relative_to(source / root) for root in INPUTS), "recursive output")
    output.mkdir(parents=True, exist_ok=False)
    options = ["-DCMAKE_BUILD_TYPE=" + ("RelWithDebInfo" if variant == "symbols" else "Release"),
               "-DBUILD_SHARED_LIBS=" + ("ON" if variant == "shared" else "OFF"),
               "-DFLOWUI_BUILD_FONT_BAKER=" + ("ON" if variant == "baker" else "OFF"),
               "-DFLOWUI_BUILD_TESTS=OFF", "-DFLOWUI_BAKED_CHANGES=OFF", "-DFLOWUI_INSTALL=ON"]
    timer = "/usr/bin/time" if sys.platform.startswith("linux") and Path("/usr/bin/time").is_file() else None
    summary = {"schemaVersion": 1, "case": "build.cost", "variant": variant, "jobs": jobs,
               "repeats": repeats, "completed": 0, "status": "complete"}
    rows = []
    try:
        with tempfile.TemporaryDirectory(dir=output) as temp:
            frozen = Path(temp)
            snapshot = _snapshot(source, frozen)
            store_json(output / "plan.json", {**summary, "source": source_identity(source),
                       "snapshotHash": snapshot, "options": options, "edits": EDITS,
                       "compiler": command([os.environ.get("CXX", "c++"), "--version"]),
                       "generator": command(["ninja", "--version"]), "compilerCache": False,
                       "environment": machine(), "resourceTimer": timer})
            for index in range(repeats):
                directory = output / f"repeat-{index:02d}"
                print(f"Building disposable {variant} sample {index + 1}/{repeats}", flush=True)
                samples, sizes = _sample(frozen, directory, options, jobs, timer)
                rows.extend(dict(sample, repeat=index, **sizes) for sample in samples)
                summary["completed"] += 1
    except (OSError, ValueError, subprocess.SubprocessError) as error:
        summary.update(status="failed", error=str(error))
        print(error, file=sys.stderr)
    _publish(output, summary, rows, plots)
    return 0 if summary["status"] == "complete" else 4
