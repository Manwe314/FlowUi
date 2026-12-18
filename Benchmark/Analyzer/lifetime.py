"""Check each window clock independently and measure cold launch with a parent clock."""

import csv
from html import escape
import statistics
import subprocess
import threading
import time

from flowbench.build import machine, store_json
from flowbench.catalog import Catalog, decode, file_hash, require
from .report import _new_output

CASES = (
    "windows.concurrent",
    "windows.churn",
    "windows.restore",
    "lifecycle.start",
    "lifecycle.idle",
    "interaction.shortcuts",
    "interaction.popup",
)


def verify(plan, item, load):
    readiness = "reopenToReady" if plan.get("variant") == "reopen" else "spawnToReady"
    require(
        item["retired"]
        and item["load"] == load
        and item["readyNs"] > 0
        and item["retirementNs"] > 0
        and item[readiness + "Ns"] > 0,
        "missing lifecycle evidence",
    )
    if plan["case"] == "windows.concurrent" or plan["case"].startswith("interaction."):
        if plan["case"].startswith("interaction."):
            cycle = 8 if plan["case"] == "interaction.popup" else 2
            require(
                item["activations"] == (plan["warm"] + plan["intervals"]) // cycle,
                "gesture did not activate exactly once per cycle",
            )
        aliases = [[] for _ in range(load if plan["case"] == "windows.concurrent" else 1)]
        for alias, action, timestamp, frame, serial in item["samples"]:
            require(0 <= alias < len(aliases), "unknown window")
            track = aliases[alias]
            require(
                len(track) == action
                and (
                    not track
                    or timestamp > track[-1][0]
                    and frame == track[-1][1] + 1
                    and serial > track[-1][2]
                ),
                "window frame jump",
            )
            track.append((timestamp, frame, serial))
        require(all(len(track) == plan["intervals"] + 1 for track in aliases), "incomplete window")
        return [
            {
                "window": alias,
                "intervals": len(track) - 1,
                "meanMs": (track[-1][0] - track[0][0]) / (len(track) - 1) / 1e6,
                "worstMs": max(b[0] - a[0] for a, b in zip(track, track[1:])) / 1e6,
            }
            for alias, track in enumerate(aliases)
        ]
    if plan["case"] in ("windows.churn", "windows.restore"):
        require(len(item["cycles"]) == load, "missing child")
        previous = 0
        for start, drawn, close, retired in item["cycles"]:
            require(previous <= start < drawn <= close < retired, "overlapping window lifetimes")
            previous = retired
        if plan["case"] == "windows.restore":
            return [
                {
                    "cycle": index,
                    "resizeMs": (drawn - start) / 1e6,
                    "restoreMs": (retired - close) / 1e6,
                }
                for index, (start, drawn, close, retired) in enumerate(item["cycles"])
            ]
        return [
            {
                "cycle": index,
                "requestToDrawMs": (drawn - start) / 1e6,
                "closeToRetireMs": (retired - close) / 1e6,
            }
            for index, (start, drawn, close, retired) in enumerate(item["cycles"])
        ]
    require(
        item["activations"] == 1 and item["firstNs"] >= item["readyNs"] and item["responseNs"] > 0,
        "missing first frame or invalid activation",
    )
    if plan["case"] == "lifecycle.idle":
        require(item["idleNs"] >= 10_000_000_000, "idle interval too short")
    return [
        {
            readiness + "Ms": item[readiness + "Ns"] / 1e6,
            "firstMs": item["firstNs"] / 1e6,
            "retirementMs": item["retirementNs"] / 1e6,
            "responseMs": item["responseNs"] / 1e6,
            "redraws": item["frames"] - 1,
            "cpuSeconds": item["cpuSeconds"],
        }
    ]


def run(output, runner, case, profile, variant, loads, smoke=False, plots=True):
    settings = Catalog.load().profiles[profile]
    require(
        case in CASES and settings["host"] in ("recording", "native"),
        "invalid window host",
    )
    if profile == "recording":
        require(
            case != "lifecycle.idle" and (case != "windows.churn" or max(loads) <= 50),
            "recording lifetime exceeds the bounded trace allowance",
        )
    binary = runner.with_name("flowui_bench_lifetime" + runner.suffix)
    mode = "recording" if profile == "recording" else settings["presentMode"]
    repeats = 1 if smoke else 3 if mode != "recording" and case == "windows.concurrent" else 5
    output.mkdir(parents=True, exist_ok=False)
    plan = {
        "schemaVersion": 1,
        "case": case,
        "profile": profile,
        "variant": variant,
        "loads": loads * repeats,
        "intervals": 12 if smoke else 32 if mode == "recording" else 240,
        "mode": mode,
        "warm": 4 if smoke else 8 if mode == "recording" else 60,
        "environment": machine(),
        "binaryHash": file_hash(binary),
        "delivery": (
            "independent wake then normalized sink"
            if case == "lifecycle.idle"
            else "normalized sink after draw"
        ),
    }
    if case == "interaction.popup":
        plan.update(
            intervals=16 if smoke else plan["intervals"],
            warm=8 if smoke or mode == "recording" else 64,
        )
    store_json(output / "lifetime.json", plan)
    hashes = {}
    for index, load in enumerate(plan["loads"]):
        folder = output / ("retained" if variant == "repeat" else f"session-{index}")
        folder.mkdir(exist_ok=True)
        args = [binary, case, str(load), profile, "smoke" if smoke else "standard"]
        if variant == "reopen":
            args.append("reopen")
        with (folder / f"stderr-{index}.log").open("xb") as log:
            started = time.perf_counter_ns()
            with subprocess.Popen(args, cwd=folder, stdout=subprocess.PIPE, stderr=log) as child:
                guard = threading.Timer(100, child.kill)
                guard.start()
                try:
                    line = child.stdout.readline()
                    if variant == "reopen":
                        require(
                            line.strip() == b"ready"
                            and child.stdout.readline().strip() == b"retired",
                            "first application failed before reopen",
                        )
                        started = time.perf_counter_ns()
                        line = child.stdout.readline()
                    ready = time.perf_counter_ns()
                    result = child.stdout.read()
                    code = child.wait()
                finally:
                    guard.cancel()
                    if child.poll() is None:
                        child.kill()
                require(code == 0 and line.strip() == b"ready", f"{case} failed, see {folder}")
        item = decode(result)
        item["reopenToReadyNs" if variant == "reopen" else "spawnToReadyNs"] = ready - started
        target = output / f"trial-{index}.json"
        store_json(target, item)
        hashes[target.name] = file_hash(target)
        verify(plan, item, load)
    store_json(
        output / "seal.json",
        {"schemaVersion": 1, "planHash": file_hash(output / "lifetime.json"), "hashes": hashes},
    )
    return report(output, plots)


def report(run, plots=True):
    plan = decode((run / "lifetime.json").read_bytes())
    seal = decode((run / "seal.json").read_bytes())
    require(seal["planHash"] == file_hash(run / "lifetime.json"), "altered lifetime plan")
    rows = []
    for index, load in enumerate(plan["loads"]):
        file = run / f"trial-{index}.json"
        require(file_hash(file) == seal["hashes"][file.name], "altered trial")
        rows.extend(
            {"trial": index, "load": load, **item}
            for item in verify(plan, decode(file.read_bytes()), load)
        )
    output = _new_output(run)
    with (output / "levels.csv").open("w", newline="") as stream:
        writer = csv.DictWriter(stream, fieldnames=rows[0].keys())
        writer.writeheader()
        writer.writerows(rows)
    title = escape(plan["case"] + " · " + plan["profile"])
    html = (
        f'<!doctype html><meta charset="utf-8"><h1>{title}</h1><a href="levels.csv">All timings</a>'
    )
    if plots:
        import matplotlib

        matplotlib.use("Agg")
        from matplotlib import pyplot

        fig, axis = pyplot.subplots(figsize=(9, 5), layout="constrained")
        for field in rows[0]:
            if field.endswith("Ms"):
                axis.scatter(
                    [row["load"] for row in rows], [row[field] for row in rows], label=field
                )
        axis.set(xlabel="Load", ylabel="Time (ms)", title=title)
        axis.legend()
        for fmt in ("svg", "png"):
            fig.savefig(output / f"times.{fmt}")
        pyplot.close(fig)
        html += '<p><img src="times.svg" alt="Measured times"></p>'
    for field in rows[0]:
        if field.endswith("Ms"):
            html += (
                f"<p>{field} · median {statistics.median(item[field] for item in rows):.4g} ms</p>"
            )
    (output / "index.html").write_text(html, encoding="utf-8")
    print(output / "index.html")
    return 0
