"""Independent time arithmetic, limit guards and an offline campaign including an injected pause."""

import csv
from importlib.util import find_spec
from itertools import accumulate
from pathlib import Path
import struct
import sys
import tempfile
import time
import unittest
import xml.etree.ElementTree as ET
from zipfile import ZipFile

ROOT = Path(__file__).resolve().parents[1]
sys.path[:0] = [str(ROOT), str(ROOT / "python")]
from Analyzer.limits import limits, refinement
from Analyzer.metrics import aggregate, summarize_stamps
from Analyzer.report import _verdict, collect, report
from Analyzer.validate import HEADER, SECOND
from flowbench.archive import archive
from flowbench.build import store_json
from flowbench.catalog import decode, file_hash
from flowbench.execute import hashes
from flowbench.plan import write_plan
from Workloads.tiles import expected_digest


def stamps(gaps, load=64):
    return [(clock, action + 2, action + 4, action + 2, action, load)
            for action, clock in enumerate(accumulate([0, *gaps]))]


def metrics(gaps):
    return summarize_stamps(stamps(gaps), intervals=len(gaps), load=64)


def findings(*states):
    return limits([{"load": 64 << index, "status": "incomplete" if value == "unknown" else "complete",
                    "throughput": value} for index, value in enumerate(states)])


class TimingTests(unittest.TestCase):
    def test_deadlines(self):
        item = metrics([10_000_000] * 599 + [50_000_000])
        self.assertAlmostEqual(item["fps"], 99.34, places=2)
        self.assertEqual(item["terminalFps"], 93.75)
        self.assertEqual(item["p99Ms"], 10)
        self.assertEqual(item["late"], 1)
        self.assertEqual(item["worstInterval"], 600)
        self.assertEqual(item["firstLate"], 600)
        self.assertEqual(item["lastLate"], 600)
        self.assertEqual(item["worstSecondCount"], 96)
        self.assertEqual(metrics([10_000_000] * 101)["worstSecondCount"], 100)
        self.assertEqual(metrics([SECOND + 1])["worstSecondCount"], 0)
        self.assertIsNone(metrics([10_000_000])["worstSecondCount"])

    def test_boundary_and_consecutive(self):
        item = metrics([16_666_666, 16_666_667, 33_333_334, 50_000_001, 16_000_000, 18_000_000])
        self.assertEqual((item["longestStreak"], item["late"]), (3, 4))
        self.assertEqual((item["overTwoBudgets"], item["overThreeBudgets"]), (2, 1))
        self.assertEqual(item["medianMs"], 17.3333335)
        for gaps in ([0], [1, -1]):
            with self.assertRaises(ValueError):
                metrics(gaps)
        with self.assertRaises(ValueError):
            summarize_stamps(stamps([1]), intervals=2, load=64)

    def test_exact_threshold_and_missing(self):
        def item(process, gap):
            return {"processId": process, "seriesId": "survey", "phase": "ascending",
                    "mode": "immediate", "load": 64, "status": "complete", **metrics([gap])}

        one = item(0, 16_666_666)
        two = item(1, 16_666_667)
        self.assertEqual(aggregate([one, two], 2)[0]["throughput"], "mixed")
        partial = aggregate([one], 2)[0]
        self.assertEqual(partial["throughput"], "unknown")
        self.assertNotIn("medianFps", partial)
        with self.assertRaises(ValueError):
            aggregate([one, one], 2)

    def test_bounds_and_refinement(self):
        self.assertEqual(findings("above", "above")["status"], "at_least")
        self.assertEqual(findings("below", "below")["status"], "below_minimum")
        bracket = findings("above", "below")
        self.assertEqual(refinement(bracket), [64, 128])
        self.assertEqual(refinement(bracket, iteration=1), [96])
        self.assertEqual(refinement(bracket, iteration=6, allowed=[80, 120]), [80])
        self.assertEqual(refinement(bracket, iteration=7), [])
        self.assertEqual(refinement(bracket, iteration=1, quantum=64), [])
        for gap in ("mixed", "unknown"):
            unresolved = findings("above", gap, "below")
            self.assertEqual(unresolved["status"], "unresolved")
            self.assertFalse(refinement(unresolved))
        mixed = findings("above", "below", "above", "below")
        self.assertEqual(mixed["status"], "non_monotonic")
        self.assertEqual(mixed["brackets"], [[64, 128], [256, 512]])
        self.assertEqual(mixed["lastPass"], 64)
        self.assertEqual(mixed["highestPass"], 256)


def fake_campaign(run):
    """Use a real monotonic clock with one deliberate test-only pause at the last action."""
    planned = {"levelIndex": 0, "load": 64, "warmupFrames": 4, "intervals": 12,
               "deadlineNs": 30 * SECOND, "phase": "ascending", "durationNs": 0, "levelHash": "abc"}
    process = {"directory": "processes/000", "levels": [planned]}
    plan = {"schemaVersion": 1, "profile": "native-immediate", "protocol": "survey",
            "environment": {}, "environmentHash": "abc", "build": None,
            "policy": {"repeats": 1}, "settings": {"host": "native", "presentMode": "immediate",
            "frameSlots": 2}, "familyHash": "abc", "estimate": {"levels": 1, "processes": 1},
            "case": {"id": "layout.tiles", "revision": 1, "seed": 17,
                     "axis": {"name": "tiles", "unit": "visible rectangles"},
                     "surface": {"width": 1280, "height": 840}},
            "processes": [process]}
    digest = write_plan(run, plan)
    path = run / process["directory"]
    result = path / "result"
    target = result / "levels/0"
    target.mkdir(parents=True)
    identity = {"schemaVersion": 1, "planHash": digest}
    store_json(path / "launch.json", {**identity, "levels": [planned], "processId": process["directory"]})
    rows = []
    for action in range(13):
        if action == 12:
            time.sleep(.035)
        now = time.monotonic_ns()
        rows.append((now, action + 1, action + 1, action + 1, action, 64))
    with (target / "stamps.csv").open("w", newline="") as stream:
        writer = csv.writer(stream)
        writer.writerow(HEADER)
        writer.writerows(rows)
    first = next(i for i in range(1, len(rows)) if (rows[i][0] - rows[i - 1][0]) * 60 > SECOND)
    store_json(target / "level.json", {**identity, **planned, "status": "complete", "reason": "",
               "pending": 0, "accepted": 19, "completed": 19, "width": 1280, "height": 840,
               "chunks": 0, "firstLateInterval": first, "elapsedNs": rows[-1][0] - rows[0][0],
               "draws": 19, "layouts": 19, "builds": 19, "expectedDigest": str(expected_digest(64, 17, 12)),
               "actualDigest": None, "metric": "post_draw", "mode": "immediate", "frameSlots": 2,
               "device": "<script>", "driverVersion": 1, "vendorId": 2, "deviceId": 3})
    store_json(result / "result.json", {**identity, "profile": plan["profile"], "case": "layout.tiles",
               "revision": 1, "seed": 17, "retired": True, "error": {"code": 0}, "diagnosticErrors": 0,
               "validationSkipped": False, "levelsCompleted": 1, "status": "complete", "reason": ""})
    store_json(path / "outcome.json", {**identity, "status": "complete", "exitCode": 0, "sha256": hashes(path)})
    return target


class ReportTests(unittest.TestCase):
    def test_budget_includes_recovery(self):
        primary = dict(status="complete", throughput="above", noLate="pass")
        recovery = dict(primary, noLate="fail")
        code, result = _verdict({"primary": [primary], "points": [primary, recovery],
                                 "levels": [primary, recovery], "eligible": True}, True)
        self.assertEqual((code, result["throughput"], result["noLate"]), (5, "pass", "fail"))

    def test_archive_roundtrip_rejects_damaged_evidence(self):
        with tempfile.TemporaryDirectory() as temp:
            run = Path(temp) / "survey"
            step = fake_campaign(run)
            bundle = Path(temp) / "snapshot"
            self.assertEqual(archive(run, bundle, plots=False), 0)
            self.assertFalse((run / "analysis").exists())
            receipt = decode((bundle / "receipt.json").read_bytes())
            self.assertFalse(receipt["approved"] or receipt["sourceClean"])
            self.assertEqual(file_hash(bundle / "campaign.zip"), receipt["archiveHash"])
            with ZipFile(bundle / "campaign.zip") as handle:
                self.assertIn(receipt["report"], handle.namelist())
                self.assertIn("Benchmark/run.py", handle.namelist())
                handle.extractall(Path(temp) / "restored")
            self.assertEqual(collect(Path(temp) / "restored/campaign")["planHash"],
                             receipt["planHash"])
            (step / "stamps.csv").write_bytes(b"corrupted")
            with self.assertRaises(ValueError):
                archive(run, Path(temp) / "damaged", plots=False)

    def test_report_pause_replay_and_corruption(self):
        with tempfile.TemporaryDirectory() as temp:
            run = Path(temp) / "campaign"
            step = fake_campaign(run)
            level = collect(run)["levels"][0]
            self.assertGreaterEqual(level["worstMs"], 30)
            self.assertEqual(level["lastLate"], 12)
            self.assertEqual(level["terminalIntervals"], 12)
            self.assertEqual(report(run, plots=False), 0)
            output = run / "analysis/v1"
            page = (output / "index.html").read_text()
            self.assertNotIn("<script>", page)
            self.assertIn("&lt;script&gt;", page)
            self.assertEqual(report(run, plots=False, enforce=True), 5)
            self.assertEqual((output / "points.csv").read_bytes(),
                             (run / "analysis/v1-2/points.csv").read_bytes())
            with (step / "stamps.csv").open("a") as stream:
                stream.write("1,2,3")
            self.assertEqual(report(run, plots=False), 4)
            self.assertEqual(collect(run)["points"][0]["status"], "incomplete")
            self.assertGreater(int(ET.parse(run / "analysis/v1-3/junit.xml").getroot().get("failures")), 0)

    @unittest.skipUnless(find_spec("matplotlib") and find_spec("numpy"), "optional chart packages")
    def test_offline_figures(self):
        with tempfile.TemporaryDirectory() as temp:
            run = Path(temp) / "campaign"
            fake_campaign(run)
            self.assertEqual(report(run), 0)
            output = run / "analysis/v1"
            self.assertEqual(len(decode((output / "summary.json").read_bytes())["figures"]), 5)
            plots = output / "figures"
            self.assertIn("Post-draw FPS", (plots / "ramp.svg").read_text(encoding="utf-8"))
            with (plots / "ramp.png").open("rb") as stream:
                self.assertGreater(min(struct.unpack(">II", stream.read(24)[16:])), 600)
            with (plots / "timeline.csv").open() as stream:
                last = list(csv.DictReader(stream))[-1]
            self.assertEqual(last["actionIndex"], "12")
            self.assertGreater(int(last["gapNs"]), 30_000_000)


if __name__ == "__main__":
    unittest.main()
