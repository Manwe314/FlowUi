"""Exercise actual queue overflow and isolated field operations, and replay a delayed pump."""

from pathlib import Path
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
sys.path[:0] = [str(ROOT), str(ROOT / "python")]
from Analyzer.inputs import _traffic, report, run
from flowbench.catalog import decode

RUNNER = Path(sys.argv.pop(1)).resolve()


class InputTests(unittest.TestCase):
    def test_capacity_operations(self):
        with tempfile.TemporaryDirectory() as temp:
            path = Path(temp) / "capacity"
            self.assertEqual(run(path, RUNNER, "input.overflow", plots=False), 0)
            plan = decode((path / "plan.json").read_bytes())
            cap = plan["capacity"]
            self.assertEqual(plan["processes"], [[cap-1], [cap], [cap+1]])
            with (path / "process-002/stdout.log").open("a") as stream:
                stream.write("{}\n")
            self.assertEqual(report(path, plots=False), 4)

    def test_reversible_edits(self):
        if "recording" not in RUNNER.name:
            self.skipTest("field integration uses the recording provider")
        with tempfile.TemporaryDirectory() as temp:
            for case, loads in (("text.edit", [16, 4096]), ("text.paste", [16, 16384])):
                path = Path(temp) / case
                self.assertEqual(run(path, RUNNER, case, loads, smoke=True,
                                     variant="multibyte", plots=False), 0)
                self.assertTrue((path / "process-001/edits.csv").exists())

    def test_delayed_pump(self):
        # The second draw after an injected 100 ms stall displays only event 3.
        # All three events queued by the delayed pump must appear in original order.
        with tempfile.TemporaryDirectory() as temp:
            directory = Path(temp)
            frames = directory / "frames-100.csv"
            actions = directory / "actions-100.csv"
            frames.write_text("atNs,windowFrame,consumed,state\n"
                              "0,1,0,999\n100000000,2,1,0\n110000000,3,4,3\n")
            raw = ("index,dueNs,deliveredNs,modelNs,responseNs,windowFrame,expectedState\n"
                   "0,0,1,10,100000000,2,0\n"
                   "1,10000000,100000000,100000004,110000000,3,1\n"
                   "2,20000000,100000001,100000005,110000000,3,2\n"
                   "3,30000000,100000002,100000006,110000000,3,3\n")
            actions.write_text(raw)
            receipt = {"rate": 100, "durationNs": 40_000_000, "offered": 4, "observed": 4,
                       "remaining": 0, "rejected": 0, "oldestBacklogNs": 90_000_000}
            item = _traffic(directory, receipt, 4, 100, False)
            self.assertEqual(item["merged"], 2)
            self.assertEqual(item["p95DeliveryMs"], 90)
            self.assertEqual(item["drainNs"], 70_000_000)
            for corrupted in (raw.replace("1,10000000,", "2,10000000,"),
                              raw.replace("2,20000000,", "2,30000000,"),
                              raw.rsplit("\n", 2)[0]):
                actions.write_text(corrupted)
                with self.assertRaises(ValueError):
                    _traffic(directory, receipt, 4, 100, False)


if __name__ == "__main__":
    unittest.main()
