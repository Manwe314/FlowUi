#!/usr/bin/env python3
"""Require intentional fatal teardown, its exact observer marker, and retained prerequisites."""

import argparse
import json
from pathlib import Path
import subprocess


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--binary", type=Path, required=True)
    parser.add_argument("--evidence", type=Path, required=True)
    arguments = parser.parse_args()
    arguments.evidence.mkdir(parents=True, exist_ok=True)
    cases = (
        "F01.graphics", "F02.presentation", "F02.acquisition", "F03.acquisition", "F03.lost-acquisition",
        "F03.prepared", "F03.lost-prepared", "F03.output", "F03.lost-output",
        "F04.roots", "F04.early-detach", "F04.direct-renderer",
        "F05.thread", "F06.reentry", "F07.move", "F08.observer-reentry",
    )
    # Values are the public test-provider LifecycleEventKind enumerators.
    native_payload, attachment, host, detached, roots, consumed = 9, 10, 11, 12, 13, 6
    receipts = []
    for case in cases:
        command = [str(arguments.binary.resolve()), "--fatal-case", case]
        completed = subprocess.run(command, text=True, stdout=subprocess.PIPE,
                                   stderr=subprocess.STDOUT, timeout=30)
        output = completed.stdout
        (arguments.evidence / f"{case}.log").write_text(output)
        if "H03_FAULT_ARMED\n" not in output:
            raise AssertionError(f"{case}: fault was never armed")
        tail = output.split("H03_FAULT_ARMED\n", 1)[1]
        kinds = [int(line.split()[1]) for line in tail.splitlines()
                 if line.startswith("H03_EVENT ")]
        forbidden = {roots, host}
        if case not in ("F04.roots", "F06.reentry"):
            forbidden.update((native_payload, attachment, detached, consumed))
        marker = f"H03_FATAL:{case}:"
        terminated = f"H03_TERMINATE:{case}"
        expected_code = (0x0108 if case == "F05.thread" else
                         0x0502 if case == "F06.reentry" else 0x0908)
        expected_marker = f"{marker}{expected_code}"
        passed = (completed.returncode == 86 and tail.count(expected_marker) == 1
                  and tail.count(marker) == 1
                  and tail.count(terminated) == 1 and not forbidden.intersection(kinds))
        receipt = {"case": case, "command": command, "exit_code": completed.returncode,
                   "expected_exit_code": 86, "fatal_marker": expected_marker,
                   "observed_event_kinds": kinds, "forbidden_event_kinds": sorted(forbidden),
                   "status": "passed" if passed else "failed"}
        receipts.append(receipt)
        (arguments.evidence / "fatal-results.json").write_text(json.dumps(receipts, indent=2) + "\n")
        if not passed:
            print(output[-6000:])
            raise AssertionError(f"{case}: expected fatal marker/exit or retention oracle failed")
        print(f"H03PASS {case}")


if __name__ == "__main__":
    main()
