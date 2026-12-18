"""Negative controls executed by CTest, including optimized Python and NDEBUG."""
from pathlib import Path
import re
import subprocess
import sys
import tempfile
from xml.etree import ElementTree
from zipfile import ZipFile

from evidence import SCHEMA, adjudicate, artifacts, inventory, read_bundle, reconcile


def require(condition, reason):
    if not condition:
        raise RuntimeError(reason)


def verify(probe):
    child = subprocess.run([probe], text=True, capture_output=True, timeout=5)
    require(child.returncode == 1 and "[event] probe.negative" in child.stdout
            and re.search(r"CheckProbe.cpp:[1-9]\d* negative.sum", child.stderr), str(child))
    name = "flowui.probe"
    case = {"name": name, "command": ["probe"]}
    checks = {name: ["image", "cleanup"]}
    inventory(checks, [case], {name})
    for discovery, selection in (([], {name}), ([case], set()), ([case, case], {name}),
                                 ([dict(case, command=[])], {name}),
                                 ([dict(case, properties=[{"name": "DISABLED", "value": True}])], {name})):
        try:
            inventory(checks, discovery, selection)
        except ValueError:
            continue
        raise RuntimeError("Bad discovery passed")
    good = '<testcase name="flowui.probe" status="run"><system-out>[checkpoint] image\n[checkpoint] cleanup</system-out></testcase>'
    for terminal, verdict in [("", "inconclusive"), ("[checks] 0 failed=0", "inconclusive"),
                              ("[checks] 1 failed=0\n[checks] 1 failed=0", "inconclusive"),
                              ("[checks] 1 failed=1", "fail"), ("[checks] 1 failed=0", "pass")]:
        row = ElementTree.fromstring(good.replace("</system-out>", "\n" + terminal + "</system-out>"))
        require(adjudicate(name, checks[name], [row], True)["status"] == verdict, terminal)
    for body, verdict in [(good, "pass"), (good.replace("image", "other"), "inconclusive"),
                          (good.replace("cleanup", "missed"), "inconclusive"),
                          (good.replace("<system-out>", "<skipped/><system-out>"), "inconclusive"),
                          (good.replace("<system-out>", "<failure/><system-out>"), "fail"),
                          (good.replace("[checkpoint] image", "[failure] timeout"), "fail")]:
        result = adjudicate(name, checks[name], [ElementTree.fromstring(body)])
        require(result["status"] == verdict, str(result))
    for xml, status in [("<testsuite>", 0), (f"<testsuite>{good}{good}</testsuite>", 0),
                        (f"<testsuite>{good}</testsuite>", 1), ("<testsuite/>", 0)]:
        with tempfile.TemporaryDirectory() as work:
            folder = Path(work)
            (folder / "tests.xml").write_text(xml)
            plan = dict(run=folder.name, identity={}, metadata={name: {}}, selected=checks,
                        partial=False, profile="probe")
            summary = reconcile(folder, plan, status)
            require(summary["errors"], "invalid report accepted")
            if status == 0:
                bundle = folder / "cases" / name / "replay.zip"
                record = read_bundle(bundle)
                require(record["schema"] == SCHEMA and record["case"] == name, "bundle identity")
                with ZipFile(bundle, "w") as archive:
                    archive.write(bundle.parent / "result.json", "result.json")
                    archive.writestr("events.jsonl", "\n")
                try:
                    read_bundle(bundle)
                except ValueError:
                    pass
                else:
                    raise RuntimeError("Altered history was accepted")
            try:
                artifacts(folder, "flowui.runtime.browser")
            except ValueError:
                pass
            else:
                raise RuntimeError("Missing browser images were accepted")
    print("[checkpoint] integrity")


if __name__ == "__main__":
    verify(sys.argv[1])
    if not sys.flags.optimize:
        subprocess.run([sys.executable, "-B", "-O", __file__, sys.argv[1]], check=True, timeout=12)
