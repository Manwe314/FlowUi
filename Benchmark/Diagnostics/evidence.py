"""Admit immutable benchmark captures and reconcile them with side-channel actions."""

import csv
import json
import math
from pathlib import Path

from flowbench.catalog import WORKLOADS, file_hash, require
from .timing import timing


def _check_json(item, schema):
    require(item["schema"] == f"FlowUi.Agentic.{schema}" and item["schema_version"] == "1.0",
            f"unexpected {schema} schema")
    return item


def _read(path, schema):
    return _check_json(json.loads(path.read_bytes()), schema)


def _records(path, schema):
    with path.open(encoding="utf-8") as stream:
        return [_check_json(json.loads(line), schema) for line in stream]


def inventory(folder: Path, receipt):
    """Check all declared payloads under the capture directory before interpreting any file."""
    manifest_path = folder / "manifest.json"
    require(file_hash(manifest_path) == receipt["manifestHash"], "manifest changed")
    manifest = _read(manifest_path, "Capture")
    require(manifest["run_id"] == receipt["instance"] and manifest["capture_id"] == receipt["capture"]
            and manifest["status"] == "sealed", "unsealed or mismatched capture")
    names, ids = set(), {}
    for entry in manifest["artifacts"]:
        relative = Path(entry["path"])
        path = folder / relative
        require(not relative.is_absolute() and ".." not in relative.parts
                and path.resolve(strict=True).is_relative_to(folder.resolve())
                and not path.is_symlink() and path.is_file()
                and entry["artifact_id"] not in ids and relative not in names,
                "duplicate, missing or unsafe artifact")
        require(path.stat().st_size == int(entry["bytes"]) and file_hash(path) == entry["sha256"],
                f"truncated or changed {relative}")
        names.add(relative)
        ids[entry["artifact_id"]] = path
    require(names | {Path("manifest.json")} ==
            {path.relative_to(folder) for path in folder.rglob("*") if path.is_file()},
            "uninventoried evidence")
    return manifest, ids


def cadence(frames):
    """Mirror cadence_segments_1 exactly for one capture and one application window."""
    eligible = [frame for frame in frames if not frame["internal_window"]]
    require(len({(frame["run_id"], frame["window_id"]) for frame in eligible}) == 1,
            "ambiguous cadence series")
    previous, gaps = None, []
    excluded = discontinuities = 0
    for frame in sorted(eligible, key=lambda row: (int(row["begin_ns"]), int(row["window_frame"]))):
        if (not frame["submitted"] or not frame["presented"] or frame["canceled"] or
                frame["interrupted"] or frame["observer_activity"] or not int(frame.get("present_ns", 0))):
            excluded += 1
            previous = None
            continue
        if previous is not None:
            duration = int(frame["present_ns"]) - int(previous["present_ns"])
            if (int(frame["window_frame"]) != int(previous["window_frame"]) + 1
                    or int(frame["app_tick"]) < int(previous["app_tick"]) or duration <= 0):
                discontinuities += 1
            else:
                gaps.append(duration)
        previous = frame
    return {"valid_intervals": len(gaps), "elapsed_ns": sum(gaps),
            "excluded_frames": excluded, "discontinuities": discontinuities,
            "observed_frames": len(eligible),
            "p95_interval_ns": sorted(gaps)[(len(gaps) * 95 - 1) // 100] if gaps else None,
            "observed_fps": len(gaps) * 1e9 / sum(gaps) if gaps else None}


def _frames(folder, receipt, plan, first, end):
    case = plan["case"]
    workload = WORKLOADS[case["id"]]
    if plan.get("variant"):
        workload = workload.for_variant(plan["variant"])
    raw = _records(folder / "correlation/frames.jsonl", "Frame")
    frames = {(int(row["app_tick"]), int(row["window_id"]), int(row["window_frame"])): row
              for row in raw if not row["internal_window"]}
    require(len(raw) == len(frames) == end - first == receipt["ticks"],
            "missing or duplicate frame")
    path = folder.parent / "actions.csv"
    require(file_hash(path) == receipt["actionsHash"], "changed action table")
    with path.open(newline="") as stream:
        actions = list(csv.DictReader(stream, strict=True))
    require(len(actions) == len(frames), "missing action")
    previous = None
    for index, row in enumerate(actions):
        key = (int(row["appTick"]), int(row["windowId"]), int(row["windowFrame"]))
        require(key in frames and key[:2] == (first + index, receipt["window"])
                and int(row["actionIndex"]) == index
                and int(row["completedUnits"]) == receipt["load"]
                and int(row["digest"]) == workload.expected_digest(receipt["load"], case["seed"], index),
                "incorrect action, workload digest or tick")
        frame = frames[key]
        require(frame["run_id"] == receipt["instance"] and frame["submitted"] and frame["presented"]
                and not frame["canceled"] and not frame["interrupted"]
                and frame["submission"]["serial"] == row["submissionSerial"]
                and all(frame[key] == case["surface"][key] for key in ("width", "height")),
                "frame identity or render extent mismatch")
        if previous:
            require(int(row["timeNs"]) > int(previous["timeNs"])
                    and key[2] == int(previous["windowFrame"]) + 1
                    and int(row["submissionSerial"]) > int(previous["submissionSerial"]),
                    "discontinuous replay")
        previous = row
    events = _records(folder / "workload/actions.jsonl", "Action")
    require(all(row["run_id"] == receipt["instance"] and row["capture_id"] == receipt["capture"]
                and row["scenario_id"] == case["id"] for row in events)
            and [int(row["app_tick"]) for row in events if row["phase"] == "measured_step"]
            == list(range(first, end)) and events[-1]["phase"] == "cleanup"
            and events[-1]["result"] == "complete"
            and any(row.get("assertion") and row["passed"] and int(row["state_revision"]) == len(actions)
                    for row in events), "missing scenario coverage, assertion or cleanup")
    with (folder / "performance/frames.csv").open(newline="") as stream:
        exported = list(csv.DictReader(stream, strict=True))
    require(len(exported) == len(raw), "frame CSV count mismatch")
    for row, frame in zip(exported, raw):
        require(all(row[key] == str(frame[key]) for key in
                    ("run_id", "app_tick", "window_id", "window_frame", "present_ns", "frame_slot"))
                and row["submission_serial"] == frame["submission"]["serial"], "frame CSV misjoin")
    summary = _read(folder / "performance/summary.json", "Performance")
    require(summary["algorithm_version"] == "cadence_segments_1" and len(summary["windows"]) == 1,
            "unsupported cadence method")
    official = summary["windows"][0]
    observed = cadence(raw)
    require(official["run_id"] == receipt["instance"] and int(official["window_id"]) == receipt["window"]
            and math.isclose(official["observed_fps"], observed["observed_fps"] or 0, rel_tol=1e-8)
            and all((None if official[key] is None else int(official[key])) == value
                    for key, value in observed.items() if key != "observed_fps"),
            "cadence disagrees with Agentic summary")
    interval = ((int(actions[-1]["timeNs"]) - int(actions[0]["timeNs"])) /
                (len(actions) - 1)) if len(actions) > 1 else None
    return frames, observed, interval


def _memory(folder, section):
    sources = _read(folder / "memory/sources.json", "MemorySources")["sources"]
    names = {row["source_id"]: row["name"] for row in sources}
    data = {}
    total = weighted = 0
    seen = set()
    with (folder / "memory/samples.csv").open(newline="") as stream:
        for row in csv.DictReader(stream, strict=True):
            source = row["source_id"]
            identity = (source, row["window_id"], row["sequence"], row["epoch"])
            elapsed = int(row["end_ns"]) - int(row["begin_ns"])
            require(elapsed >= 0 and identity not in seen and source in names, "invalid memory source")
            seen.add(identity)
            if int(row["value_fields"]) & 1:
                live = int(row["logical_live_bytes"])
                weighted += live * elapsed
                total += elapsed
                data[source] = max(data.get(source, 0), live)
    summary = _read(folder / "memory/summary.json", "MemorySummary")
    require(total > 0 and len(seen) == int(section["retained_records"])
            and total == int(summary["total_weight_ns"])
            and math.isclose(weighted / total, summary["weighted_mean_live_bytes_per_observed_source"]),
            "incomplete memory intervals")
    return {"segments": len(seen), "meanLiveBytesPerObservedSource": weighted / total,
            "largestObservedSources": [{"name": names[key], "sourceId": key, "liveBytes": data[key]}
                                       for key in sorted(data, key=data.get, reverse=True)[:12]]}


def _images(folder, receipt, frames, files, case):
    images = _records(folder / "visual/frames.jsonl", "Image")
    seen = set()
    for row in images:
        key = (int(row["app_tick"]), int(row["window_id"]), int(row["window_frame"]))
        require(key not in seen and key in frames and row["run_id"] == receipt["instance"]
                and row["capture_id"] == receipt["capture"]
                and row["submission"] == frames[key]["submission"] and row["source"] == "window",
                "misjoined visual image")
        seen.add(key)
        width, height = case["surface"]["width"], case["surface"]["height"]
        image = files[row["source_ppm_artifact_id"]].read_bytes()
        header = f"P6\n{width} {height}\n255\n".encode("ascii")
        require(image.startswith(header) and len(image) == len(header) + width * height * 3,
                "truncated PPM image")
        if case["id"] == "layout.tiles":
            from Workloads.tiles import _rectangle
            action = key[0] - min(item[0] for item in frames)
            for index in range(receipt["load"] + 1):
                left, top, _, _, *rgba = _rectangle(index, case["seed"])
                if index == 0:
                    rgba = [240 + action % 16, (action >> 4) & 255, (action >> 12) & 255]
                if index == receipt["load"]:
                    left, top, rgba = 0, 0, [16, 24, 32]
                offset = len(header) + 3 * ((top + 5) * width + left + 8)
                require(image[offset:offset+3] == bytes(rgba[:3]), "unexpected tile checkpoint pixel")
    require(seen == frames.keys(), "missing image checkpoint")
    return {"verifiedImages": len(images)}


def analyze(target: Path, plan, receipt, mode):
    """Reconcile a sealed capture. Do not mix incomplete attribution with Release measurements."""
    folder = target / "evidence"
    manifest, files = inventory(folder, receipt)
    quality = _read(folder / "quality.json", "Quality")
    request = _read(folder / "request.json", "CaptureRequest")
    measurement = manifest["measurement"]
    case = plan["case"]
    section_name = "performance" if mode == "verify" else mode
    expected = {"performance": "performance_diagnose", "verify": "performance_verify",
                "memory": "memory_diagnose", "visual": "visual_inspect"}[mode]
    first = int(measurement["first_app_tick"])
    end = int(measurement["end_app_tick_exclusive"])
    section = quality["sections"][section_name]
    require(quality["complete"] and manifest["coverage"][section_name] == section["status"] == "complete"
            and not section["gaps"] and not section["uncertain"]
            and all(int(section[key]) == 0 for key in ("pending_records", "dropped_records", "evicted_records"))
            and measurement["profile"] == quality["profile"] == request["profile"] == expected
            and request["sections"][section_name] == "required"
            and request["scenario"]["digest"] == measurement["scenario_digest"] == receipt["levelHash"]
            == plan["fixtures"][str(receipt["load"])]["levelHash"]
            and int(request["measurement_ticks"]) == end - first == receipt["ticks"]
            and int(request["warmup_ticks"]) == plan["policy"]["warmupFrames"]
            and measurement["scenario_id"] == case["id"] and int(measurement["seed"]) == case["seed"]
            and int(measurement["scenario_revision"]) == case["revision"]
            and measurement["fixture_id"] == f"level-{receipt['load']}"
            and manifest["provenance"]["application_build_profile"]["commands_sha256"]
            == plan["build"]["facts"]["commandsHash"], "incomplete capture or incompatible request")
    frames, observed, interval = _frames(folder, receipt, plan, first, end)
    summary = {"cadence": observed, "meanReplayNs": interval, "limitations": manifest["limitations"],
               "quality": section, "artifactBytes": sum(int(row["bytes"]) for row in manifest["artifacts"])}
    rows = []
    if section_name == "performance":
        generation = int(measurement["timing_capture_generation"])
        require(generation > 0 and int(section["generation"]) == generation, "wrong generation")
        sources = json.loads((folder / "correlation/sources.json").read_bytes())
        names = {row["source_id"]: row["name"] for row in sources if row["owner_scope"] == "timing_zone"}
        rows, summary["timing"] = timing(folder / "performance/timing.csv", frames, generation, names,
                                         receipt["load"])
        if mode == "verify":
            require(observed["valid_intervals"] == len(frames) - 1, "ineligible verification cadence")
    elif mode == "memory":
        summary["memory"] = _memory(folder, section)
    else:
        summary["visual"] = _images(folder, receipt, frames, files, case)
    return rows, summary
