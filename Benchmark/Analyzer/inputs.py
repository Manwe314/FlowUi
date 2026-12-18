"""Fresh capacity checks and frame-driven delivery against absolute requested input times."""

import csv
from functools import lru_cache
from html import escape
import os
from pathlib import Path
import subprocess
import sys
import time

from flowbench.build import machine, store_json
from flowbench.catalog import ROOT, decode, file_hash, require
from .index import STYLE, row, table, text
from .report import _new_output, _table
from .validate import SECOND

RATES = {"input.rate": [60, 125, 250, 500, 1000, 2000, 4000], "input.wheel": [15, 30, 60, 120, 240]}
TEXT = {"text.edit": [16, 128, 512, 1024, 2048, 4096], "text.paste": [16, 128, 512, 1024, 4096, 16384]}


@lru_cache(maxsize=24)
def _expected(case, variant, load):
    def fingerprint(data):
        digest = 14695981039346656037
        for value in data:
            digest = ((digest ^ value) * 1099511628211) & 0xFFFFFFFFFFFFFFFF
        return digest, len(data), data.count(b"\n") + 1

    paste = case == "text.paste"
    unit = "λ".encode() if variant == "multibyte" else b"x"
    original = b"\n".join([unit * 64] * (128 if paste else load))
    payload = (unit * (load // len(unit))) if paste else b" " + unit
    before, after = fingerprint(original), fingerprint(original + payload)
    if paste:
        return {"paste": after, "restore": before}
    replacement = fingerprint("β".encode() if variant == "multibyte" else b"R")
    return {"insert": after, "move": after, "select": after, "replace": replacement,
            "undo": after, "restore": before}


def _edits(directory, item, plan, load):
    expected = _expected(plan["case"], plan["variant"], load)
    require(item["retired"] and item["load"] == load and item["cycles"] == plan["cycles"]
            and int(item["originalDigest"]) == expected["restore"][0], "incomplete field run")
    with (directory / "edits.csv").open(newline="", encoding="ascii") as stream:
        samples = list(csv.DictReader(stream, strict=True))
    require(len(samples) == len(expected) * plan["cycles"], "incomplete edit cycle")
    timings = {name: [] for name in expected}
    revision = 0
    for index, sample in enumerate(samples):
        cycle, offset = divmod(index, len(expected))
        name = list(expected)[offset]
        revision += name not in ("select", "move")
        observed = tuple(int(sample[key]) for key in ("digest", "bytes", "lines"))
        duration = int(sample["durationNs"])
        require(name == sample["action"] and int(sample["index"]) == index
                and int(sample["revision"]) == revision and observed == expected[name]
                and duration > 0, "edit action, UTF-8 bytes or revision changed")
        if cycle >= plan["rehearsals"]:
            timings[name].append(duration)
    totals = [sum(costs) for costs in zip(*timings.values(), strict=True)]
    return {"load": load, "cycles": len(totals), "p95CycleMs": _rank(totals, 95),
            "meanCycleMs": sum(totals) / len(totals) / 1e6,
            **{name + "MeanUs": sum(times) / len(times) / 1000 for name, times in timings.items()}}


def _overflow(item, count, capacity):
    require(item["case"] == "input.overflow" and item["load"] == count and item["capacity"] == capacity
            and item["accepted"] == min(count, capacity) and item["rejected"] == int(count > capacity)
            and item["reset"] is (count > capacity) and item["elapsedNs"] > 0
            and item["nextGesture"] is True and item["retired"] is True, "bad overflow behavior")
    return item


def _read(directory, name, headers):
    with (directory / name).open(encoding="ascii", newline="") as stream:
        values = csv.reader(stream, strict=True)
        require(next(values, []) == headers.split(), "missing input columns")
        for values_row in values:
            require(len(values_row) == len(headers.split()) and all(s.isdecimal() for s in values_row),
                    "malformed input trace")
            yield tuple(map(int, values_row))


def _rank(values, percentile):
    return sorted(values)[(len(values) * percentile + 99) // 100 - 1] / 1e6


def _traffic(directory, item, count, rate, wheel):
    """Match the exact event ranges consumed by each model update and successful draw."""
    duration = (count * SECOND + rate - 1) // rate
    require(item["rate"] == rate and item["durationNs"] == duration
            and item["offered"] == item["observed"] == count and item["remaining"] == item["rejected"] == 0,
            "unaccounted input demand")
    actions = list(_read(directory, f"actions-{rate}.csv",
                         "index dueNs deliveredNs modelNs responseNs windowFrame expectedState"))
    frames = _read(directory, f"frames-{rate}.csv", "atNs windowFrame consumed state")
    require(len(actions) == count, "missing action")
    previous, served, frame_gaps, merged, response, oldest = None, 0, [], 0, [], []
    offered_lag, model_lag, draw_lag = [], [], []
    at_rate = 0
    age = 0
    for at, frame, consumed, state in frames:
        if previous is None:
            require(at == consumed == 0 and state == (0 if wheel else 999), "missing initial state")
        else:
            require(at > prior_time and frame == previous + 1 and served <= consumed <= min(count, served + 256),
                    "invalid frame or burst")
            frame_gaps.append(at - prior_time)
            at_rate += at <= duration
            if served < count:
                age = max(age, prior_time - actions[served][1])
            for index in range(served, consumed):
                key, due, sent, model, observed, identity, value = actions[index]
                expected = min(index + 1, count - index - 1) if wheel else index % 1000
                require(index == key and value == expected and due == index * SECOND // rate
                        and due <= prior_time <= sent <= model <= observed == at and frame == identity,
                        "delivery, model or output identity changed")
                if index:
                    require(actions[index-1][2] <= sent and actions[index-1][3] <= model, "event order changed")
                offered_lag.append(sent - due)
                model_lag.append(model - sent)
                draw_lag.append(observed - model)
            require(consumed == count or consumed == served + 256 or actions[consumed][1] > prior_time,
                    "undelivered due action")
            require(not consumed or state == actions[consumed-1][-1], "incorrect visible model")
            if consumed > served:
                response.append(at - actions[consumed-1][1])
                oldest.append(at - actions[served][1])
                merged += consumed - served - 1
        previous, prior_time, served = frame, at, consumed
    require(served == count and age == item["oldestBacklogNs"] and duration <= prior_time <= duration + 5 * SECOND,
            "incomplete drain or inconsistent backlog")
    return {"load": rate, "scheduled": count, "accepted": served, "rejected": item["rejected"],
            "remaining": item["remaining"], "merged": merged, "distinctOutputs": len(response),
            "externalMoves": item.get("externalMoves"),
            "oldestBacklogNs": age, "durationNs": duration, "elapsedNs": prior_time,
            "drainNs": prior_time - duration, "fpsDuringDemand": at_rate * SECOND / duration,
            "fpsIncludingDrain": len(frame_gaps) * SECOND / prior_time,
            "meanFrameMs": prior_time / len(frame_gaps) / 1e6, "p95FrameMs": _rank(frame_gaps, 95),
            "p95DeliveryMs": _rank(offered_lag, 95), "p95ModelMs": _rank(model_lag, 95),
            "p95DrawMs": _rank(draw_lag, 95), "p95ResponseMs": _rank(response, 95),
            "p99ResponseMs": _rank(response, 99), "p95OldestMs": _rank(oldest, 95),
            "p99OldestMs": _rank(oldest, 99), "finalState": actions[-1][-1]}


def _checksums(directory):
    return {path.name: file_hash(path) for path in directory.iterdir()
            if path.name in ("stdout.log", "stderr.log") or path.suffix == ".csv"}


def report(output: Path, plots=True):
    """Replay observations with the binary and the display absent."""
    output = Path(output).resolve()
    plan = decode((output / "plan.json").read_bytes())
    digest = file_hash(output / "plan.json")
    analysis = _new_output(output)
    overflow = plan["inputSchedule"] == "overflow"
    edits = plan["inputSchedule"] == "edits"
    title = f"{plan['case']} · {plan['host']} · {plan['protocol']}"
    if edits:
        title += " · " + plan["variant"]
    expected = len(plan["processes"])
    rows = []
    error = ""
    code = 0
    try:
        for index, loads in enumerate(plan["processes"]):
            directory = output / f"process-{index:03d}"
            receipt = decode((directory / "result.json").read_bytes())
            code = receipt["exitCode"]
            require(code == 0, f"Failed process {index}, see stderr.log")
            require(receipt["planHash"] == digest and receipt["process"] == index
                    and receipt["sha256"] == _checksums(directory), "changed input evidence")
            items = [decode(line) for line in (directory / "stdout.log").read_bytes().splitlines()
                     if line.startswith(b"{")]
            require(len(items) == len(loads), "missing input level")
            for load, item in zip(loads, items):
                if edits:
                    stats = _edits(directory, item, plan, load)
                elif overflow:
                    stats = _overflow(item, load, plan["capacity"])
                else:
                    wheel = plan["case"] == "input.wheel"
                    count = 12 if plan["protocol"] == "smoke" else 600 if wheel else load * 10
                    stats = _traffic(directory, item, count, load, wheel)
                rows.append(dict(stats, process=index))
        if plots:
            _table(analysis / "inputs.csv", rows)
            process = subprocess.run([sys.executable, "-B", ROOT / "Analyzer/inputplots.py", analysis, title],
                                     env=dict(os.environ, MPLCONFIGDIR=str(analysis / ".matplotlib")),
                                     timeout=90, capture_output=True)
            if process.returncode:
                (analysis / "plot-errors.log").write_bytes(process.stderr)
                raise ValueError("Plotting failed. See plot-errors.log")
    except (OSError, KeyError, ValueError, TypeError, csv.Error, subprocess.SubprocessError) as problem:
        error = str(problem)
        code = 3 if code == 3 else 4
    if rows and not (analysis / "inputs.csv").exists():
        _table(analysis / "inputs.csv", rows)
    headers = (["load", "accepted", "rejected", "reset", "nextGesture", "elapsedNs"] if overflow
               else ["load", "scheduled", "merged", "p95ResponseMs", "p99ResponseMs", "fpsDuringDemand"])
    parts = ['<!doctype html><meta charset="utf-8">', f"<title>{text(title)}</title><style>{STYLE}</style>",
             f"<main><h1>{text(title)}</h1><p>{len(rows)} of {sum(map(len,plan['processes']))} samples"
             f" · {expected} planned processes</p>"]
    if error:
        parts.append(f'<p class="warn">{escape(error)}</p>')
    if edits:
        headers = ["load", "cycles", "meanCycleMs", "p95CycleMs", "restoreMeanUs"]
        parts.append("<p>Measured field manager operations include the command and field query. "
                     "Verification, rendering and clipboard I/O are excluded. Paste uses an owned "
                     "payload. Undo uses an explicit inverse edit.</p>")
    elif overflow:
        parts.append("<p>Independent bursts at the observed sink capacity. Each run also verifies the next gesture.</p>")
    else:
        parts.append("<p>Events per second offered on the application thread. Merged changes share a frame. "
                     "Response measures the last input in that frame to post-draw. Oldest latency bounds "
                     "and phase times are in the CSV. Physical presentation and OS dispatch are unmeasured.</p>")
    if rows:
        parts.append('<p><a href="inputs.csv">All timings and counts</a> · <a href="../../plan.json">Plan</a></p>')
        if (analysis / "inputs.svg").is_file():
            parts.append('<a href="inputs.svg"><img src="inputs.png" alt="Input measurements by load"></a>')
        values = []
        for record in rows:
            name = f"process-{record['process']:03d}"
            link = "edits.csv" if edits else "stdout.log" if overflow else f"actions-{record['load']}.csv"
            values.append(row([f'<a href="../../{name}/{link}">{name}</a>',
                               *(text(record[key]) for key in headers)]))
        parts.append(table(["Raw", *headers], values))
    (analysis / "index.html").write_text("".join(parts) + "</main>", encoding="utf-8")
    store_json(analysis / "summary.json", {"schemaVersion": 1, "case": plan["case"], "planHash": digest,
                                         "exitCode": code, "reason": error, "completed": len(rows)})
    if not (output / "index.html").exists():
        (output / "index.html").write_text('<!doctype html><a href="analysis/v1/index.html">Input report</a>')
    print(f"Input report  {analysis / 'index.html'}")
    if error:
        print(error, file=sys.stderr)
    return code


def run(output: Path, runner: Path, case: str, loads=None, repeats=3, smoke=False, plots=True,
        variant="ascii", profile=None):
    runner = runner.with_name("flowui_bench_input" + runner.suffix).resolve(strict=True)
    metadata = decode(subprocess.check_output([runner, "--list"], timeout=10))
    default = "recording" if metadata["host"] == "recording" else "native-immediate"
    compatible = metadata["profiles"]
    profile = profile or (default if default in compatible else compatible[0])
    require(profile in compatible, "input executable cannot run this profile")
    require((profile == "recording") == (metadata["host"] == "recording"), "incorrect input host")
    require(case in metadata["cases"] and 1 <= repeats <= 12, "unsupported input case or repeats")
    overflow = case == "input.overflow"
    capacity = metadata["capacity"]
    edits = case in TEXT
    cycles = rehearsals = 0
    if edits:
        require(variant in ("ascii", "multibyte"), "invalid text variant")
        ladder = loads or TEXT[case]
        require(ladder == sorted(set(ladder)) and set(ladder) <= set(TEXT[case]), "illegal text load")
        cycles, rehearsals = (1, 0) if smoke else (3, 1) if metadata["host"] == "recording" else (33, 3)
        processes = [[load] for load in (ladder[:2] if smoke else ladder * 5)]
    elif overflow:
        ladder = [capacity - 1, capacity, capacity + 1]
        if loads:
            selected = [dict(zip(("C-1", "C", "C+1"), ladder)).get(n, n) for n in loads]
            require(selected == sorted(set(selected)) and set(selected) <= set(ladder), "invalid burst")
            ladder = selected
        processes = [[size] for size in ladder]
    else:
        ladder = loads or RATES[case]
        require(ladder and ladder == sorted(set(ladder)) and set(ladder) <= set(RATES[case]), "invalid rates")
        processes = [ladder[:2]] if smoke else [ladder] * repeats
    output = output.resolve()
    output.mkdir(parents=True, exist_ok=False)
    identity = file_hash(runner)
    policy = "smoke" if smoke else "operations" if overflow or edits else "survey"
    store_json(output / "plan.json", {"schemaVersion": 1, "case": case, "revision": 1,
               "inputSchedule": "overflow" if overflow else "edits" if edits else "offered_rate",
               "protocol": policy, "variant": variant if edits else None,
               "rehearsals": rehearsals, "cycles": cycles,
               "host": metadata["host"], "profile": profile, "capacity": capacity, "binaryHash": identity,
               "environment": machine(), "processes": processes})
    digest = file_hash(output / "plan.json")
    for index, sequence in enumerate(processes):
        directory = output / f"process-{index:03d}"
        directory.mkdir()
        args = [str(runner), case, *([] if overflow else [policy]), *map(str, sequence)]
        if edits:
            args = [str(runner), case, variant, str(sequence[0]), str(cycles)]
        args[1:1] = ["--profile", profile]
        deadline = 30 if overflow else 30 + sum(8 + (600 // rate if case == "input.wheel" else 10)
                                              for rate in sequence)
        print(f"Input process {index + 1}/{len(processes)} · {case} {sequence}", flush=True)
        require(file_hash(runner) == identity, "input executable changed")
        start = time.perf_counter_ns()
        with (directory / "stdout.log").open("xb") as stdout, (directory / "stderr.log").open("xb") as stderr:
            try:
                code = subprocess.run(args, cwd=directory, stdout=stdout, stderr=stderr, timeout=deadline).returncode
            except subprocess.TimeoutExpired:
                code = 4
        store_json(directory / "result.json", {"schemaVersion": 1, "process": index, "command": args,
                   "elapsedNs": time.perf_counter_ns() - start, "planHash": digest,
                   "sha256": _checksums(directory), "exitCode": code})
        if code:
            break
    return report(output, plots=plots)
