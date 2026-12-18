"""Reduce qualified integer observations, keeping independent processes separate."""

from collections import Counter, defaultdict, deque
from statistics import median

from flowbench.catalog import require
from .validate import HEADER, SECOND

TARGET = 60
POINT_HEADER = ("seriesId", "load", "status", "minFps", "medianFps", "maxFps",
                "medianTerminalFps", "medianP95Ms", "medianP99Ms", "worstMs")


def summarize_stamps(rows, *, intervals, load, target_hz=TARGET, recording=False):
    """Use exact gaps and ranks. Count completions in every covered (t, t+1s] window."""
    require(intervals > 0 and target_hz > 0 and load >= 0, "invalid measurement bounds")
    tail = deque(maxlen=60)
    # A minimum count occurs at t=0 or when a completion leaves the left side.
    starts = deque()
    worst_second = worst_start = None
    frequencies = Counter()
    longest = streak = late = twice = three = worst = count = 0
    first = final = previous = None
    for row in rows:
        if isinstance(row, dict):
            row = tuple(int(row[key]) for key in HEADER)
        timestamp, frame, serial, presented, action, units = row
        require(all(type(value) is int and 0 <= value < 2**64 for value in row)
                and action == count and units == load, "action, load or counter out of range")
        if previous is None:
            start = timestamp
        else:
            gap = timestamp - previous[0]
            require(gap > 0 and frame == previous[1] + 1 and serial > previous[2]
                    and presented == previous[3] + 1, "discontinuous clock or frame identity")
            frequencies[gap] += 1
            tail.append(gap)
            if gap > worst:
                worst, worst_index = gap, count
            if gap * target_hz > SECOND:
                late += 1
                twice += gap * target_hz > 2 * SECOND
                three += gap * target_hz > 3 * SECOND
                first = first or count
                final = count
                streak += 1
                longest = max(longest, streak)
            else:
                streak = 0
        while starts and timestamp - starts[0] >= SECOND:
            left = starts.popleft()
            completions = len(starts) + int(timestamp - left == SECOND)
            if worst_second is None or completions < worst_second:
                worst_second, worst_start = completions, left - start
        starts.append(timestamp)
        previous = row
        count += 1
    require(count == intervals + 1, "incomplete measurement")
    elapsed = previous[0] - start
    # Keep one counter per distinct ns gap instead of retaining millions of soak frames.
    ranks = [(intervals + 1) // 2, intervals // 2 + 1,
             (intervals * 95 + 99) // 100, (intervals * 99 + 99) // 100]
    found, seen = [], 0
    for gap, occurrences in sorted(frequencies.items()):
        seen += occurrences
        while len(found) < len(ranks) and seen >= ranks[len(found)]:
            found.append(gap)
    result = {"intervals": intervals, "elapsedNs": elapsed, "meanMs": elapsed / intervals / 1e6,
              "medianMs": (found[0] + found[1]) / 2e6, "p95Ms": found[2] / 1e6,
              "p99Ms": found[3] / 1e6, "worstMs": worst / 1e6, "worstInterval": worst_index}
    if recording:
        return {**result, "meanTurnUs": elapsed / intervals / 1000}
    return {**result, "fps": intervals * SECOND / elapsed,
            "terminalFps": len(tail) * SECOND / sum(tail), "terminalIntervals": len(tail),
            "terminalNs": sum(tail), "late": late, "overTwoBudgets": twice,
            "overThreeBudgets": three, "firstLate": first, "lastLate": final,
            "longestStreak": longest, "worstSecondCount": worst_second,
            "worstSecondStartNs": worst_start}


def _verdict(rows, count, duration):
    passing = [item[count] * SECOND >= TARGET * item[duration] for item in rows]
    return "above" if all(passing) else "mixed" if any(passing) else "below"


def _point(key, rows, repeats):
    series, phase, load = key
    point = {"seriesId": series, "phase": phase, "load": load, "status": "incomplete",
             "throughput": "unknown", "terminal": "unknown", "noLate": "unknown",
             "repeats": repeats, "valid": sum(item["status"] == "complete" for item in rows)}
    if point["valid"] != repeats or len(rows) != repeats:
        point["reason"] = ", ".join(sorted({item["reason"] or item["status"] for item in rows
                                           if item["status"] != "complete"})) or "repeat mismatch"
        return point
    require(len({item["processId"] for item in rows}) == repeats, "duplicate repeat")
    point.update(status="complete", worstMs=max(item["worstMs"] for item in rows),
                 intervals=sum(item["intervals"] for item in rows))
    for key in ("fps", "terminalFps", "p95Ms", "p99Ms", "meanMs", "meanTurnUs",
                "residentBytes", "pending", "traceBytes", "transitionNs"):
        values = [item.get(key) for item in rows]
        if None not in values:
            for label, fn in (("min", min), ("median", median), ("max", max)):
                point[label + key[0].upper() + key[1:]] = fn(values)
    if load:
        point["usPerUnit"] = point["medianMeanMs"] * 1000 / load
    if "fps" in rows[0]:
        late = sum(item["late"] for item in rows)
        point.update(late=late, latePercent=100 * late / point["intervals"],
                     longestStreak=max(item["longestStreak"] for item in rows),
                     terminalIntervals=min(item["terminalIntervals"] for item in rows),
                     noLate="fail" if late else "pass")
        if rows[0]["mode"] == "immediate":
            point["throughput"] = _verdict(rows, "intervals", "elapsedNs")
            point["terminal"] = _verdict(rows, "terminalIntervals", "terminalNs")
    return point


def aggregate(levels, repeats):
    """Keep holes in every phase. Matched sweep differences take precedence over pooled medians."""
    groups = defaultdict(list)
    for level in levels:
        groups[level["seriesId"], level["phase"], level["load"]].append(level)
    points = []
    previous = None
    for key in sorted(groups):
        point = _point(key, groups[key], repeats)
        if (previous and previous["seriesId"] == point["seriesId"]
                and previous["status"] == point["status"] == "complete"):
            left = {row["processId"]: row["meanMs"] for row in groups[previous_key]}
            pairs = [(left[row["processId"]], row["meanMs"]) for row in groups[key]
                     if row["processId"] in left]
            point["matchedPairs"] = len(pairs)
            if not pairs:
                pairs = [(previous["medianMeanMs"], point["medianMeanMs"])]
            step = point["load"] - previous["load"]
            point["marginalUs"] = median((right - low) * 1000 / step for low, right in pairs)
            if point["load"] == 2 * previous["load"]:
                point["doublingRatio"] = median(right / low for low, right in pairs)
        points.append(point)
        previous, previous_key = point, key
    return points
