"""Plan and fixture invariants. These tests run without a display or graphics device."""

import csv
from copy import deepcopy
from pathlib import Path
import sys
import tempfile
import unittest

sys.dont_write_bytecode = True
ROOT = Path(__file__).resolve().parents[1]
sys.path[:0] = [str(ROOT), str(ROOT / "python")]

from Workloads.tiles import expected_digest, fixture_bytes
from flowbench.catalog import Catalog, canonical, decode, file_hash, validate_case
from flowbench.execute import supervise
from flowbench.plan import COLUMNS, make_plan, write_plan
from Protocols.sweeps import geometric_loads


class PlannerTests(unittest.TestCase):
    def setUp(self):
        self.catalog = Catalog.load()

    def plan(self, protocol=None, loads=None, profile="native-immediate"):
        return make_plan(self.catalog, "layout.tiles", profile, protocol, loads)

    def test_bad_catalog(self):
        for key, value in [("revision", 2), ("maximum", 65535), ("levels", [1, 1]),
                           ("levels", [1, 0]), ("levels", [True]), ("unknown", None),
                           ("schedule", "operation"), ("hosts", ["native", "native"])]:
            case = deepcopy(self.catalog.cases["layout.tiles"])
            case[key] = value
            with self.subTest(key=key, value=value), self.assertRaises(ValueError):
                validate_case(case)
        for text in [b'{"schemaVersion":1,"id":"x","id":"y"}',
                     b'{"schemaVersion":1,"scale":NaN}']:
            with self.assertRaises(ValueError):
                decode(text)

    def test_tile_oracle(self):
        self.assertTrue(fixture_bytes(256, 17).startswith(fixture_bytes(64, 17)))
        self.assertEqual(expected_digest(64, 17, 0), 0x992ed8b5edb1237b)
        self.assertEqual(expected_digest(4096, 17, 0), 0xebf86b5cf96d8609)
        self.assertNotEqual(expected_digest(256, 17, 0), expected_digest(256, 17, 16))

    def test_loads(self):
        self.assertEqual(geometric_loads(3, 20, 2, 2), [4, 8, 16, 20])
        for args in [(0, 20, 2, 2), (10, 5, 2, 1), (2, 16, 1, 2), (2, 17, 2, 2)]:
            with self.assertRaises(ValueError):
                geometric_loads(*args)
        for loads in [[], [0], [1, 4097], [5, 4], [4, 4], list(range(1, 129))]:
            with self.assertRaises(ValueError):
                self.plan("survey", loads)

    def test_survey(self):
        plan = self.plan()
        self.assertEqual(plan["estimate"]["levels"], 24)
        self.assertEqual(len(plan["processes"]), 3)
        for process in plan["processes"]:
            levels = process["levels"]
            self.assertEqual([level["load"] for level in levels], plan["case"]["levels"] + [64])
            self.assertEqual(levels[-1]["phase"], "recovery")
            self.assertEqual(levels[0]["levelHash"], levels[-1]["levelHash"])
            self.assertEqual(sum(level["intervals"] for level in levels), 1920)

    def test_recording_isolated(self):
        plan = self.plan(profile="recording")
        self.assertEqual(len(plan["processes"]), 35)
        for process in plan["processes"]:
            self.assertEqual(len(process["levels"]), 1)
            level = process["levels"][0]
            self.assertEqual((level["warmupFrames"], level["intervals"]), (8, 32))
        self.assertEqual(len(self.plan("smoke", profile="recording")["processes"]), 2)
        with self.assertRaises(ValueError):
            self.plan("survey", profile="recording")

    def test_history(self):
        plan = self.plan("history", [1, 2, 3])
        self.assertEqual(canonical(plan), canonical(self.plan("history", [1, 2, 3])))
        first, permuted = plan["processes"][:2]
        self.assertEqual([item["load"] for item in first["levels"]], [1, 2, 3, 2, 1])
        self.assertCountEqual([item["load"] for item in permuted["levels"]], [1, 2, 3])

    def test_selected(self):
        for protocol in ("confirm", "diagnose", "soak"):
            with self.assertRaises(ValueError):
                self.plan(protocol)
        paired = self.plan("confirm", [100, 200])["processes"]
        self.assertEqual(len(paired), 10)
        self.assertEqual([item["levels"][0]["load"] for item in paired[:4]], [100, 200, 200, 100])
        diagnostic = self.plan("diagnose", [64], "profile-balanced")
        self.assertEqual(diagnostic["processes"][0]["levels"][0]["warmupFrames"], 120)
        timed = self.plan("soak", [256, 512])["processes"]
        self.assertEqual(len(timed), 2)
        self.assertEqual(timed[0]["levels"][0]["durationNs"], 1_800_000_000_000)

    def test_independent_identities(self):
        quick = self.plan("smoke", [64, 128], "native-fifo")
        other = self.plan("survey", [64, 128, 256])
        self.assertEqual(quick["familyHash"], other["familyHash"])
        self.assertNotEqual(quick["protocolHash"], other["protocolHash"])
        self.assertEqual(quick["fixtures"]["64"]["levelHash"], other["fixtures"]["64"]["levelHash"])
        self.assertNotEqual(quick["fixtures"]["64"]["levelHash"], other["fixtures"]["128"]["levelHash"])
        self.catalog.cases["layout.tiles"]["seed"] = 18
        self.assertNotEqual(quick["familyHash"], self.plan("smoke")["familyHash"])

    def test_guardrails(self):
        for limit in ("campaignSeconds", "traceBytes", "retainedBytes"):
            with self.subTest(limit=limit), self.assertRaises(ValueError):
                self.catalog.limits[limit] = 1
                self.plan(profile="recording")
            self.catalog = Catalog.load()


class FileTests(unittest.TestCase):
    def test_seal(self):
        plan = make_plan(Catalog.load(), "layout.tiles", "native-immediate", "smoke", None)
        with tempfile.TemporaryDirectory() as scratch:
            output = Path(scratch) / "smoke"
            plan_hash = write_plan(output, plan)
            self.assertEqual(file_hash(output / "plan.json"), plan_hash)
            with (output / "processes/000/levels.tsv").open() as stream:
                rows = list(csv.DictReader(stream, delimiter="\t"))
            self.assertEqual(tuple(rows[0]), COLUMNS)
            self.assertEqual([int(row["load"]) for row in rows], [64, 128])
            with self.assertRaises(FileExistsError):
                write_plan(output, plan)

    def test_watchdog(self):
        with tempfile.TemporaryDirectory() as scratch:
            with self.assertRaises(TimeoutError):
                supervise([sys.executable, "-B", "-c", "import time; time.sleep(20)"],
                          Path(scratch), Catalog.load().limits, 0.0)


if __name__ == "__main__":
    unittest.main()
