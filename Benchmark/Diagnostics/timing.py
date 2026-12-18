"""Import FlowUi timing v1 exports, preserving track, frame and submission ownership."""

from collections import defaultdict
import csv
import math

from flowbench.catalog import require

ROLES = ("work", "wait", "gap", "gpu", "dev")


def _number(row, key):
    value = row[key]
    require(value.isascii() and value.isdecimal() and int(value) < 2**64,
            f"invalid {key} in timing export")
    return int(value)


def _tree(spans, root_id, cpu):
    """Check all direct-child ranges. Return exclusive cost by invocation and root duration."""
    children = defaultdict(list)
    for identity, (parent, start, duration, depth, _) in spans.items():
        require(identity != root_id and (parent == root_id or parent in spans), "unknown parent")
        if parent == root_id:
            require(depth == 0, "root depth mismatch")
        else:
            _, origin, total, parent_depth, _ = spans[parent]
            require(depth == parent_depth + 1 and origin <= start
                    and start + duration <= origin + total, "scope escapes parent")
        children[parent].append((start, start + duration))
    totals = {}
    for parent, ranges in children.items():
        previous = -1
        total = 0
        for start, end in sorted(ranges):
            require(start >= previous and end >= start, "overlapping sibling spans")
            total += end - start
            previous = end
        totals[parent] = total
    exclusive = {}
    for identity, (_, _, duration, _, row) in spans.items():
        child_ns = totals.get(identity, 0)
        if cpu:
            require(_number(row, "direct_child_ns") == child_ns
                    and _number(row, "exclusive_ns") == duration - child_ns, "CPU hierarchy mismatch")
        exclusive[identity] = duration - child_ns
    return exclusive, totals.get(root_id, 0)


def _gpu_span(row, frame):
    submission = frame["submission"]
    require(all(int(submission[field]) == _number(row, key) > 0
                for field, key in (("device_id", "device_identity"), ("queue_id", "queue_identity"),
                                   ("serial", "submission_serial"))), "wrong GPU submission")
    bits, period = _number(row, "timestamp_valid_bits"), float(row["timestamp_period_ns"])
    duration = _number(row, "duration_ns")
    require(0 < bits <= 64 and math.isfinite(period) and period > 0
            and 0 <= _number(row, "start_tick") < 1 << bits
            and _number(row, "duration_ticks") < 1 << bits
            and abs(duration - _number(row, "duration_ticks") * period) <= 1,
            "invalid GPU timestamp or period")
    deviation = None
    if row["calibration_id"] and _number(row, "calibration_id"):
        require(_number(row, "cpu_aligned_start_ns") > 0, "missing GPU calibration origin")
        deviation = _number(row, "calibration_maximum_deviation_ns")
    return (_number(row, "parent_zone_index"), _number(row, "start_tick"),
            _number(row, "duration_ticks"), _number(row, "depth"), row), period, deviation


def _check_capture(row, generation, begin, end):
    require(_number(row, "reporting_capture_generation") == generation
            and _number(row, "capture_first_app_tick") == begin
            and _number(row, "capture_end_app_tick_exclusive") == end
            and row["reporting_capture_sealed"] == "1", "mismatched timing capture")
    for key in ("reporting_capture_overwritten_ticks", "reporting_capture_dropped_records",
                "reporting_capture_ingestion_failures", "reporting_capture_gpu_failures",
                "capture_pending_measurements", "capture_incomplete", "cpu_quality_dropped_records",
                "cpu_quality_stack_overflows", "cpu_quality_misnested_zones",
                "cpu_quality_clock_anomalies", "cpu_quality_descriptor_collisions"):
        require(_number(row, key) == 0, f"unqualified capture ({key})")


def timing(path, frames, generation, sources, load):
    """Return per-zone costs and independent coverage diagnostics for one capture."""
    begin, end = min(key[0] for key in frames), max(key[0] for key in frames) + 1
    descriptors, ticks, capture = {}, {}, None
    seen, seen_frames, seen_cpu = set(), set(), set()
    cpu, gpu = defaultdict(dict), defaultdict(dict)
    periods, gpu_epoch, deviations = {}, set(), []
    excluded = 0
    with path.open(encoding="utf-8", newline="") as stream:
        reader = csv.DictReader(stream, strict=True)
        for row in reader:
            require(None not in row and None not in row.values() and row["schema_version"] == "1"
                    and _number(row, "capture_generation") == generation,
                    "truncated timing export or wrong generation")
            kind = row["record_kind"]
            if kind == "capture":
                require(capture is None, "duplicate timing capture")
                _check_capture(row, generation, begin, end)
                capture = row
                continue
            if kind == "zone_descriptor":
                zone = row["zone_type_id"]
                require(zone not in descriptors and row["zone_name"]
                        and sources.get(zone) == row["zone_name"], "ambiguous source descriptor")
                descriptors[zone] = (row["zone_name"], row["zone_role"])
                continue
            tick = _number(row, "app_tick")
            if kind == "app_tick":
                # The exporter can include an extra empty boundary tick after measurement.
                require(begin <= tick <= end and tick not in ticks, "duplicate or unexpected tick")
                ticks[tick] = row
                continue
            if kind in ("window", "element_aggregate"):
                continue
            frame = (tick, _number(row, "window_id"), _number(row, "frame_number"))
            if kind == "frame":
                require(frame in frames and frame not in seen_frames, "duplicate or unknown frame")
                seen_frames.add(frame)
                continue
            require(kind in ("cpu_sample", "gpu_sample"), "unknown timing record")
            zone, scope = row["zone_type_id"], row["scope"]
            require(descriptors.get(zone) == (row["zone_name"], row["zone_role"])
                    and _number(row, "zone_role") < len(ROLES), "unresolved zone")
            require((scope == "frame" and frame in frames) or
                    (scope == "application" and begin <= tick < end and frame[1:] == (0, 0)),
                    "misjoined timing sample")
            identity = (kind, frame, row["track"], _number(row, "record_index"))
            require(identity not in seen, "duplicate timing sample")
            seen.add(identity)
            # Agentic v1 measures its own application callback across a safe point and
            # marks this isolated root Incomplete. Never rank it or infer a duration.
            if (kind == "cpu_sample" and scope == "application" and row["quality_flags"] == "32"
                    and row["zone_name"] == "flowui.agentic.scenario.callback"
                    and row["parent_invocation_id"] == "0" and row["depth"] == "0"):
                excluded += 1
                continue
            require(row["quality_flags"] == "1", "incomplete timing sample")
            if kind == "cpu_sample":
                if scope == "frame":
                    seen_cpu.add(frame)
                group = cpu[(tick, _number(row, "track"))]
                invocation = _number(row, "invocation_id")
                require(invocation not in group, "duplicate invocation")
                group[invocation] = (_number(row, "parent_invocation_id"), _number(row, "start_ns"),
                                     _number(row, "duration_ns"), _number(row, "depth"), row)
            else:
                require(scope == "frame" and row["zone_role"] == "3", "invalid GPU scope")
                span, period, deviation = _gpu_span(row, frames[frame])
                zone_index = _number(row, "zone_index")
                require(zone_index not in gpu[frame] and periods.setdefault(frame, period) == period,
                        "duplicate or inconsistent GPU query")
                gpu[frame][zone_index] = span
                gpu_epoch.add((_number(row, "device_epoch"), _number(row, "target_generation")))
                deviations.append(deviation)
    require(capture and seen_frames == seen_cpu == frames.keys()
            and set(range(begin, end)) <= ticks.keys(), "missing frame or tick coverage")
    require(len(gpu_epoch) <= 1 and (not gpu or gpu.keys() == frames.keys()),
            "incomplete GPU coverage or target changed")
    for tick in ticks.values():
        for key in ("gpu_quality_truncated_zones", "gpu_quality_unavailable_queries",
                    "gpu_quality_query_pool_failures", "gpu_quality_query_read_failures",
                    "gpu_quality_dropped_records"):
            if tick[key]:
                require(_number(tick, key) == 0, f"unqualified GPU timing ({key})")
    totals = defaultdict(list)
    track_ns = defaultdict(int)
    gpu_ns = 0
    for (_, track), group in cpu.items():
        costs, duration = _tree(group, 0, True)
        track_ns[track] += duration
        for invocation, exclusive in costs.items():
            row = group[invocation][-1]
            totals[(row["scope"], str(track), row["zone_type_id"])].append(exclusive)
    for frame, group in gpu.items():
        costs, duration = _tree(group, 2**32 - 1, False)
        period = periods[frame]
        if "gpu_duration_ns" in frames[frame]:
            require(abs(int(frames[frame]["gpu_duration_ns"]) - duration * period) <= 1,
                    "GPU root disagrees with frame")
        gpu_ns += duration * period
        for identity, exclusive in costs.items():
            row = group[identity][-1]
            totals[("frame", "gpu", row["zone_type_id"])].append(exclusive * period)
    require(gpu or all("gpu_duration_ns" not in frame for frame in frames.values()),
            "GPU timing rows missing")
    rows = []
    for (scope, track, zone), durations in sorted(totals.items()):
        name, role = descriptors[zone]
        rows.append({"load": load, "role": ROLES[int(role)], "scope": scope, "track": track,
                     "zone": name, "zoneId": zone, "frames": len(frames),
                     "exclusiveNs": sum(durations), "calls": len(durations),
                     "nsPerFrame": sum(durations) / len(frames),
                     "callsPerFrame": len(durations) / len(frames),
                     "nsPerCall": sum(durations) / len(durations)})
    wall = _number(capture, "capture_end_ns") - _number(capture, "capture_start_ns")
    require(wall > 0 and all(0 <= total <= wall for total in track_ns.values()),
            "CPU timing outside capture")
    return rows, {"excludedIncompleteCallbacks": excluded, "captureWallNs": wall,
                  "suppressedCpuZones": _number(capture, "cpu_quality_suppressed_zones"),
                  "incompleteCpuZones": _number(capture, "cpu_quality_incomplete_zones"),
                  "unattributedNsByTrack": {str(k): wall - v for k, v in track_ns.items()},
                  "gpuRootNs": gpu_ns if gpu else None,
                  "maxCalibrationDeviationNs": max(deviations) if deviations and None not in deviations else None}
