"""Check sealed receipts and replay the integer clock and action invariants."""

import csv
from collections import deque
from pathlib import Path

from flowbench.catalog import WORKLOADS, decode, require
from Workloads.scenes import PIXELS

HEADER = ["timeNs", "windowFrame", "submissionSerial", "presentedCount", "actionIndex",
          "completedUnits"]
SECOND = 1_000_000_000


def observations(directory: Path, chunks: int):
    """Stream ordered stamps and reconcile repeated soak boundaries without double counting."""
    previous = None
    for index in range(chunks or 1):
        filename = f"stamps-{index}.csv" if chunks else "stamps.csv"
        if chunks:
            chunk = decode((directory / f"chunk-{index}.json").read_bytes())
            require(chunk["pending"] >= 0 and
                    (chunk["residentBytes"] is None or chunk["residentBytes"] > 0),
                    "invalid chunk counters")
        with (directory / filename).open("r", encoding="ascii", newline="") as stream:
            reader = csv.reader(stream, strict=True)
            require(next(reader, None) == HEADER, "incorrect stamp schema")
            count = 0
            for fields in reader:
                require(len(fields) == len(HEADER) and all(field.isdecimal() for field in fields),
                        "malformed observation")
                stamp = tuple(map(int, fields))
                if count == 0:
                    boundary = stamp[0]
                if count == 0 and index:
                    require(stamp == previous, "missing or altered chunk boundary")
                else:
                    yield stamp
                previous = stamp
                count += 1
            require(2 <= count <= 32769, "empty or oversized chunk")
            if index + 1 < chunks:
                require(previous[0] - boundary >= 10 * SECOND, "premature chunk rotation")


def check_frames(directory: Path, planned: dict, level: dict) -> dict:
    """Prove that every interval is bracketed by consecutive observations at this load."""
    previous = None
    elapsed = first_late = count = 0
    tail = deque(maxlen=60)
    duration = planned["durationNs"]
    chunks = level["chunks"]
    require(0 < chunks <= (duration + 10 * SECOND - 1) // (10 * SECOND)
            if duration else chunks == 0, "unexpected chunk count")
    for stamp in observations(directory, chunks):
        require(stamp[4] == count and stamp[5] == planned["load"], "incorrect action or load")
        if previous is not None:
            gap = stamp[0] - previous[0]
            require(gap > 0 and stamp[1] == previous[1] + 1 and stamp[2] > previous[2]
                    and stamp[3] == previous[3] + 1, "discontinuous clock or frame identity")
            require(not duration or elapsed < duration, "samples after the end of the soak")
            elapsed += gap
            tail.append(gap)
            if not first_late and gap * 60 > SECOND:
                first_late = count
        count += 1
        previous = stamp
    intervals = count - 1
    require(elapsed >= duration if duration else intervals == planned["intervals"],
            "incomplete measurement")
    require(intervals == level["intervals"] and first_late == level["firstLateInterval"] and
            elapsed == level["elapsedNs"] and elapsed < planned["deadlineNs"],
            "level summary disagrees with raw samples")
    expected = count + planned["warmupFrames"] + 2
    require(level["warmupFrames"] == planned["warmupFrames"] and
            level["draws"] == level["layouts"] == level["builds"] == expected,
            "missing or unexpected turns")
    return {"intervals": intervals, "elapsedNs": elapsed, "lateAt": first_late,
            "tailCount": len(tail), "tailNs": sum(tail)}


def check_journey(directory: Path, workload, load: int, count: int) -> None:
    """Reconstruct every measured row range and the complete filtered ID order."""
    filtered = workload.name == "list.filter"
    orders = [workload.filter_digest(load, action) for action in (0, 1)] if filtered else []
    with (directory / "actions.csv").open("r", encoding="ascii", newline="") as stream:
        reader = csv.reader(stream, strict=True)
        require(next(reader, None) == ["actionIndex", "offsetPx", "firstVisible", "declaredRows",
                                      "visibleRows", "matches", "modelNs", "orderDigest"],
                "wrong list journey schema")
        for action in range(count + 1):
            fields = next(reader, None)
            require(fields and len(fields) == 8 and all(value.isdecimal() for value in fields),
                    "missing or corrupt list action")
            index, offset, first, declared, visible, matches, model_ns, digest = map(int, fields)
            require(index == action and offset == first * 28 and
                    (declared, visible, first) == workload.counts(load, action),
                    "incorrect scroll position or visible rows")
            if filtered:
                require((matches, digest) == orders[action % 2], "incorrect filter or sort order")
            else:
                require(matches == model_ns == digest == 0, "unexpected model operation")
        require(next(reader, None) is None, "extra list action")


def validate_process(output: Path, levels: list[dict], plan_hash: str, plan: dict) -> dict:
    """Validate terminal status, evidence, work and the exact positions of guarded steps."""
    result = decode((output / "result.json").read_bytes())
    settings, case = plan["settings"], plan["case"]
    require(result["planHash"] == plan_hash and result["profile"] == plan["profile"]
            and result["retired"] is True and result["error"]["code"] == 0
            and result["diagnosticErrors"] == 0
            and (not result["validationSkipped"] or settings["presentMode"] == "default"),
            "invalid process identity, runtime error or missing retirement")
    require(result["case"] == case["id"] and result["revision"] == case["revision"]
            and result["seed"] == case["seed"]
            and result.get("variant", "") == (plan.get("variant") or ""),
            "wrong case, variant or generator")
    workload = WORKLOADS[result["case"]]
    if "variants" in case:
        workload = workload.for_variant(plan["variant"])
    require({path.name for path in (output / "levels").iterdir()} ==
            {str(item["levelIndex"]) for item in levels}, "missing or unexpected level directories")
    completed = slow = 0
    base = None
    for planned in levels:
        directory = output / "levels" / str(planned["levelIndex"])
        level = decode((directory / "level.json").read_bytes())
        require(level["planHash"] == plan_hash and all(
            level[key] == planned[key] for key in ("levelIndex", "load", "phase")),
            "level identity changed")
        if slow >= 2 and planned["phase"] != "recovery":
            require(level["status"] == "not_run" and level["reason"] == "slow_guard",
                    "missing stop record")
            continue
        require(level["status"] == "complete" and level["pending"] >= 0 and
                level["accepted"] - level["completed"] == level["pending"],
                "incomplete level or broken submission counts")
        surface = case["surface"]
        expected_surface = (PIXELS[planned["load"]] if case["id"] == "gpu.pixels"
                            else (surface["width"], surface["height"]))
        require((level["width"], level["height"]) == expected_surface,
                "unexpected surface")
        stats = check_frames(directory, planned, level)
        count, elapsed = stats["intervals"], stats["elapsedNs"]
        digest = str(workload.expected_digest(level["load"], result["seed"], count))
        require(level["expectedDigest"] == digest, "fixture digest mismatch")
        if hasattr(workload, "counts"):
            observed = level["declaredUnits"], level["visibleUnits"], level["firstVisible"]
            require(observed == workload.counts(level["load"], count), "scene work changed")
        if case["id"] in ("list.scroll", "list.filter") and planned["intervals"]:
            check_journey(directory, workload, level["load"], count)
        if case["id"].startswith("viewport."):
            resizing = case["id"] == "viewport.resize"
            final_side = (1024 if count % 2 else 512) if resizing else planned["load"]
            require(level["outputSide"] == final_side and level["productions"] == level["draws"]
                    and level["replacements"] == (count if resizing else 0)
                    and (not resizing or count == planned["load"]),
                    "wrong viewport target, revisions or production count")
        if case["id"].startswith("image."):
            load = planned["load"]
            rejected = int(case["id"] == "image.capacity" and load == 256)
            require(level["peakBindings"] == load - rejected and
                    level["capacityRejections"] == rejected and
                    level["capacityRecovered"] is bool(rejected) and
                    0 <= level["pendingImages"] <= 512,
                    "invalid descriptor capacity or retirement evidence")
            if case["id"] == "image.stream":
                require(level["uploadedImages"] == load * level["draws"], "missing image batch")
            elif planned["levelIndex"] == 0:
                require(level["uploadedImages"] == load, "missing resident image")
        if settings["host"] == "recording":
            require(level["metric"] == "managed_turn" and level["mode"] == "recording"
                    and level["actualDigest"] == digest and level["traceBytes"] > 0
                    and level["traceBytes"] <= plan["limits"]["traceBytes"]
                    and level["traceCount"] == level["draws"] * (2 if case["id"] == "viewport.common" else 1),
                    "invalid recorded commands")
            measurement = f"{elapsed / count / 1000:.2f} µs/turn"
        else:
            require(level["metric"] == "post_draw" and level["actualDigest"] is None,
                    "invalid native measurement")
            require(settings["presentMode"] == "default" or
                    (settings["presentMode"] == level["mode"]
                     and settings["frameSlots"] == level["frameSlots"]), "renderer fallback")
            measurement = (f"{count * SECOND / elapsed:.2f} post-draw FPS, "
                           f"last {stats['tailCount']} at "
                           f"{stats['tailCount'] * SECOND / stats['tailNs']:.2f} FPS")
            if case["id"] == "image.capacity":
                measurement = (f"{level['peakBindings']} bindings, "
                               f"{level['capacityRejections']} expected rejections, "
                               f"recovery {'verified' if level['capacityRecovered'] else 'unneeded'}")
            if case["id"] == "viewport.resize":
                measurement = f"{count} verified replacements in {elapsed / 1e6:.2f} ms"
            if case["id"] == "image.stream":
                mib = count * level["load"] * 128 * 128 * 4 / (1024 * 1024)
                measurement += f", {mib * SECOND / elapsed:.2f} decoded MiB/s"
            if planned["phase"] == "ascending":
                slow = slow + 1 if count * SECOND < 15 * elapsed else 0
        completed += 1
        if base is None:
            base = level
            print(f"  {level['device']} · {level['mode']} · {level['width']}×{level['height']}")
        print(f"  {planned['phase']:10} {planned['load']:4} {case['axis']['name']}  {measurement}")
        if planned["phase"] == "recovery":
            require(level["load"] == base["load"], "incorrect recovery load")
            delta = elapsed / count - base["elapsedNs"] / base["intervals"]
            memory = "unavailable"
            if level["residentBytes"] is not None and base["residentBytes"] is not None:
                memory = f"{level['residentBytes'] - base['residentBytes']:+d} bytes"
            print(f"  Change from base  {delta / 1000:+.2f} µs/frame, RSS {memory}, "
                  f"pending {level['pending'] - base['pending']:+d}")
    require(result["levelsCompleted"] == completed and
            result["status"] == ("safety_stop" if slow >= 2 else "complete") and
            result["reason"] == ("slow_guard" if slow >= 2 else ""), "invalid final verdict")
    return result
