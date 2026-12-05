#!/usr/bin/env python3
"""Require the real fatal observer under allocation rejection, before any native release."""
import argparse
import json
from pathlib import Path
import re
import subprocess

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("--binary", type=Path, required=True)
parser.add_argument("--evidence", type=Path, required=True)
arguments = parser.parse_args()
arguments.evidence.mkdir(parents=True, exist_ok=True)
case = "F08.diagnostic-allocation-pressure"
command = [str(arguments.binary.resolve()), "--fatal-case", case]
completed = subprocess.run(command, text=True, stdout=subprocess.PIPE,
                           stderr=subprocess.STDOUT, timeout=45)
output = completed.stdout
(arguments.evidence / f"{case}.log").write_text(output)
arm = f"H03_REGISTRY_ARM:{case}\n"
guarded = output.split(arm, 1)[1] if arm in output else ""
events = [int(kind) for kind in re.findall(r"H03_REGISTRY_EVENT:(\d+)", guarded)]
# Consuming authority or releasing producer/native/storage/target/root/host owners is forbidden.
forbidden = sorted(set(events) & {6, 7, 8, 9, 10, 11, 12, 13})
fatal = re.search(rf"H03_REGISTRY_FATAL:{re.escape(case)}:\d+\n", guarded) is not None
zero_allocations = f"H03_REGISTRY_TERMINATE:{case}:allocation_rejections=0\n" in guarded
passed = completed.returncode == 86 and bool(guarded) and fatal and zero_allocations and not forbidden
report = {"case": case, "command": command, "exit_code": completed.returncode,
          "allocator_rejection_armed": bool(guarded), "real_common_fatal_observer": fatal,
          "allocation_rejections": 0 if zero_allocations else None,
          "forbidden_release_events": forbidden, "passed": passed}
(arguments.evidence / "fatal-results.json").write_text(json.dumps(report, indent=2) + "\n")
if not passed:
    print(output)
    raise SystemExit("Fatal allocation-pressure case did not satisfy its exact observer/exit/retention contract")
print(f"H03PASS {case}")
