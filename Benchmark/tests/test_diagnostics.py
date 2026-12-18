"""Adversarial checks for capture identity, exclusive timings and the replay importer."""

import csv
import json
from pathlib import Path
import sys
import tempfile
import unittest

sys.dont_write_bytecode = True
ROOT = Path(__file__).resolve().parents[1]
sys.path[:0] = [str(ROOT), str(ROOT / "python")]

from Diagnostics.agentic import _deltas
from Diagnostics.evidence import cadence, inventory
from Diagnostics.timing import _gpu_span, _tree, timing
from flowbench.catalog import file_hash


class CaptureReaderTests(unittest.TestCase):
    def test_cpu_tree(self):
        parent = {"direct_child_ns": "125", "exclusive_ns": "275"}
        child = {"direct_child_ns": "0", "exclusive_ns": "125"}
        spans = {1: (0, 100, 400, 0, parent), 2: (1, 120, 125, 1, child)}
        self.assertEqual(_tree(spans, 0, True), ({1: 275, 2: 125}, 400))
        for broken in ({2: (1, 399, 125, 1, child)}, {2: (3, 120, 125, 1, child)},
                       {2: (1, 120, 125, 1, {**child, "exclusive_ns": "100"})},
                       {3: (1, 125, 125, 1, child)}):
            with self.assertRaises(ValueError):
                _tree({**spans, **broken}, 0, True)

    def test_cadence(self):
        sample = {"run_id": "test", "window_id": "1", "frame_slot": 0, "internal_window": False,
                  "submitted": True, "presented": True, "interrupted": False, "canceled": False,
                  "observer_activity": 0}
        frames = [dict(sample, window_frame=i, app_tick=i, begin_ns=i*10, present_ns=i*10+1)
                  for i in range(8)]
        frames[2]["observer_activity"] = 4
        frames[5]["submitted"] = False
        frames[-1]["window_frame"] = 99
        observed = cadence(frames[::-1])
        self.assertEqual(observed["elapsed_ns"], 20)
        self.assertEqual(observed["excluded_frames"], 2)
        self.assertEqual(observed["valid_intervals"], 2)
        self.assertEqual(observed["discontinuities"], 1)
        self.assertEqual(observed["p95_interval_ns"], 10)
        self.assertIsNone(cadence([frames[2]])["observed_fps"])
        with self.assertRaises(ValueError):
            cadence([*frames, {**frames[0], "window_id": "2"}])

    def test_gpu_queries(self):
        frame = {"submission": {"device_id": "1", "queue_id": "2", "serial": "3"}}
        sample = dict(device_identity="1", queue_identity="2", submission_serial="3",
                      timestamp_period_ns="2", timestamp_valid_bits="48", duration_ns="24",
                      start_tick="100", duration_ticks="12", calibration_id="0", depth="0",
                      parent_zone_index="4294967295")
        self.assertIsNone(_gpu_span(sample, frame)[2])
        for bad in ({"device_identity": "9"}, {"queue_identity": "3"}, {"submission_serial": "1"},
                    {"timestamp_period_ns": "nan"}, {"timestamp_valid_bits": "0"},
                    {"calibration_id": "2", "cpu_aligned_start_ns": "0"}):
            with self.assertRaises(ValueError):
                _gpu_span({**sample, **bad}, frame)

    def test_wrong_generation_duplicate_flags_and_truncation(self):
        declaration = dict(schema_version="1", capture_generation="5", record_kind="zone_descriptor",
                           zone_type_id="4", zone_name="work", zone_role="0")
        sample = {**declaration, "record_kind": "cpu_sample", "record_index": "1", "track": "1",
                  "app_tick": "6", "window_id": "1", "frame_number": "17", "scope": "frame",
                  "invocation_id": "1", "parent_invocation_id": "0", "start_ns": "2", "duration_ns": "1",
                  "depth": "0", "quality_flags": "1"}
        with tempfile.TemporaryDirectory() as folder:
            path = Path(folder) / "timing.csv"
            for bad, reason in (({"quality_flags": "32"}, "incomplete"),
                                ({"capture_generation": "2"}, "generation"),
                                ({"frame_number": "18"}, "misjoined"), ({}, "duplicate")):
                with path.open("w", newline="") as stream:
                    writer = csv.DictWriter(stream, fieldnames=sample.keys())
                    writer.writeheader()
                    writer.writerows([declaration, {**sample, **bad}, sample])
                with self.assertRaisesRegex(ValueError, reason):
                    timing(path, {(6, 1, 17): {}}, 5, {"4": "work"}, 1)
            path.write_text("schema_version,record_kind,capture_generation\n1,cpu_sample")
            with self.assertRaisesRegex(ValueError, "truncated"):
                timing(path, {(6, 1, 17): {}}, 5, {"4": "work"}, 1)

    def test_truncated_artifact(self):
        with tempfile.TemporaryDirectory() as folder:
            root = Path(folder)
            artifact = root / "timing.csv"
            artifact.write_bytes(b"abc")
            manifest = root / "manifest.json"
            manifest.write_text(json.dumps({"schema": "FlowUi.Agentic.Capture", "schema_version": "1.0",
                "status": "sealed", "capture_id": "test", "run_id": "run",
                "artifacts": [{"path": "timing.csv", "bytes": "3", "sha256": file_hash(artifact),
                               "artifact_id": "a"}]}))
            receipt = {"capture": "test", "instance": "run", "manifestHash": file_hash(manifest)}
            self.assertEqual(inventory(root, receipt)[1]["a"], artifact)
            artifact.write_bytes(b"a")
            with self.assertRaisesRegex(ValueError, "truncated"):
                inventory(root, receipt)

    def test_volume_and_unit_cost(self):
        first = dict(zone="work", role="work", track="1", scope="frame", zoneId="4", load=1,
                     nsPerFrame=20, callsPerFrame=2, nsPerCall=10)
        second = dict(first, load=10, nsPerFrame=60, callsPerFrame=4, nsPerCall=15)
        change = _deltas([first, second])[0]
        self.assertEqual((change["volumeNs"], change["perCallNs"], change["deltaNs"]), (20, 20, 40))


if __name__ == "__main__":
    unittest.main()
