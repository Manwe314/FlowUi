"""Reconcile CTest and case evidence without trusting either in isolation."""
from collections import Counter
import hashlib
import json
from pathlib import Path
import re
from xml.etree import ElementTree
from zipfile import ZipFile, ZIP_DEFLATED

SCHEMA = 1
JOURNEY_STEPS = {"smoke": 5, "reorder": 9, "popup.dismiss": 3, "popup.activate": 2,
                 "save-retry": 11, "restore": 8, "installed": 7}


def write_json(path, data):
    temporary = path.with_suffix(".tmp")
    temporary.write_text(json.dumps(data, sort_keys=True, indent=2) + "\n", encoding="utf-8")
    temporary.replace(path)


def inventory(expected, discovery, selected):
    counts = Counter(case["name"] for case in discovery)
    invalid = [case["name"] for case in discovery if not case.get("command") or
               any(item["name"] == "DISABLED" and item["value"] for item in case.get("properties", []))]
    problems = {
        "missing": sorted(expected.keys() - counts.keys()),
        "unclassified": sorted(counts.keys() - expected.keys()),
        "duplicate": sorted(name for name, count in counts.items() if count != 1),
        "disabled or unbuilt": invalid,
        "unknown selection": sorted(selected - expected.keys()),
    }
    if not selected or any(problems.values()):
        raise ValueError(f"Invalid selection ({len(selected)} cases): {problems}")


def adjudicate(name, expected, rows, requires_checks=False):
    result = {"case": name, "status": "inconclusive", "reason": "", "checkpoints": [],
              "elapsed": 0.0, "events": [], "checks": 0, "entered": 0, "completed": 0}
    if len(rows) != 1:
        result["reason"] = f"expected one JUnit record, received {len(rows)}"
        return result
    row = rows[0]
    output = row.findtext("system-out", "") + "\n" + row.findtext("system-err", "")
    result["elapsed"] = float(row.get("time", "0"))
    for line in output.splitlines():
        if line.startswith("[event] "):
            result["events"].append(line[8:])
        if line.startswith(("[checkpoint] ", "-- [checkpoint] ")):
            result["checkpoints"].append(line.split("[checkpoint] ", 1)[1].strip())
    counts = re.findall(r"^\[checks\] (\d+) failed=(\d+)\r?$", output, re.MULTILINE)
    result["checks"] = sum(int(total) for total, _ in counts)
    steps = JOURNEY_STEPS.get(name.removeprefix("flowui.app.editor."))
    progress = [(match[1], int(match[2])) for event in result["events"]
                if (match := re.match(r"^(step|verified)=(\d+) ", event))]
    for kind, step in progress:
        result["entered" if kind == "step" else "completed"] = step
    missing = sorted(set(expected) - set(result["checkpoints"]))
    failure = next((line for line in output.splitlines() if line.startswith("[failure] ")), "")
    if (failure or row.find("failure") is not None or row.find("error") is not None
            or any(int(failed) for _, failed in counts)):
        result.update(status="fail", reason=failure or output.strip()[-1500:] or "process failed")
    elif row.find("skipped") is not None or row.get("status") != "run":
        result["reason"] = "required case skipped or unfinished"
    elif missing:
        result["reason"] = "missing checkpoints " + ", ".join(missing)
    elif steps and progress != [(kind, step) for step in range(1, steps + 1) for kind in ("step", "verified")]:
        result["reason"] = "missing or out-of-order editor step"
    elif requires_checks and len(counts) != 1:
        result["reason"] = f"expected one terminal check count, received {len(counts)}"
    elif counts and not result["checks"]:
        result["reason"] = "empty check set"
    else:
        result["status"] = "pass"
    return result


def artifacts(directory, name):
    if name == "flowui.runtime.browser":
        paths = ["browser/initial.png", "browser/resized.png"]
        signature = b"\x89PNG\r\n\x1a\n"
    elif name == "flowui.agentic.verification_live":
        reports = list(directory.glob("live/run_*/visual-report.json"))
        if len(reports) != 1:
            raise ValueError("Missing or duplicate live visual report")
        parent = reports[0].parent
        paths = [str((parent / image).relative_to(directory))
                 for image in ("records-visual.ppm", "developer-visual.ppm")]
        signature = b"P6"
        report = json.loads(reports[0].read_text())
        if int(report["evidence"]["image_count"]) != len(paths):
            raise ValueError("Image count disagrees with live evidence")
    else:
        return {}
    hashes = {}
    for path in paths:
        image = directory / path
        if image.is_symlink() or not image.is_file() or image.stat().st_size < 32:
            raise ValueError("Missing or truncated image " + path)
        data = image.read_bytes()
        if not data.startswith(signature):
            raise ValueError("Invalid image " + path)
        hashes[path] = hashlib.sha256(data).hexdigest()
    return hashes


def reconcile(directory, plan, returncode):
    rows = {}
    errors = []
    try:
        tree = ElementTree.parse(directory / "tests.xml")
        for row in tree.findall(".//testcase"):
            rows.setdefault(row.get("name", ""), []).append(row)
    except (OSError, ElementTree.ParseError) as error:
        errors.append(f"lost JUnit evidence: {error}")
    if returncode:
        errors.append(f"CTest exited {returncode}")
    unexpected = rows.keys() - plan["selected"].keys()
    if unexpected:
        errors.append(f"unexpected executions: {sorted(unexpected)}")
    results = []
    for name, expected in plan["selected"].items():
        metadata = plan["metadata"][name]
        case = adjudicate(name, expected, rows.get(name, []), metadata.get("requiresChecks", False))
        if case["status"] == "pass":
            try:
                case["artifacts"] = artifacts(directory, name)
            except (ValueError, KeyError, OSError, TypeError) as error:
                case.update(status="inconclusive", reason=str(error))
        destination = directory / "cases" / name
        destination.mkdir(parents=True, exist_ok=False)
        events = case.pop("events")
        with (destination / "events.jsonl").open("w", encoding="utf-8") as history:
            for index, event in enumerate(events, 1):
                history.write(json.dumps({"sequence": index, "event": event}) + "\n")
        case.update(schema=SCHEMA, run=plan["run"], profile=plan["profile"],
                    identity=plan["identity"], metadata=metadata,
                    eventsHash=hashlib.sha256((destination / "events.jsonl").read_bytes()).hexdigest(),
                    recent=events[-12:], eventCount=len(events))
        write_json(destination / "result.json", case)
        if case["status"] != "pass":
            with ZipFile(destination / "replay.zip", "w", ZIP_DEFLATED) as bundle:
                for file in ("result.json", "events.jsonl"):
                    bundle.write(destination / file, file)
            errors.append(name + ": " + case["reason"])
        results.append({key: case[key] for key in ("case", "status", "reason", "elapsed", "checks",
                                                  "entered", "completed")})
        if case["status"] != "pass":
            results[-1]["bundle"] = f"cases/{name}/replay.zip"
    if not results:
        errors.append("no selected tests")
    summary = {"schema": SCHEMA, "profile": plan["profile"], "run": plan["run"],
               "partial": plan["partial"], "errors": errors, "results": results}
    write_json(directory / "summary.json", summary)
    with (directory / "summary.md").open("w", encoding="utf-8") as report:
        report.write(f"# {plan['profile']} ({'focused' if plan['partial'] else 'full'})\n\n")
        report.write("| Case | Outcome | Seconds | Evidence |\n|---|---|---:|---|\n")
        for case in results:
            name = case["case"]
            links = f"[record](cases/{name}/result.json)"
            if "bundle" in case:
                links += f" · [replay]({case['bundle']})"
            report.write(f"| {name} | {case['status']} | {case['elapsed']:.3f} | {links} |\n")
        if errors:
            report.write("\n## Problems\n\n" + "\n".join(errors) + "\n")
    return summary


def read_bundle(path):
    """Treat the archive only as data. Never extract paths or invoke a stored command."""
    with ZipFile(path) as archive:
        if sorted(archive.namelist()) != ["events.jsonl", "result.json"] or any(
                entry.file_size > 16 * 1024 * 1024 for entry in archive.infolist()):
            raise ValueError("Invalid replay files or size")
        result = json.loads(archive.read("result.json"))
        history = archive.read("events.jsonl")
        events = [json.loads(line) for line in history.splitlines()]
    if (result["schema"] != SCHEMA or result["eventCount"] != len(events)
            or result["status"] not in ("fail", "inconclusive")
            or result["eventsHash"] != hashlib.sha256(history).hexdigest()
            or any(row["sequence"] != index or not isinstance(row["event"], str)
                   for index, row in enumerate(events, 1))):
        raise ValueError("Incompatible or truncated replay")
    result.pop("trace", None)
    traces = [row["event"][15:] for row in events if row["event"].startswith("original-trace ")]
    if traces:
        if (result["case"] != "flowui.app.editor.generated" or len(traces) != 1 or
                not re.fullmatch(r"[01]/\d{1,2}/\d{1,10}(?: [01]/\d{1,2}/\d{1,10}){0,63}", traces[0])):
            raise ValueError("Invalid generated replay trace")
        result["trace"] = traces[0]
    return result
