#!/usr/bin/env python3
"""Verify native fatal handling while actual native roots remain owned."""

import argparse
import json
from pathlib import Path
import subprocess


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--binary", type=Path, required=True)
    parser.add_argument("--recovery-binary", type=Path, required=True)
    parser.add_argument("--evidence", type=Path, required=True)
    arguments = parser.parse_args()
    arguments.evidence.mkdir(parents=True, exist_ok=True)
    receipts = []
    for binary, case, scenario, code in (
            (arguments.binary, "early-detach", "F04.native-early-detach", 0x0101),
            (arguments.recovery_binary, "terminal-idle", "N03.native-terminal-idle", 0x0104)):
        command = [str(binary.resolve()), "--fatal-case", case]
        completed = subprocess.run(command, text=True, stdout=subprocess.PIPE,
                                   stderr=subprocess.STDOUT, timeout=30)
        output = completed.stdout
        (arguments.evidence / f"native-{case}.log").write_text(output)
        armed = "H03_NATIVE_FAULT_ARMED\n"
        fatal = f"H03_NATIVE_FATAL:{case}:{code} retained=1\n"
        terminated = f"H03_NATIVE_TERMINATE:{case}\n"
        passed = (completed.returncode == 86 and output.count(armed) == 1
                  and output.count(fatal) == 1 and output.count(terminated) == 1
                  and "H03_NATIVE_UNEXPECTED_RETURN" not in output
                  and output.index(armed) < output.index(fatal) < output.index(terminated))
        if case == "terminal-idle":
            passed = passed and "H03_NATIVE_TERMINAL_IDLE_REQUEST\n" in output
        receipts.append({"case": scenario, "command": command,
                         "exit_code": completed.returncode, "expected_exit_code": 86,
                         "fatal_code": code, "native_prerequisites_retained": "retained=1" in output,
                         "status": "passed" if passed else "failed"})
        (arguments.evidence / "native-fatal-results.json").write_text(
            json.dumps(receipts, indent=2) + "\n")
        if not passed:
            print(output[-6000:])
            raise AssertionError(f"{case} did not reach the exact retained-owner fatal path")
        print(f"H03PASS {scenario}")


if __name__ == "__main__":
    main()
