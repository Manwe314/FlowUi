"""Supervise immutable single-case campaigns on an already built host."""

from pathlib import Path
import os
import signal
import shutil
import subprocess
import time

from .catalog import decode, file_hash, require
from .plan import SECOND, level_table
from .build import store_json


def hashes(directory):
    return {
        path.relative_to(directory).as_posix(): file_hash(path)
        for path in sorted((directory / "result").rglob("*"))
        if path.is_file() and path.name != "heartbeat"
    }


def announce(directory, ordinal):
    while (path := directory / f"result/levels/{ordinal}/level.json").is_file():
        level = decode(path.read_bytes())
        print(f"  sealed level {ordinal} · load {level['load']} · {level['status']}", flush=True)
        ordinal += 1
    return ordinal


def supervise(
    command: list[str], directory: Path, limits: dict, deadline: float, environment=None
) -> int:
    """Bound startup, inactivity and overall runtime, including a stalled UI thread."""
    heartbeat = directory / "result" / "heartbeat"
    with (
        (directory / "stdout.log").open("xb") as stdout,
        (directory / "stderr.log").open("xb") as stderr,
    ):
        child = subprocess.Popen(
            command,
            cwd=directory,
            stdout=stdout,
            stderr=stderr,
            env=environment,
            start_new_session=os.name == "posix",
        )
        try:
            progress_at = time.monotonic()
            last = None
            ordinal = 0
            while child.poll() is None:
                now = time.monotonic()
                ordinal = announce(directory, ordinal)
                try:
                    current = heartbeat.stat().st_mtime_ns
                except FileNotFoundError:
                    current = None
                if current is not None and current != last:
                    progress_at, last = now, current
                if now >= deadline:
                    raise TimeoutError("process or campaign deadline exceeded")
                if (
                    now - progress_at
                    >= limits["readinessSeconds" if last is None else "noProgressSeconds"]
                ):
                    raise TimeoutError("startup timed out" if last is None else "heartbeat stalled")
                try:
                    child.wait(timeout=0.25)
                except subprocess.TimeoutExpired:
                    continue
            announce(directory, ordinal)
            return child.returncode
        finally:
            if child.poll() is None:
                if os.name == "posix":
                    os.killpg(child.pid, signal.SIGTERM)
                else:
                    child.terminate()
                try:
                    child.wait(timeout=2)
                except subprocess.TimeoutExpired:
                    if os.name == "posix":
                        os.killpg(child.pid, signal.SIGKILL)
                    else:
                        child.kill()
                    child.wait()


def execute(runner: Path, output: Path, plan: dict, plan_hash: str) -> int:
    from Analyzer.validate import validate_process

    case, limits = plan["case"], plan["limits"]
    require(
        shutil.disk_usage(output).free >= plan["estimate"]["retainedBytes"],
        "insufficient disk space for planned output",
    )
    campaign_end = time.monotonic() + limits["campaignSeconds"]
    for process in plan["processes"]:
        directory = output / process["directory"]
        if (directory / "outcome.json").exists():
            saved = decode((directory / "outcome.json").read_bytes())
            require(
                saved["status"] in ("complete", "safety_stop")
                and saved["exitCode"] == 0
                and saved["sha256"] == hashes(directory),
                "invalid resumed results",
            )
            validate_process(directory / "result", process["levels"], plan_hash, plan)
            continue
        command = [
            str(runner),
            "--case",
            case["id"],
            "--revision",
            str(case["revision"]),
            "--seed",
            str(case["seed"]),
            "--profile",
            plan["profile"],
            "--plan-hash",
            plan_hash,
            "--levels-file",
            "levels.tsv",
            "--output",
            "result",
        ]
        if plan.get("variant"):
            command.extend(["--variant", plan["variant"]])
        store_json(
            directory / "launch.json",
            {
                "schemaVersion": 1,
                "command": command,
                "processId": process["directory"],
                "planHash": plan_hash,
                "levels": process["levels"],
            },
        )
        print(f"Starting {process['directory']} with {len(process['levels'])} levels", flush=True)
        started = time.monotonic()
        status = "missing_evidence"
        exit_code = None
        try:
            require(
                file_hash(runner) == plan["build"]["binaryHash"], "runner changed during campaign"
            )
            require(
                file_hash(output / "plan.json") == plan_hash
                and (directory / "levels.tsv").read_bytes() == level_table(process["levels"]),
                "campaign changed after planning",
            )
            runtime = sum(level["deadlineNs"] for level in process["levels"]) / SECOND
            deadline = min(campaign_end, started + runtime)
            environment = os.environ.copy()
            environment.pop("FLOWUI_BENCH_OBSERVER", None)
            if plan.get("observer") not in (None, "off", "default"):
                environment["FLOWUI_BENCH_OBSERVER"] = plan_hash + plan["observer"]
            exit_code = supervise(command, directory, limits, deadline, environment)
            if exit_code:
                status = "crash"
                receipt = directory / "result" / "result.json"
                if receipt.exists():
                    failure = decode(receipt.read_bytes())
                    if failure.get("planHash") == plan_hash:
                        status = failure.get("status", "crash")
                print(f"{status} (exit {exit_code}), see {directory}")
                return 3 if exit_code == 3 else 4
            result = validate_process(directory / "result", process["levels"], plan_hash, plan)
            require(
                result["case"] == case["id"]
                and result["revision"] == case["revision"]
                and result["seed"] == case["seed"],
                "runner used different workload settings",
            )
            require(
                result["status"] in ("complete", "safety_stop") and result["retired"] is True,
                "incomplete process or retirement",
            )
            status = result["status"]
            if result["validationSkipped"]:
                print("Validation layer unavailable on default renderer")
            if result["diagnosticWarnings"]:
                print(
                    f"{result['diagnosticWarnings']} renderer warning(s) in {directory / 'stderr.log'}"
                )
            print(f"{status} · {result['levelsCompleted']} measured levels", flush=True)
        except TimeoutError:
            status = "timeout"
            raise
        except KeyboardInterrupt:
            status = "interrupted"
            raise
        finally:
            store_json(
                directory / "outcome.json",
                {
                    "schemaVersion": 1,
                    "status": status,
                    "exitCode": exit_code,
                    "sha256": hashes(directory),
                    "planHash": plan_hash,
                    "elapsedSeconds": time.monotonic() - started,
                },
            )
    return 0
