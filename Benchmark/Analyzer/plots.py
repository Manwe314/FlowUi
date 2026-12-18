"""Headless rendering worker. Only this process imports plotting dependencies."""

from collections import defaultdict
import csv
import json
from pathlib import Path
import struct
import sys
import xml.etree.ElementTree as ET

import matplotlib

matplotlib.use("Agg")
import matplotlib.pyplot as plt
import numpy as np
from matplotlib.ticker import MaxNLocator

NAVY, TEAL, AMBER, RED = "#183852", "#00776f", "#a94b06", "#a52448"
plt.rcParams.update({"svg.fonttype": "none", "text.parse_math": False,
                     "font.size": 10, "text.color": NAVY, "axes.labelcolor": NAVY})


def read(path):
    with path.open(newline="", encoding="utf-8") as stream:
        return list(csv.DictReader(stream, strict=True))


def _canvas(summary, heading, count=2, *, share=True):
    fig, axes = plt.subplots(count, 1, figsize=(10.5, 2.45 * count + 2.1),
                             squeeze=False, sharex=share)
    fig.subplots_adjust(left=.115, right=.97, top=1 - 1.65 / fig.get_figheight(),
                        bottom=.84 / fig.get_figheight(), hspace=.55)
    fig.text(.115, 1 - .42 / fig.get_figheight(), heading, fontsize=16, weight="bold")
    repetitions = "repeat" if summary["repeats"] == 1 else "repeats"
    caption = (f"{summary['title']}  ·  {summary['protocol']}  ·  {summary['repeats']} {repetitions}"
               f"  ·  {summary['intervals']:,} intervals")
    fig.text(.115, 1 - .74 / fig.get_figheight(), caption, color="#526779")
    for axis in axes[:, 0]:
        axis.set_axisbelow(True)
        axis.grid(axis="y", color="#dce4e8")
        axis.tick_params(length=0, pad=6, colors=NAVY)
        axis.spines[["top", "right", "left"]].set_visible(False)
        axis.spines["bottom"].set_color("#bac8d0")
    return fig, axes[:, 0]


def _save(figure, directory, stem, caption, rows):
    try:
        for axis in figure.axes:
            if axis.get_legend_handles_labels()[0]:
                axis.legend(loc="lower left", bbox_to_anchor=(0, 1.015), ncol=4,
                            frameon=False, borderaxespad=0, fontsize=9)
        png = directory / f"{stem}.png"
        svg = directory / f"{stem}.svg"
        figure.savefig(png, dpi=145, facecolor="white", bbox_inches="tight")
        figure.savefig(svg, facecolor="white", bbox_inches="tight")
        with png.open("rb") as stream:
            header = stream.read(24)
            if (header[:8] != b"\x89PNG\r\n\x1a\n"
                    or min(struct.unpack(">II", header[16:])) == 0):
                raise ValueError(f"unreadable PNG {stem}")
        if not ET.parse(svg).getroot().tag.endswith("svg"):
            raise ValueError(f"unreadable SVG {stem}")
        with (directory / f"{stem}.csv").open("x", encoding="utf-8", newline="") as stream:
            writer = csv.DictWriter(stream, fieldnames=list(rows[0]))
            writer.writeheader()
            writer.writerows(rows)
        return {"stem": stem, "caption": caption}
    finally:
        plt.close(figure)


def _series(summary, directory, points):
    loads = np.array([int(item["load"]) for item in points])
    active = np.array([item["status"] == "complete" for item in points])
    if len({item["seriesId"] for item in points}) != 1 or (np.diff(loads) <= 0).any():
        raise ValueError("expected one uniquely ordered series")
    logarithmic = len(loads) > 2 and loads[0] > 0 and loads[-1] >= 8 * loads[0]
    axis_name = summary["axis"] + ("  ·  logarithmic scale" if logarithmic else "")

    def series(field):
        values = np.array([float(row[field]) if ok and row.get(field) else np.nan
                           for row, ok in zip(points, active)])
        if np.isinf(values).any():
            raise ValueError(f"nonfinite {field}")
        return values

    def chart(heading, count=2):
        fig, panels = _canvas(summary, heading, count)
        for panel in panels:
            if logarithmic:
                panel.set_xscale("log", base=2)
            for load in loads[~active]:
                panel.axvline(load, color="#8998a1", linestyle=":")
            if len(loads) <= 12:
                panel.set_xticks(loads, [f"{value:,}" for value in loads])
        panels[-1].set_xlabel(axis_name, labelpad=12)
        return fig, panels

    recording = summary["recording"]
    fig, (rate, time) = chart("Managed CPU turn time" if recording else "Throughput and interval cost")
    field = "MeanTurnUs" if recording else "Fps"
    rate.fill_between(loads, series("min" + field), series("max" + field),
                      color=TEAL, alpha=.16, label="Range of runs")
    rate.plot(loads, series("median" + field), "o-", color=TEAL, label="Whole level")
    if recording:
        rate.set_ylabel("µs per turn")
    else:
        tails = {item["terminalIntervals"] for item in points if item.get("terminalIntervals")}
        label = "Last " + next(iter(tails)) if len(tails) == 1 else "Last up to 60"
        rate.plot(loads, series("medianTerminalFps"), "s--", color=NAVY, label=label + " intervals")
        rate.axhline(60, color=RED, linestyle="--", label="60 FPS")
        rate.set_ylabel("Post-draw FPS")
        time.axhline(1000 / 60, color=RED, linestyle="--", label="16.67 ms")
    time.plot(loads, series("medianP95Ms"), "o-", color=TEAL, label="p95")
    time.plot(loads, series("medianP99Ms"), "s-", color=NAVY, label="p99")
    time.plot(loads, series("worstMs"), "^:", color=AMBER, label="Worst")
    time.set_ylabel("Interval (ms)")
    for panel in (rate, time):
        panel.set_ylim(bottom=0)
    if not active.any():
        rate.text(.5, .5, "No qualified levels", transform=rate.transAxes, ha="center")
    yield _save(fig, directory, "ramp",
                "The band spans individual process results. Dotted verticals mark incomplete loads.", points)
    if not active.any():
        return
    fig, (cost, slope, unit) = chart("How the cost grows", 3)
    cost.plot(loads, series("medianMeanMs"), "o-", color=TEAL, label="Median mean cost")
    cost.set_ylabel("Interval (ms)")
    slope.plot(loads, series("marginalUs"), "s-", color=AMBER, label="Marginal cost")
    slope.axhline(0, color="#8199a9", linewidth=.7)
    slope.set_ylabel("µs / extra unit")
    unit.plot(loads, series("usPerUnit"), "^-", color=NAVY, label="Average cost per unit")
    unit.set_ylabel("µs / unit")
    yield _save(fig, directory, "growth",
                "The slope compares adjacent complete levels. Each paired sweep contributes once.", points)
    if not recording:
        fig, (late, streak) = chart("Deadline misses")
        late.plot(loads, series("latePercent"), "o-", color=RED, label="Share over 16.67 ms")
        streak.plot(loads, series("longestStreak"), "s-", color=AMBER, label="Longest sequence")
        for value, item in zip(loads, points):
            if item.get("late") and len(points) <= 12:
                late.annotate(item["late"] + "/" + item["intervals"], (value, float(item["latePercent"])),
                              xytext=(0, 9), textcoords="offset points", ha="center", fontsize=8)
        late.set_ylabel("Late (%)")
        late.set_ylim(0, max(1, np.nanmax(series("latePercent")) * 1.25))
        streak.set_ylabel("Intervals")
        streak.yaxis.set_major_locator(MaxNLocator(integer=True))
        streak.set_ylim(bottom=0)
        yield _save(fig, directory, "misses",
                    "Counts are producer intervals over budget. Physical refreshes were not measured.", points)


def _steps(summary, directory, levels):
    """Keep actual visit order for recovery and history, including repeated loads."""
    fig, (work, memory, queue) = _canvas(summary, "Work completed and retained resources", 3)
    indices = np.arange(1, len(levels) + 1)

    def series(key):
        return [float(item[key]) if item.get(key) else np.nan for item in levels]

    work.plot(indices, series("load"), "-", color=NAVY, label="Requested")
    work.plot(indices, [int(row["load"]) if row["status"] == "complete" else np.nan for row in levels],
              "o", color=TEAL, label="Verified")
    recovered = [index for index, row in zip(indices, levels) if row["phase"] == "recovery"]
    if recovered:
        work.plot(recovered, [int(levels[idx - 1]["load"]) for idx in recovered],
                  "s", fillstyle="none", markersize=11, color=RED, label="Base recovery")
    work.set_ylabel("Units")
    memory.plot(indices, np.array(series("residentBytes")) / 2**20, "o-", color=TEAL,
                label="Resident at level end")
    if summary["recording"]:
        memory.plot(indices, np.array(series("traceBytes")) / 2**20, "s--", color=NAVY,
                    label="Retained traces")
    memory.set_ylabel("MiB")
    queue.plot(indices, series("pending"), "o-", color=AMBER, label="Pending")
    queue.plot(indices, series("peakPending"), "^--", color=RED, label="Peak pending")
    queue.set_ylabel("Submissions")
    queue.set_xlabel("Planned step in execution order", labelpad=10)
    queue.xaxis.set_major_locator(MaxNLocator(integer=True))
    for panel in (work, memory, queue):
        panel.set_ylim(bottom=0, top=panel.get_ylim()[1] * 1.08)
        for line in panel.lines:
            line.set_clip_on(False)
        for index in indices[1:]:
            if levels[index - 1]["processId"] != levels[index - 2]["processId"]:
                panel.axvline(index - .5, linewidth=.5, color="#a9b5b9", linestyle=":")
    return _save(fig, directory, "capacity",
                 "Steps retain execution order. Vertical lines separate independent processes.", levels)


def _timeline(run, directory, summary, levels):
    worst = max((item for item in levels if item["status"] == "complete"),
                key=lambda item: float(item["worstMs"]))
    source = run / worst["processId"] / "result" / "levels" / worst["levelIndex"]
    chunks = int(worst["chunks"])
    width_ns = max(1, int(worst["elapsedNs"]) // 1150)
    buckets = {}
    previous = None
    for part in range(chunks or 1):
        path = source / (f"stamps-{part}.csv" if chunks else "stamps.csv")
        with path.open(encoding="ascii", newline="") as stream:
            for stamp in csv.DictReader(stream):
                time = int(stamp["timeNs"])
                if previous is None:
                    start = time
                elif time > previous:
                    elapsed, gap = time - start, time - previous
                    key = elapsed // width_ns
                    sample = (gap, elapsed, int(stamp["actionIndex"]))
                    low, high = buckets.get(key, (sample, sample))
                    buckets[key] = (min(low, sample), high if high[0] >= gap else sample)
                previous = time
    samples = sorted({item for pair in buckets.values() for item in pair}, key=lambda item: item[1])
    rows = [{"processId": worst["processId"], "levelIndex": worst["levelIndex"],
             "load": worst["load"], "actionIndex": action, "elapsedNs": elapsed, "gapNs": gap}
            for gap, elapsed, action in samples]
    action = int(worst["worstInterval"])
    fig, (panel,) = _canvas(summary, f"Worst interval  ·  load {worst['load']}  ·  action {action}", 1)
    panel.plot([row["elapsedNs"] / 1e6 for row in rows], [row["gapNs"] / 1e6 for row in rows],
               ".-", color=TEAL, linewidth=.8, markersize=3, label="Measured intervals")
    highlighted = next(row for row in rows if row["actionIndex"] == action)
    panel.scatter(highlighted["elapsedNs"] / 1e6, highlighted["gapNs"] / 1e6,
                  color=RED, marker="D", label="Worst event", zorder=5)
    if not summary["recording"]:
        panel.axhline(1000 / 60, color=RED, linestyle="--", label="16.67 ms")
    panel.set_xlabel("Elapsed since starting observation (ms)", labelpad=10)
    panel.set_ylabel("Interval (ms)")
    panel.set_ylim(bottom=0)
    return _save(fig, directory, "timeline",
                 f"{worst['processId']} step {worst['levelIndex']} · {worst['intervals']} intervals. "
                 "The graph retains each time bucket’s extrema. Full samples are linked below.", rows)


def _contributors(path, summary, directory):
    rows = read(path)
    cpu = [row for row in rows if row["scope"] == "frame" and row["role"] != "gpu"]
    if not cpu:
        return
    totals = defaultdict(float)
    for row in cpu:
        totals[row["track"]] += float(row["nsPerFrame"])
    track = max(totals, key=totals.get)
    selected = [row for row in cpu if row["track"] == track]
    gpu = [row for row in rows if row["scope"] == "frame" and row["role"] == "gpu"]
    loads = sorted({int(row["load"]) for row in selected})
    fig, panels = _canvas(summary, f"Exclusive time  ·  CPU track {track}", 3 if gpu else 2)
    work, wait = panels[:2]
    positions = np.arange(len(loads))
    baseline = np.zeros(len(loads))
    for role, color in zip(("work", "dev", "gap", "wait"), (TEAL, NAVY, AMBER, RED)):
        values = np.array([sum(float(row["nsPerFrame"]) / 1e6 for row in selected
                               if int(row["load"]) == value and row["role"] == role)
                           for value in loads])
        if role == "wait":
            wait.bar(positions, values, color=color, label="Wait")
        else:
            work.bar(positions, values, bottom=baseline, color=color, label=role.capitalize())
            baseline += values
    if gpu:
        gpu_totals = defaultdict(float)
        for item in gpu:
            gpu_totals[int(item["load"])] += float(item["nsPerFrame"]) / 1e6
        panels[-1].bar(positions, [gpu_totals.get(load, np.nan) for load in loads],
                       color=NAVY, label="GPU queue")
    panels[-1].set_xticks(positions, [str(value) for value in loads])
    panels[-1].set_xlabel(summary["axis"], labelpad=10)
    for panel in panels:
        panel.set_ylabel("Mean ms / frame")
    yield _save(fig, directory, "attribution",
                "Only exclusive times from one CPU track are stacked. Wait and GPU activity are separate.",
                selected + gpu)
    if len(loads) < 2:
        return
    def zones(load):
        return {(row["zone"], row["zoneId"]): row for row in selected if int(row["load"]) == load}

    left, right = zones(loads[0]), zones(loads[-1])
    changes = []
    for key in sorted(left.keys() & right.keys()):
        before, after = left[key], right[key]
        delta = (float(after["nsPerFrame"]) - float(before["nsPerFrame"])) / 1e6
        changes.append({"zone": key[0], "zoneId": key[1], "deltaMsPerFrame": delta,
                        "lowCallsPerFrame": before["callsPerFrame"], "highCallsPerFrame": after["callsPerFrame"],
                        "lowNsPerCall": before["nsPerCall"], "highNsPerCall": after["nsPerCall"],
                        "marginalUs": 1000 * delta / (loads[-1] - loads[0])})
    if changes:
        changes.sort(key=lambda row: abs(row["deltaMsPerFrame"]), reverse=True)
        top = changes[:10][::-1]
        fig, (axis,) = _canvas(summary, f"Largest CPU changes  ·  {loads[0]} to {loads[-1]}", 1)
        fig.set_size_inches(12, 6)
        axis.barh([item["zone"] for item in top], [item["deltaMsPerFrame"] for item in top],
                  color=[RED if item["deltaMsPerFrame"] > 0 else TEAL for item in top])
        axis.axvline(0, color=NAVY, linewidth=.8)
        axis.set_xlabel("Change in mean exclusive time (ms / frame)")
        yield _save(fig, directory, "zones",
                    "Changes compare the same frame-scope zones on one track. The CSV includes call rates and cost per call.",
                    changes)


def render(run, output, summary):
    directory = output / "figures"
    directory.mkdir()
    points, levels = read(output / "points.csv"), read(output / "levels.csv")
    primary = "ascending" if any(p["phase"] == "ascending" for p in points) else "isolated"
    if not summary["capacity"]:
        yield from _series(summary, directory, [p for p in points if p["phase"] == primary
                        and (summary["protocol"] != "pressure" or p["seriesId"].endswith("/1"))])
    if any(item["status"] == "complete" for item in levels):
        yield _steps(summary, directory, levels)
        if not summary["capacity"]:
            yield _timeline(run, directory, summary, levels)
    if summary.get("replay") and (run / "contributors.csv").exists():
        yield from _contributors(run / "contributors.csv", summary, directory)


if __name__ == "__main__":
    generated = list(render(Path(sys.argv[1]), Path(sys.argv[2]), json.load(sys.stdin)))
    print(json.dumps({"schemaVersion": 1, "figures": generated}))
