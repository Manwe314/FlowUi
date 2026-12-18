"""Bounded standalone replays of selected benchmark levels through FlowUi's Agentic CLI."""

import csv
import json
import os
from pathlib import Path
import shutil
import subprocess
import tempfile
import time
import uuid

from flowbench.catalog import Catalog, canonical, decode, file_hash, probe, require
from flowbench.execute import execute
from flowbench.plan import level_table, make_plan, write_plan


def _write(path: Path, payload: dict):
    target = path.with_suffix(".tmp")
    target.write_bytes(canonical(payload) + b"\n")
    target.replace(path)


def _command(cli, workspace, store, run_id, operation, values, deadline):
    remaining = deadline - time.monotonic()
    if remaining <= 0:
        raise TimeoutError("Agentic deadline reached")
    args = [str(cli), *operation.split("."), "--store", str(store), "--instance", run_id,
            "--arguments-json", canonical(values).decode(), "--json"]
    completed = subprocess.run(args, cwd=workspace, env=dict(os.environ, TMPDIR="."),
                               capture_output=True, timeout=min(remaining, 15))
    if not completed.stdout:
        raise ValueError(f"{operation} exited {completed.returncode} with no envelope")
    envelope = json.loads(completed.stdout)
    require(completed.returncode == 0 and envelope.get("exit_code") == 0
            and isinstance(envelope.get("result"), dict),
            f"{operation} failed with status {completed.returncode} ({envelope.get('error')})")
    return envelope["result"]


def _request(case, mode, window, level, ticks, run_id):
    profile = {"performance": "performance_diagnose", "verify": "performance_verify",
               "memory": "memory_diagnose", "visual": "visual_inspect"}[mode]
    sections = dict.fromkeys(("performance", "memory", "visual", "runtime_diagnostics"), "omit")
    sections["performance" if mode == "verify" else mode] = "required"
    request = {"profile": profile, "mode": "windowed", "scenario_id": case["id"],
               "scenario_revision": str(case["revision"]), "scenario_digest": level["levelHash"],
               "seed": str(case["seed"]), "window_ids": [str(window)], "sections": sections,
               "warmup_ticks": str(level["warmupFrames"]), "measurement_ticks": str(ticks),
               "duration_ns": str((ticks // 5 + 2) * 1_000_000_000),
               "maximum_expected_tick_cadence": 4096, "idempotency_key": run_id}
    if mode == "visual":
        request.update(visual_sources={"window": True, "viewports": False},
                       limits={"maximum_images": str(ticks)})
    return request


def _collect(process, cli, workspace, target, run_id, mode, case, level, ticks, deadline):
    store = workspace / ".flowui/agentic/v1"
    while process.poll() is None and time.monotonic() < deadline:
        descriptors = list((store / "runtime/instances").glob("*.json"))
        if descriptors and (workspace / "window.txt").is_file():
            descriptor = json.loads(descriptors[0].read_bytes())
            require(len(descriptors) == 1 and descriptor["run_id"] == run_id
                    and int(descriptor["pid"]) == process.pid, "Agentic identity mismatch")
            break
        time.sleep(0.02)
    else:
        raise ValueError(f"profile runner unavailable, see {target / 'runner.log'}")

    def command(operation, values):
        return _command(cli, workspace, store, run_id, operation, values, deadline)

    window = int((workspace / "window.txt").read_text())
    request = _request(case, mode, window, level, ticks, run_id)
    _write(target / "admission.json", request)
    planned = command("capture.plan", request)
    require(planned["feasible"] and not planned["rejected_reasons"],
            f"Agentic rejected capture ({planned['rejected_reasons']})")
    admitted = command("scenario.run", request)
    while process.poll() is None and time.monotonic() < deadline:
        status = command("job.status", {"job_id": admitted["job_id"]})
        require(status["job_id"] == admitted["job_id"], "job identity changed")
        if status["phase"] == "sealed":
            break
        require(status["phase"] not in ("failed", "canceled", "partial"),
                f"Agentic job {status['phase']} ({status.get('reason')})")
        time.sleep(0.1)
    else:
        raise ValueError("Agentic replay did not seal before deadline")
    path = Path(status["manifest_path"]).resolve(strict=True)
    require(path.is_relative_to(store.resolve()) and int(status["measured_ticks"]) == ticks,
            "unexpected evidence root or tick count")
    manifest = json.loads(path.read_bytes())
    require(manifest["capture_id"] == status["capture_id"] and manifest["run_id"] == run_id,
            "job/capture mismatch")
    (workspace / "retire").touch(exist_ok=False)
    require(process.wait(timeout=10) == 0, "failed replay retirement")
    # Retain only inventoried files. Live descriptors and authentication material stay private.
    evidence = target / "evidence"
    evidence.mkdir()
    for entry in manifest["artifacts"]:
        relative = Path(entry["path"])
        payload = path.parent / relative
        require(not relative.is_absolute() and ".." not in relative.parts
                and payload.resolve(strict=True).is_relative_to(path.parent)
                and not payload.is_symlink() and payload.is_file(), "unsafe artifact path")
        (evidence / relative).parent.mkdir(exist_ok=True, parents=True)
        shutil.copyfile(payload, evidence / relative)
    shutil.copyfile(workspace / "actions.csv", target / "actions.csv")
    shutil.copyfile(path, evidence / "manifest.json")
    return {"instance": run_id, "capture": status["capture_id"], "ticks": ticks,
            "load": level["load"], "levelHash": level["levelHash"], "window": window,
            "manifestHash": file_hash(evidence / "manifest.json"),
            "actionsHash": file_hash(target / "actions.csv")}


def capture(runner: Path, target: Path, plan: dict, level: dict, mode: str):
    """Own one endpoint and one immutable capture. Never reuse an earlier live service."""
    target.mkdir(mode=0o700, parents=True)
    facts = plan["build"]["facts"]
    cli = Path((runner.parents[1] / "agent-Release.txt").read_text().strip()).resolve(strict=True)
    require(file_hash(runner) == facts["binaryHash"], "profile runner changed")
    ticks = min(level["intervals"], 4 if mode == "visual" else 4095)
    require(0 < ticks <= 4095 and shutil.disk_usage(target).free >= 512 * 1024**2,
            "insufficient space or invalid capture budget")
    case, run_id = plan["case"], "bench-" + uuid.uuid4().hex
    environment = dict(os.environ, TMPDIR=".", FLOWUI_BENCH_DIAGNOSIS=mode,
                       FLOWUI_BENCH_INSTANCE=run_id, FLOWUI_BENCH_SOURCE=facts["sourceRevision"] or "dirty",
                       FLOWUI_BENCH_FLAGS=facts["commandsHash"], FLOWUI_BENCH_FIXTURE=level["levelHash"],
                       FLOWUI_BENCH_COMPILER=facts["compiler"] + " " + facts["compilerVersion"])
    with tempfile.TemporaryDirectory(dir=target, prefix=".live-") as private:
        workspace = Path(private).resolve()
        (workspace / "level.tsv").write_bytes(level_table([
            {**level, "levelIndex": 0, "phase": "isolated", "intervals": ticks}]))
        command = [str(runner), "--case", case["id"], "--revision", str(case["revision"]),
                   "--seed", str(case["seed"]), "--levels-file", "level.tsv", "--output", "result",
                   "--profile", plan["profile"], "--plan-hash", level["levelHash"]]
        if plan.get("variant"):
            command.extend(["--variant", plan["variant"]])
        deadline = time.monotonic() + level["deadlineNs"] / 1e9
        with (target / "runner.log").open("xb") as log:
            process = subprocess.Popen(command, cwd=workspace, env=environment,
                                       stdout=log, stderr=subprocess.STDOUT)
            try:
                return _collect(process, cli, workspace, target, run_id, mode, case, level, ticks, deadline)
            finally:
                if process.poll() is None:
                    process.terminate()
                    try:
                        process.wait(timeout=3)
                    except subprocess.TimeoutExpired:
                        process.kill()
                        process.wait()


def _deltas(rows):
    """Factor increases per matching zone into volume and per-call costs."""
    if len({item["load"] for item in rows}) < 2:
        return []
    low = min(item["load"] for item in rows)
    high = max(item["load"] for item in rows)

    def series(load):
        return {(row["track"], row["scope"], row["zoneId"]): row for row in rows
                if row["load"] == load}

    before, after = series(low), series(high)
    changes = []
    for key in sorted(before.keys() | after.keys()):
        first, last = before.get(key), after.get(key)
        item = first or last
        change = {"low": low, "high": high, **{name: item[name]
                  for name in ("track", "scope", "zone", "zoneId", "role")}}
        if not first or not last:
            change["status"] = "appeared" if last else "disappeared"
        else:
            delta = last["nsPerFrame"] - first["nsPerFrame"]
            change.update(status="matched", deltaNs=delta, deltaMs=delta / 1e6,
                          nsPerExtraUnit=delta / (high - low),
                          volumeNs=(last["callsPerFrame"] - first["callsPerFrame"]) * first["nsPerCall"],
                          perCallNs=last["callsPerFrame"] * (last["nsPerCall"] - first["nsPerCall"]))
        changes.append(change)
    return sorted(changes, key=lambda row: row.get("deltaNs", -float("inf")), reverse=True)


def _publish(output, summary, rows):
    from Analyzer.index import STYLE, table, row, text
    changes = _deltas(rows)
    summary["changes"] = changes
    _write(output / "diagnosis.json", summary)
    if rows:
        temporary = output / "contributors.tmp"
        with temporary.open("w", newline="", encoding="utf-8") as stream:
            writer = csv.DictWriter(stream, fieldnames=rows[0].keys())
            writer.writeheader()
            writer.writerows(rows)
        temporary.replace(output / "contributors.csv")
    body = ['<!doctype html><meta charset="utf-8"><title>FlowUi replay</title>',
            f'<style>{STYLE}</style><main><small>FlowUi · {text(summary["mode"])}</small>',
            '<h1>Standalone profiling replay</h1>',
            '<a href="diagnosis.json">Evidence and changes</a>',
            '<p>Each replay starts a fresh process. Costs are per measured frame. '
            'CPU and GPU work can overlap. No observer cost has been subtracted.</p>']
    if summary.get("error"):
        body.append(f'<p class="warn">{text(summary["error"])}</p>')
    if summary["captures"]:
        heading = ["Load", "Parent ms", "Dev ms", "Replay ms", "Frames", "Clean gaps", "Capture MiB"]
        rendered = []
        for item in summary["captures"]:
            label = f'<a href="captures/{item["load"]}/evidence/manifest.json">{item["load"]}</a>'
            rendered.append(row([label, *map(text, (item.get("parentMs"), item["controlMs"],
                                item["meanReplayNs"]/1e6, item["ticks"], item["cadence"]["valid_intervals"],
                                item["artifactBytes"] / 2**20))]))
        body.append(table(heading, rendered))
        body.append('<p>Replay time includes active observers. Clean gaps are eligible intervals '
                    'from the Agentic cadence cross-check. Diagnosis frames can all be excluded.</p>')
    if rows:
        body.append('<p><a href="contributors.csv">Exclusive costs by zone</a></p>')
    if changes:
        body.append('<h2>Largest changes from smallest to largest load</h2>')
        body.append(table(["Track", "Role", "Zone", "Δ ms", "Volume µs", "Per-call effect µs", "ns/unit"],
                          [row(map(text, (item["track"], item["role"], item["zone"], item["deltaMs"],
                                        item["volumeNs"]/1000, item["perCallNs"]/1000, item["nsPerExtraUnit"])))
                           for item in changes if item["status"] == "matched"][:16]))
    body.append("</main>")
    (output / "index.html").write_text("".join(body), encoding="utf-8")


def _replay(output, runner, plan, parent, modes, summary, control=None):
    from Analyzer.report import collect
    from .evidence import analyze
    controls = {item["load"]: item["medianMeanMs"] for item in collect(control or output)["primary"]
                if item["status"] == "complete"}
    rows = []
    try:
        for mode in modes:
            for process in plan["processes"]:
                for level in process["levels"]:
                    load = level["load"]
                    require(load in controls, "missing profile control")
                    target = output / "captures" / str(load)
                    receipt = capture(runner, target, plan, level, mode)
                    _write(target / "receipt.json", {"schemaVersion": 1, **receipt})
                    costs, details = analyze(target, plan, receipt, mode)
                    rows.extend(costs)
                    summary["captures"].append({**receipt, **details, "parentMs": parent.get(load),
                                                "controlMs": controls[load]})
                    print(f"{mode} replay · {load} units · {receipt['ticks']} verified frames"
                          f" · {len(costs)} zones")
    except (ValueError, KeyError, TypeError, IndexError, OSError, csv.Error,
            subprocess.SubprocessError) as error:
        summary.update(status="unavailable", error=str(error))
        _publish(output, summary, [])
        print(f"Replay unavailable ({error})")
        return 3
    summary["status"] = "complete"
    _publish(output, summary, rows)
    return 0


def diagnose(parent: Path, output: Path, runner: Path, loads: list[int] | None = None,
             mode: str = "performance") -> int:
    """Profile selected, verified native loads without altering or reclassifying the parent."""
    from Analyzer.report import collect
    from flowbench.build import provenance
    evidence = collect(parent)
    raw, findings = evidence["plan"], evidence["limits"]
    require(mode in ("memory", "visual", "verify", "performance"), "unsupported replay")
    require(raw["profile"] == "native-immediate", "diagnosis requires native-immediate evidence")
    case = raw["case"]
    available = {item["load"]: item["medianMeanMs"] for item in evidence["primary"]
                 if item["status"] == "complete"}
    require(available, "no complete native levels")
    if loads is None:
        candidates = [min(available), findings["lastPass"], findings["firstBelow"],
                      findings["largestComplete"], findings["firstHitch"], *findings["candidateBends"][:1]]
        loads = sorted(set(candidates) & available.keys())
    require(set(loads) <= available.keys(), "a selected load has no parent evidence")
    catalog = Catalog.load()
    profile = "profile-balanced"
    runner = runner.resolve(strict=True)
    build = provenance(probe(runner, case, profile, catalog.profiles))
    plan = make_plan(catalog, case["id"], profile, "diagnose", loads, build, raw.get("variant"))
    require(raw["familyHash"] == plan["familyHash"] and
            all(raw["fixtures"][key]["levelHash"] == item["levelHash"]
                for key, item in plan["fixtures"].items()), "workload or fixtures changed")
    for key in ("presentMode", "frameSlots", "validation", "debugUtilities"):
        require(raw["settings"][key] == plan["settings"][key], f"{key} differs from native")
    request = {"parentHash": evidence["planHash"], "replay": "standalone", "mode": mode,
               "loads": loads, "history": "fresh process per capture"}
    plan["diagnosis"] = request
    digest = write_plan(output, plan)
    summary = {"schemaVersion": 1, "planHash": digest, **request, "captures": []}
    code = execute(runner, output.resolve(), plan, digest)
    if code:
        summary.update(status="invalid_work", error="profile control failed")
        _publish(output, summary, [])
        return code
    return _replay(output, runner, plan, available, [mode], summary)



_CONTROLS = ["minimal", "summary", "balanced", "gpu", "memory", "errors", "default"]
_CAPTURES = ["performance", "memory", "visual"]


def observer(output: Path, runner: Path, loads: list[int] | None = None) -> int:
    """Compare single-feature controls and one capture stream at a time with the same tile data."""
    from flowbench.build import provenance
    catalog = Catalog.load()
    case = catalog.cases["layout.tiles"]
    profile = "profile-balanced"
    runner = runner.resolve(strict=True)
    build = provenance(probe(runner, case, profile, catalog.profiles))
    loads = loads if loads is not None else [64, 256, 1024, 4096]
    protocol = make_plan(catalog, case["id"], profile, "diagnose", loads, build)
    output.mkdir(parents=True)
    _write(output / "observer.json", {"schemaVersion": 1, "case": "dev.observer",
            "loads": loads, "profiles": _CONTROLS, "captures": _CAPTURES,
            "familyHash": protocol["familyHash"], "binaryHash": build["binaryHash"]})
    code = 0
    for name in _CONTROLS:
        directory = output / name
        plan = {**protocol, "observer": name}
        digest = write_plan(directory, plan)
        status = execute(runner, directory.resolve(), plan, digest)
        code = code or status
    if code == 0:
        for mode in _CAPTURES:
            directory = output / ("capture-" + mode)
            directory.mkdir()
            # Controls stay in their own campaign. Each capture has its own process and private store.
            summary = {"schemaVersion": 1, "mode": mode, "captures": []}
            status = _replay(directory, runner, protocol, {}, [mode], summary, output / "default")
            code = code or status
    return replay_observer(output, code)


def replay_observer(output: Path, code: int = 0) -> int:
    """Reconstruct the observer report, matching controls and captures by fixture and build."""
    from Analyzer.index import STYLE, table, row, text
    from Analyzer.report import collect
    request = decode((output / "observer.json").read_bytes())
    require(request["profiles"] == _CONTROLS and request["captures"] == _CAPTURES
            and request["case"] == "dev.observer", "wrong observer campaign")
    values, reports, controls = [], [], {}
    default_plan = None
    for name in _CONTROLS:
        data = collect(output / name)
        plan = data["plan"]
        require(plan["observer"] == name and plan["familyHash"] == request["familyHash"]
                and plan["build"]["binaryHash"] == request["binaryHash"]
                and [item["load"] for item in data["primary"]] == request["loads"],
                "mismatched observer control")
        if name == "default":
            default_plan = plan
            controls = {item["load"]: item.get("medianMeanMs") for item in data["primary"]}
        for item in data["primary"]:
            values.append({"mode": name, "load": item["load"], "meanMs": item.get("medianMeanMs"),
                           "p95Ms": item.get("medianP95Ms"), "status": item["status"]})
            if item["status"] != "complete":
                code = code or 4
    for mode in _CAPTURES:
        directory = output / ("capture-" + mode)
        if code and not (directory / "diagnosis.json").is_file():
            continue
        summary = decode((directory / "diagnosis.json").read_bytes())
        if summary["status"] == "complete":
            require(summary["mode"] == mode and [item["load"] for item in summary["captures"]]
                    == request["loads"] and all(item["controlMs"] == controls[item["load"]]
                    for item in summary["captures"]), "mismatched observer capture")
            _verify_capture(directory, default_plan, summary, mode)
        else:
            code = code or 3
        reports.append(f'<a href="capture-{mode}/index.html">{mode}</a>')
        for item in summary["captures"]:
            values.append({"mode": "capture-" + mode, "load": item["load"],
                           "meanMs": item["meanReplayNs"]/1e6,
                           "p95Ms": None, "status": "complete"})
    with (output / "observer.csv").open("w", newline="", encoding="utf-8") as stream:
        writer = csv.DictWriter(stream, fieldnames=["mode", "load", "meanMs", "p95Ms", "status"])
        writer.writeheader()
        writer.writerows(values)
    body = ['<!doctype html><meta charset="utf-8"><title>Observer costs</title>',
            f'<style>{STYLE}</style><main><small>FlowUi · dev.observer</small>',
            '<h1>Cost of runtime observers</h1>',
            '<p>Minimal retains frame time only. Summary and balanced increase CPU detail. '
            'GPU, memory and errors each add one feature to balanced. Default uses all three. '
            'Capture rows instrument default in a fresh process. Visual uses four frames.</p>',
            '<p><a href="observer.csv">Control table</a> · ' + ' · '.join(reports) + '</p>',
            table(["Observer", "Tiles", "Mean ms", "p95 ms", "Status"],
                  [row(map(text, item.values())) for item in values]), "</main>"]
    (output / "index.html").write_text("".join(body), encoding="utf-8")
    return code



def verify_replay(output, plan, plan_hash):
    """Reconstruct aggregate zone rows exclusively from inventory-checked offline evidence."""
    summary = decode((output / "diagnosis.json").read_bytes())
    request = plan["diagnosis"]
    require(summary["status"] == "complete" and summary["planHash"] == plan_hash
            and all(summary[key] == value for key, value in request.items())
            and [entry["load"] for entry in summary["captures"]] == request["loads"],
            "incomplete or incompatible diagnostic replay")
    _verify_capture(output, plan, summary, request["mode"])


def _verify_capture(output, plan, summary, mode):
    from .evidence import analyze
    rows = []
    for expected in summary["captures"]:
        target = output / "captures" / str(expected["load"])
        receipt = decode((target / "receipt.json").read_bytes())
        costs, details = analyze(target, plan, receipt, mode)
        require(all(expected[key] == value for key, value in {**receipt, **details}.items()
                    if key != "schemaVersion"), "diagnostic receipt changed")
        rows.extend(costs)
    path = output / "contributors.csv"
    require(path.is_file() == bool(rows) and summary["changes"] == _deltas(rows),
            "missing or altered cost comparison")
    if rows:
        with path.open(newline="", encoding="utf-8") as stream:
            require(list(csv.DictReader(stream, strict=True)) ==
                    [{key: str(value) for key, value in row.items()} for row in rows],
                    "altered attribution table")

