"""Check matrix obligations, paired decisions, independent windows and sealed replays."""

from copy import deepcopy
from pathlib import Path
from types import SimpleNamespace
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
sys.path[:0] = [str(ROOT), str(ROOT / "python")]
from Analyzer.compare import compatible, decision
from Analyzer.lifetime import verify
from flowbench.build import store_json
from flowbench.campaign import replay_refinement
from flowbench.catalog import Catalog, file_hash
from flowbench.plan import make_plan
from flowbench.suite import evidence, prepare, sealed
from Protocols.matrix import CORE, inventory, selection


class Campaign(unittest.TestCase):
    def setUp(self):
        self.catalog = Catalog.load()

    def test_inventory(self):
        names = set(inventory(self.catalog))
        self.assertIn("build.cost", names)
        self.assertEqual(len(names), 52)
        self.assertEqual(set(CORE), {item["case"] for item in selection(self.catalog, "core")})
        full = selection(self.catalog, "full")
        self.assertEqual(names, {item["case"] for item in full})
        self.assertTrue(
            any("pilot" in item["obligations"] and "core" in item["obligations"] for item in full)
        )
        smoke = prepare(self.catalog, "smoke")
        self.assertEqual(smoke["estimate"]["processes"], 25)
        self.assertTrue(all(not row["exclusion"] for row in smoke["assignments"]))

    def test_grouped_observer_and_pointer_replays(self):
        plan = prepare(self.catalog, "diagnostics", parent=Path("native-surveys"))
        observers = [row for row in plan["assignments"] if row["case"] == "dev.observer"]
        self.assertEqual(len(observers), 1)
        for name in ("input.drag", "input.hover"):
            modes = {
                row["protocol"]
                for row in plan["assignments"]
                if row["case"] == name and not row["exclusion"]
            }
            self.assertEqual(modes, {"memory", "performance", "visual"})

    def test_default_recovery_requires_a_real_staircase(self):
        plan = prepare(self.catalog, "full", "native-defaults")
        for row in plan["assignments"]:
            if row["case"] == "pressure.recover":
                self.assertIsNone(row["exclusion"])
                self.assertGreater(len(row["loads"]), 1)
            if row["case"] == "pressure.soak":
                self.assertIn("confirmed", row["exclusion"])

    def test_isolation(self):
        for variant in ("tiles", "glyphs"):
            pixels = make_plan(
                self.catalog, "gpu.pixels", "native-immediate", "survey", None, variant=variant
            )
            self.assertEqual(set(pixels["fixtures"]), {"2073600", "8294400"})
            with self.assertRaises(ValueError):
                make_plan(
                    self.catalog,
                    "gpu.pixels",
                    "native-immediate",
                    "survey",
                    [268800],
                    variant=variant,
                )
        for name in ("viewport.resize", "image.capacity", "gpu.pixels"):
            plan = make_plan(self.catalog, name, "native-immediate", "survey", None)
            for process in plan["processes"]:
                self.assertEqual(len(process["levels"]), 1)
                item = process["levels"][0]
                if name == "viewport.resize":
                    self.assertEqual(item["intervals"], item["load"])
        plan = make_plan(self.catalog, "layout.tiles", "native-immediate", "pressure", [256, 512])
        self.assertEqual(
            [item["load"] for item in plan["processes"][0]["levels"]], [256, 512, 256] * 3
        )

    def test_identity_change(self):
        facts = dict.fromkeys(
            ("compiler", "compilerVersion", "buildType", "configSha256", "features", "linkage"),
            "fixed",
        )
        metadata = {"facts": facts, "commandFingerprint": "flags", "harnessDigest": "files"}
        base = make_plan(
            self.catalog, "layout.tiles", "native-immediate", "confirm", [64], metadata
        )
        compatible(base, deepcopy(base))
        with self.assertRaises(ValueError):
            compatible(base, {**base, "observer": "gpu"})
        for key in (
            "profile",
            "familyHash",
            "environmentHash",
            "protocolHash",
            "processes",
            "commandFingerprint",
        ):
            other = deepcopy(base)
            (other["build"] if key == "commandFingerprint" else other)[key] = "changed"
            with self.assertRaises(ValueError):
                compatible(base, other)

    def test_paired_statistics(self):
        self.assertEqual(decision([(10, 11)] * 20, 42)["status"], "regression")
        self.assertEqual(decision([(10, 10)] * 20, 42)["status"], "within_allowance")
        self.assertEqual(decision([(10, 11), (10, 9)] * 10, 42)["status"], "inconclusive")
        with self.assertRaises(ValueError):
            decision([(10, 12)] * 19, 42)

    def test_distinct_windows(self):
        plan = {"case": "windows.concurrent", "intervals": 1}
        item = {
            "retired": True,
            "readyNs": 20,
            "spawnToReadyNs": 30,
            "retirementNs": 10,
            "load": 2,
            "samples": [[0, 0, 50, 5, 1], [1, 0, 60, 5, 2], [0, 1, 80, 6, 3], [1, 1, 90, 6, 4]],
        }
        self.assertEqual(len(verify(plan, item, 2)), 2)
        item["samples"].pop()
        with self.assertRaises(ValueError):
            verify(plan, item, 2)

    def test_member_seal(self):
        with tempfile.TemporaryDirectory() as temp:
            path = Path(temp)
            trial = path / "case-0000"
            trial.mkdir()
            store_json(trial / "result.json", {"schemaVersion": 1, "retired": True})
            store_json(
                path / "suite.json", {"schemaVersion": 1, "assignments": [{"id": trial.name}]}
            )
            store_json(
                path / "coverage.json",
                {
                    "schemaVersion": 1,
                    "planHash": file_hash(path / "suite.json"),
                    "results": {trial.name: {"status": "complete", "digests": evidence(trial)}},
                },
            )
            sealed(path)
            (trial / "result.json").write_text("{}")
            with self.assertRaises(ValueError):
                sealed(path)

    def test_refinement_replay_rejects_replaced_step(self):
        with tempfile.TemporaryDirectory() as temp:
            path = Path(temp)
            (path / "step-0").mkdir()
            store_json(path / "step-0" / "plan.json", {"schemaVersion": 1})
            state = {"schemaVersion": 1, "results": [{"directory": "step-0", "planHash": "wrong"}]}
            store_json(path / "refinement.json", state)
            with self.assertRaisesRegex(ValueError, "plan changed"):
                replay_refinement(path, SimpleNamespace(no_plots=True, enforce=False))

    def test_idle_deadline_and_activation(self):
        plan = {"case": "lifecycle.idle"}
        trial = {
            "retired": True,
            "readyNs": 20,
            "spawnToReadyNs": 30,
            "retirementNs": 10,
            "load": 0,
            "frames": 4,
            "activations": 1,
            "firstNs": 40,
            "responseNs": 2,
            "idleNs": 10_000_000_000,
            "cpuSeconds": 0.1,
        }
        self.assertEqual(verify(plan, trial, 0)[0]["redraws"], 3)
        for change in ({"activations": 0}, {"activations": 2}, {"idleNs": 9_999_999_999}):
            with self.assertRaises(ValueError):
                verify(plan, {**trial, **change}, 0)


if __name__ == "__main__":
    unittest.main()
