"""Check the registered resource profiles against an actual full CTest JUnit export."""

import argparse
import json
from pathlib import Path
import subprocess
from xml.etree import ElementTree


def cases(group, last):
    return {f"{group}{number:02}" for number in range(1, last + 1)}


def requirements(profile):
    common = {"B03"} | cases("P", 9) | cases("L", 12)
    if profile == "installed":
        return {"C06"}
    if profile == "consumer":
        return {"I01", "I02", "I04"}
    if profile in ("record", "wait"):
        lifecycle = cases("R", 11)
        if profile == "record":
            lifecycle -= {"R05", "R06", "R07", "R08", "R09"}
        return common | lifecycle | {"P10", "M01-M14", "C03", "C10", "C11"}
    import platform
    packaging = cases("N", 11)
    packaging.add("N12" if platform.system() == "Windows" else "N13")
    if platform.system() == "Darwin":
        packaging.add("N14")
    if profile == "dev":
        packaging.add("M15")
    return common | packaging | cases("K", 9) | {"Q04"}


def audit(profile, build, results, configuration):
    command = ["ctest", "--test-dir", str(build), "--show-only=json-v1"]
    if configuration:
        command.extend(["-C", configuration])
    inventory = json.loads(subprocess.check_output(command))["tests"]
    registered = set()
    for test in inventory:
        if not test["name"].startswith("flowui.resources."):
            continue
        properties = {item["name"]: item["value"] for item in test["properties"]}
        if "resource-manager" not in properties.get("LABELS", []) or not test.get("command"):
            raise SystemExit(f"Unlabelled or unbuilt test {test['name']}")
        registered.add(test["name"].removeprefix("flowui.resources."))
    missing = requirements(profile) - registered
    if missing:
        raise SystemExit(f"Missing registrations in {profile}: {sorted(missing)}")
    expected = {test["name"] for test in inventory}
    executed = ElementTree.parse(results).findall(".//testcase")
    passed = {test.get("name") for test in executed if test.get("status") == "run"
              and all(test.find(tag) is None for tag in ("skipped", "failure", "error"))}
    if expected != passed or len(executed) != len(expected):
        raise SystemExit(f"Missing, skipped, duplicate, stale or failed results: {sorted(expected ^ passed)}")
    print(f"{profile}: verified {len(expected)} results including {len(registered)} resource checks")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("profile", choices=["desktop", "dev", "record", "wait", "consumer", "installed"])
    parser.add_argument("build", type=Path)
    parser.add_argument("results", type=Path)
    parser.add_argument("-C", "--configuration")
    arguments = parser.parse_args()
    audit(arguments.profile, arguments.build, arguments.results, arguments.configuration)
