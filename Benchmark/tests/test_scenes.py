"""Check the real recording backend and adversarial list-model evidence."""
import json
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
sys.path[:0] = [str(ROOT), str(ROOT / "python")]
from Analyzer.validate import check_journey, validate_process
from flowbench.catalog import Catalog, WORKLOADS, check_loads
from flowbench.plan import make_plan, write_plan

RUNNER = Path(sys.argv.pop(1)).resolve()


class SceneTests(unittest.TestCase):
    def test_isolated_operations(self):
        catalog = Catalog.load()
        cases = catalog.cases
        for name, bad in (("image.capacity", [253]), ("gpu.pixels", [640 * 480]),
                          ("frame.empty", [1]), ("list.scroll", [319])):
            with self.assertRaises(ValueError):
                check_loads(cases[name], bad)
        for name in ("image.capacity", "gpu.pixels", "viewport.resize"):
            plan = make_plan(catalog, name, "native-immediate", "survey", None)
            for process in plan["processes"]:
                self.assertEqual(len(process["levels"]), 1)
                level = process["levels"][0]
                if name == "viewport.resize":
                    self.assertEqual(level["intervals"], level["load"])
                if name == "image.capacity":
                    self.assertEqual(level["intervals"], 12)
                    self.assertEqual(level["warmupFrames"], 4)
        self.assertEqual(WORKLOADS["image.capacity"].counts(256, 12), (255, 255, 0))

    def test_scenes(self):
        catalog = Catalog.load()
        cases = json.loads(subprocess.check_output([RUNNER, "--list"], timeout=10))["cases"]
        selected = {case["id"] for case in cases}
        self.assertIn("frame.empty", selected)
        for name, case in catalog.cases.items():
            if "recording" not in case["hosts"] or name == "layout.tiles":
                continue
            if name.startswith(("controls.", "theme.")) and name not in selected:
                continue  # FSEL is optional.
            self.assertIn(name, selected)
            check_loads(case, [case["maximum"]])
            with self.assertRaises(ValueError):
                check_loads(case, [case["maximum"] + 1])
            for variant in case.get("variants", [None]):
                with self.subTest(case=name, variant=variant), tempfile.TemporaryDirectory() as scratch:
                    output = Path(scratch) / "run"
                    loads = sorted({case["levels"][0], case["maximum"]})
                    plan = make_plan(catalog, name, "recording", "smoke", loads, variant=variant)
                    digest = write_plan(output, plan)
                    for process in plan["processes"]:
                        directory = output / process["directory"]
                        command = [RUNNER, "--case", name, "--profile", "recording",
                                   "--revision", "1", "--seed", str(case["seed"]),
                                   "--plan-hash", digest, "--levels-file", "levels.tsv",
                                   "--output", "result"]
                        if variant:
                            command.extend(["--variant", variant])
                        subprocess.run(command, cwd=directory, check=True, timeout=30)
                        result = directory / "result"
                        validate_process(result, process["levels"], digest, plan)
                        path = result / "levels/0/level.json"
                        receipt = json.loads(path.read_text())
                        receipt["declaredUnits"] += 1
                        path.write_text(json.dumps(receipt))
                        with self.assertRaises(ValueError):
                            validate_process(result, process["levels"], digest, plan)

    def test_scroll_cycle(self):
        workload = WORKLOADS["list.scroll"]
        self.assertEqual(workload.counts(512, 0), (23, 20, 0))
        self.assertEqual(workload.counts(512, 300), (26, 20, 300))
        self.assertEqual(workload.counts(512, 600), (23, 20, 0))
        with tempfile.TemporaryDirectory() as scratch:
            directory = Path(scratch)
            rows = ["actionIndex,offsetPx,firstVisible,declaredRows,visibleRows,matches,modelNs,orderDigest"]
            for index in range(601):
                first = min(index, 600 - index)
                rows.append(f"{index},{28 * first},{first},{min(26, first + 23)},20,0,0,0")
            path = directory / "actions.csv"
            path.write_text("\n".join(rows))
            check_journey(directory, workload, 512, 600)
            rows[301] = rows[301].replace("8400", "8399")
            path.write_text("\n".join(rows))
            with self.assertRaises(ValueError):
                check_journey(directory, workload, 512, 600)

    def test_filter(self):
        workload = WORKLOADS["list.filter"]
        self.assertEqual(workload.for_variant("apply").filter_digest(9, 1)[0], 5)
        self.assertEqual(workload.for_variant("apply").filter_digest(9, 1),
                         workload.for_variant("clear").filter_digest(9, 0))
        self.assertNotEqual(workload.for_variant("reverse").filter_digest(9, 1),
                            workload.for_variant("reverse").filter_digest(9, 0))
        with self.assertRaises(ValueError):
            workload.for_variant("unregistered")


if __name__ == "__main__":
    unittest.main()
