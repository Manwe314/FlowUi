"""Require the real fatal lifecycle observer, exact exit, and retained native children."""

import argparse
import subprocess


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--binary", required=True)
    arguments = parser.parse_args()
    for case in ("unauthorized-shutdown", "unauthorized-destructor", "live-reservation",
                 "failed-scoped-fixture-shutdown", "failed-recording-fixture-shutdown"):
        result = subprocess.run(
            [arguments.binary, "--fatal-case", case],
            stdout=subprocess.PIPE,
            stderr=subprocess.STDOUT,
            text=True,
            timeout=10,
        )
        expected = f"H03_STORAGE_FATAL:{case}"
        if result.returncode != 86 or result.stdout.count(expected) != 1:
            raise RuntimeError(f"{case}: expected observed fatal exit 86; got {result.returncode}\n{result.stdout}")
        if "H03_STORAGE_NATIVE_DESTROYED" in result.stdout:
            raise RuntimeError(f"{case}: destroyed native children before fatal handling\n{result.stdout}")
        if "H03_STORAGE_SCOPED_SHUTDOWN_RETURNED" in result.stdout:
            raise RuntimeError(f"{case}: returned after scoped disposal failure\n{result.stdout}")
        print(f"H03 F04 S01 {case}: observed fatal exit 86 before native disposal")


if __name__ == "__main__":
    main()
