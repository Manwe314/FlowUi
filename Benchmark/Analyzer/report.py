"""Rebuild one offline report from the campaign and its sealed evidence alone."""

from contextlib import redirect_stdout
import csv
from io import StringIO
import os
from pathlib import Path
import re
import subprocess
import sys
import xml.etree.ElementTree as ET

from flowbench.catalog import ROOT, canonical, decode, file_hash, require, sha256
from flowbench.execute import hashes
from flowbench.plan import level_table
from .index import index_html
from .limits import limits
from .metrics import POINT_HEADER, aggregate, summarize_stamps
from .validate import observations, validate_process

ANALYSIS_VERSION = "v1"
BAD_DATA = (KeyError, TypeError, ValueError, OSError, IndexError, OverflowError, csv.Error)
DEVICE = ("device", "mode", "driverVersion", "vendorId", "deviceId", "frameSlots",
          "width", "height")


def _verified(directory, launch, digest, plan):
    outcome = decode((directory / "outcome.json").read_bytes())
    require(outcome["status"] in ("complete", "safety_stop") and outcome["exitCode"] == 0,
            f"supervisor {outcome['status']} (exit {outcome['exitCode']})")
    require((directory / "levels.tsv").read_bytes() == level_table(launch["levels"]),
            "level table changed")
    if "sha256" in outcome or "machine" in plan["environment"]:
        launched = decode((directory / "launch.json").read_bytes())
        require(launched["processId"] == launch["directory"] and launched["levels"] == launch["levels"]
                and launched["planHash"] == outcome["planHash"] == digest,
                "launch identity mismatch")
        require("result/result.json" in outcome["sha256"]
                and outcome["sha256"] == hashes(directory), "invalid result checksums")
    with redirect_stdout(StringIO()):
        result = validate_process(directory / "result", launch["levels"], digest, plan)
    case = plan["case"]
    require(result["status"] == outcome["status"] and result["case"] == case["id"]
            and result["seed"] == case["seed"] and result["revision"] == case["revision"],
            "process and campaign identity disagree")


def _reduce(run, process, plan, digest):
    directory = run / process["directory"]
    rows = [{"processId": process["directory"], "load": level["load"],
             "levelIndex": level["levelIndex"], "phase": level["phase"],
             "levelHash": level["levelHash"], "windowAlias": "main",
             "predecessor": process["levels"][index - 1]["load"] if index else None}
            for index, level in enumerate(process["levels"])]
    require(rows and all(row["levelIndex"] == i for i, row in enumerate(rows)),
            "missing or repeated level index")
    try:
        _verified(directory, process, digest, plan)
        base = None
        for row in rows:
            step = directory / "result" / "levels" / str(row["levelIndex"])
            level = decode((step / "level.json").read_bytes())
            row.update(status=level["status"], reason=level["reason"])
            if row["status"] != "complete":
                continue
            row.update({name: value for name, value in level.items()
                        if name not in ("planHash", "schemaVersion") and not isinstance(value, (dict, list))})
            row.update(summarize_stamps(observations(step, level["chunks"]),
                                        intervals=level["intervals"], load=level["load"],
                                        recording=level["metric"] == "managed_turn"
                                        or plan["case"]["id"] == "image.capacity"))
            if plan["case"]["id"] == "image.capacity":
                row.pop("meanTurnUs")
            if base is None or (plan["protocol"] == "pressure" and row["phase"] == "ascending"
                                and row["load"] == base["load"]):
                base = row
            if row["phase"] == "recovery":
                for field in ("meanMs", "pending", "residentBytes"):
                    if row[field] is not None and base[field] is not None:
                        row["delta" + field[0].upper() + field[1:]] = row[field] - base[field]
    except BAD_DATA as error:
        # Even earlier complete receipts in a non-retired process remain diagnostic only.
        reason = str(error).replace(str(run) + os.sep, "")
        state = "missing_evidence" if isinstance(error, FileNotFoundError) else "invalid_work"
        outcome_path = directory / "outcome.json"
        if outcome_path.is_file():
            try:
                status = decode(outcome_path.read_bytes())["status"]
                if status not in ("complete", "safety_stop", "not_run"):
                    state = status
            except BAD_DATA:
                pass
        for row in rows:
            failure = {key: row[key] for key in ("processId", "levelIndex", "load", "phase",
                                                  "levelHash", "windowAlias", "predecessor")}
            row.clear()
            row.update(failure, status=state, reason=reason)
    return rows


def collect(run: Path) -> dict:
    """Revalidate all planned processes. Invalid or absent repeats stay in the denominator."""
    run = Path(run).resolve()
    raw = (run / "plan.json").read_bytes()
    plan, digest = decode(raw), sha256(raw)
    expected = [process["directory"] for process in plan["processes"]]
    require(expected and len(expected) == len(set(expected))
            and all(re.fullmatch(r"processes/[0-9]+", path) for path in expected),
            "invalid or duplicate process directory")
    folder = run / "processes"
    if folder.is_dir():
        require({f"processes/{p.name}" for p in folder.iterdir() if p.is_dir()} <= set(expected),
                "unexpected process")
    levels = [row for process in plan["processes"] for row in _reduce(run, process, plan, digest)]
    require(len(levels) == plan["estimate"]["levels"] and len(expected) == plan["estimate"]["processes"],
            "campaign count mismatch")
    identity = DEVICE[:-2] if plan["case"]["id"] == "gpu.pixels" else DEVICE
    devices = {tuple(row[key] for key in identity) for row in levels if row["status"] == "complete"}
    require(len(devices) <= 1, "renderer, surface or adapter changed during campaign")
    mode = next(iter(devices))[1] if devices else "unavailable"
    for row in levels:
        row["seriesId"] = "/".join([plan["familyHash"], plan["profile"], plan["settings"]["host"],
                                   mode, plan["protocol"], row["phase"], row["windowAlias"]])
        if plan["protocol"] == "pressure":
            row["staircase"] = 1 + row["levelIndex"] // (len(plan["fixtures"]) + 1)
            row["seriesId"] += "/" + str(row["staircase"])
    points = aggregate(levels, plan["policy"]["repeats"])
    phase = "ascending" if any(p["phase"] == "ascending" for p in points) else "isolated"
    primary = [point for point in points if point["phase"] == phase]
    if plan["protocol"] == "pressure":
        primary = [point for point in primary if point["seriesId"].endswith("/1")]
    eligible = (plan["profile"] == "native-immediate" and mode == "immediate"
                and plan["case"]["id"] != "image.capacity"
                and plan["protocol"] in ("survey", "confirm", "history"))
    findings = limits(primary, eligible=eligible)
    return {"plan": plan, "planHash": digest, "levels": levels, "points": points,
            "limits": findings, "primary": primary, "eligible": eligible}


def _table(path, rows, header=()):
    keys = list(header) + sorted({key for row in rows for key in row} - set(header))
    with path.open("x", encoding="utf-8", newline="") as stream:
        writer = csv.DictWriter(stream, fieldnames=keys)
        writer.writeheader()
        writer.writerows(rows)


def _verdict(data, enforce):
    # The primary ascent locates the limit. A whole-run budget must also
    # cover late recoveries, later staircases and different visit orders.
    points, levels = data["points"], data["levels"]
    missing = any(row["status"] in ("unavailable", "missing_evidence", "not_run") for row in levels)
    failed = any(row["status"] not in ("complete", "not_run", "missing_evidence", "unavailable")
                 for row in levels)
    complete = bool(points) and all(point["status"] == "complete" for point in points)
    verdict = {"execution": "failed" if failed else "missing" if missing else "complete",
               "correctness": "failed" if failed else "unknown" if missing else "pass",
               "evidence": "complete" if complete and not (missing or failed) else "partial",
               "throughput": "unavailable", "noLate": "unavailable", "display": "unavailable",
               "relativePerformance": "unavailable", "enforced": enforce}
    if complete and data["eligible"]:
        verdict["throughput"] = "pass" if all(p["throughput"] == "above" for p in points) else "fail"
    if complete and points and all(p["noLate"] != "unknown" for p in points):
        verdict["noLate"] = "pass" if all(p["noLate"] == "pass" for p in points) else "fail"
    code = 4 if failed else 3 if missing else 0
    if enforce and not code:
        absolute = {verdict["throughput"], verdict["noLate"]}
        code = 3 if "unavailable" in absolute else 5 if "fail" in absolute else 0
    return code, verdict


def _junit(path, summary, levels):
    case = summary.get("title", "campaign")
    suite = ET.Element("testsuite", name=case)
    for row in levels:
        name = f"{row['processId']} / {row['levelIndex']} / {row['phase']} / {row['load']}"
        test = ET.SubElement(suite, "testcase", name=name, classname=case)
        if row["status"] != "complete":
            tag = "skipped" if row["status"] == "not_run" else "failure"
            ET.SubElement(test, tag, message=str(row["reason"] or row["status"]))
    check = ET.SubElement(suite, "testcase", name="Campaign verdict", classname=case)
    if summary["exitCode"]:
        ET.SubElement(check, "failure", message=summary.get("error", str(summary["verdict"])))
    suite.set("tests", str(len(suite)))
    for tag in ("failure", "skipped"):
        suite.set("failures" if tag == "failure" else tag, str(len(suite.findall("*/" + tag))))
    ET.ElementTree(suite).write(path, encoding="utf-8", xml_declaration=True)


def _plot(run, output, summary):
    environment = dict(os.environ, MPLCONFIGDIR=str(output / ".matplotlib"),
                       MPLBACKEND="Agg", PYTHONDONTWRITEBYTECODE="1")
    child = subprocess.run([sys.executable, "-B", ROOT / "Analyzer/plots.py", run, output],
                           input=canonical(summary), env=environment, capture_output=True,
                           timeout=240, check=False)
    if child.returncode:
        (output / "plot-errors.log").write_bytes(child.stderr)
        raise ValueError("Plotting failed. See plot-errors.log and install Benchmark/requirements.txt")
    return decode(child.stdout)["figures"]


def _new_output(run):
    root = run / "analysis"
    root.mkdir(exist_ok=True)
    revision = 1
    while True:
        target = root / (ANALYSIS_VERSION if revision == 1 else f"{ANALYSIS_VERSION}-{revision}")
        try:
            target.mkdir()
            return target
        except FileExistsError:
            revision += 1


def report(run: Path, *, enforce=False, plots=True) -> int:
    """Publish a versioned offline HTML report. Return command status separately from timing."""
    run = Path(run).resolve(strict=True)
    output = _new_output(run)
    summary = {"schemaVersion": 1, "runId": run.name, "version": ANALYSIS_VERSION,
               "exitCode": 4, "verdict": {}, "figures": [],
               "analyzerHash": sha256(canonical({item.name: file_hash(item)
                                                for item in Path(__file__).parent.glob("*.py")}))}
    data = {"levels": [], "points": [], "primary": []}
    try:
        data = collect(run)
        plan = data["plan"]
        case = plan["case"]
        code, verdict = _verdict(data, enforce)
        valid = [row for row in data["levels"] if row["status"] == "complete"]
        variant = " · " + plan["variant"] if plan.get("variant") else ""
        summary.update(title=f"{case['id']}@{case['revision']}{variant} · {plan['profile']}",
                       capacity=case["id"] == "image.capacity",
                       axis=case["axis"]["unit"], profile=plan["profile"], protocol=plan["protocol"],
                       repeats=plan["policy"]["repeats"], recording=plan["settings"]["host"] == "recording",
                       planned=len(data["levels"]), measured=len(valid), verdict=verdict,
                       planHash=data["planHash"], limits=data["limits"], exitCode=code,
                       intervals=sum(item["intervals"] for item in valid))
        if valid:
            identity = DEVICE[:-2] if case["id"] == "gpu.pixels" else DEVICE
            summary.update({key: valid[0][key] for key in identity})
        _table(output / "levels.csv", data["levels"],
               ("processId", "levelIndex", "phase", "load", "status", "reason"))
        _table(output / "points.csv", data["points"], POINT_HEADER)
        _table(output / "ramp.csv", [{key: row.get(key) for key in POINT_HEADER}
                                     for row in data["primary"]], POINT_HEADER)
        (output / "limits.json").write_bytes(canonical(data["limits"]))
        if "diagnosis" in plan:
            from Diagnostics.agentic import verify_replay
            verify_replay(run, plan, data["planHash"])
            summary["replay"] = plan["diagnosis"]["mode"]
        if plots:
            summary["figures"] = _plot(run, output, summary)
    except (*BAD_DATA, subprocess.SubprocessError) as error:
        summary.update(exitCode=4, error=str(error).replace(str(run) + os.sep, ""))
        print(summary["error"], file=sys.stderr)
    _junit(output / "junit.xml", summary, data["levels"])
    (output / "summary.json").write_bytes(canonical(summary))
    (output / "index.html").write_text(index_html(run, summary, data), encoding="utf-8")
    if data["levels"]:
        last = data["levels"][-1]
        detail = f"{last['status']} {last['reason']}"
        if last["status"] == "complete":
            detail = ("verified capacity operation" if summary["capacity"] else
                      f"{last['meanTurnUs']:.2f} µs/turn" if "meanTurnUs" in last else
                      f"{last['fps']:.2f} post-draw FPS · last {last['terminalIntervals']} "
                      f"intervals at {last['terminalFps']:.2f} FPS · {last['late']} late")
        print(f"Final level {last['load']} · {detail}")
        print(f"Limit {data['limits']['status']} · {summary['measured']}/{summary['planned']} levels")
    print(f"Offline report  {output / 'index.html'}")
    return summary["exitCode"]
