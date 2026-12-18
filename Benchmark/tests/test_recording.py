"""Exercise the actual CLI, C++ recording host and offline verifier together."""
import hashlib
import json
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
sys.path[:0] = [str(ROOT), str(ROOT / "python")]
from Analyzer.validate import validate_process

RUNNER = Path(sys.argv.pop(1)).resolve()


class RecordingIntegration(unittest.TestCase):
    def test_record_and_reject_corruption(self):
        with tempfile.TemporaryDirectory() as scratch:
            campaign = Path(scratch) / "record"
            subprocess.run([sys.executable, "-B", ROOT / "run.py", "run", "--runner", RUNNER,
                            "--profile", "recording", "--no-plots", "--loads", "63,4096", "--protocol", "smoke",
                            "--output", campaign], check=True, timeout=60)
            payload = (campaign / "plan.json").read_bytes()
            plan = json.loads(payload)
            digest = hashlib.sha256(payload).hexdigest()
            self.assertEqual(len(plan["processes"]), 2)
            process = plan["processes"][1]
            output = campaign / process["directory"] / "result"
            result = validate_process(output, process["levels"], digest, plan)
            self.assertEqual(result["levelsCompleted"], 1)
            level = output / "levels/0"
            receipt = json.loads((level / "level.json").read_bytes())
            self.assertEqual(receipt["load"], 4096)
            self.assertEqual(receipt["traceCount"], 19)
            stamps = level / "stamps.csv"
            rows = stamps.read_text().splitlines()
            self.assertEqual(len(rows), 14)
            for broken in (rows[:-1], [*rows[:-1], rows[-2]],
                           [*rows[:-1], rows[-1].replace(",4096", ",4095")]):
                stamps.write_text("\n".join(broken) + "\n")
                with self.assertRaises(ValueError):
                    validate_process(output, process["levels"], digest, plan)
            stamps.write_text("\n".join(rows) + "\n")
            receipt["actualDigest"] = "0"
            (level / "level.json").write_text(json.dumps(receipt))
            with self.assertRaises(ValueError):
                validate_process(output, process["levels"], digest, plan)

    def test_reject_unsafe_inputs_before_launch(self):
        with tempfile.TemporaryDirectory() as scratch:
            path = Path(scratch)
            output = path / "result"
            levels = path / "levels.tsv"
            args = [RUNNER, "--case", "layout.tiles", "--profile", "recording",
                    "--revision", "1", "--seed", "17", "--plan-hash", "0" * 64,
                    "--levels-file", levels, "--output", output]
            header = "levelIndex\tload\twarmupFrames\tintervals\tdeadlineNs\tphase\tdurationNs\n"
            valid = "0\t64\t4\t12\t34000000000\tisolated\t0\n"
            for bad in (valid.replace("64", "64x"), valid.replace("64", "4097"),
                        valid.replace("12", "33"), valid + valid, valid.replace("12", "-1")):
                levels.write_text(header + bad)
                self.assertEqual(subprocess.run(args, timeout=5).returncode, 2)
                self.assertFalse(output.exists())
            levels.write_text(header + valid)
            for option, value in (("--profile", "native-fifo"), ("--revision", "1x"),
                                  ("--plan-hash", "xyz"), ("--seed", "4294967296")):
                bad_args = args.copy()
                bad_args[bad_args.index(option) + 1] = value
                self.assertEqual(subprocess.run(bad_args, timeout=5).returncode, 2)
            self.assertFalse(output.exists())
            output.mkdir()
            self.assertEqual(subprocess.run(args, timeout=5).returncode, 2)
            self.assertEqual(list(output.iterdir()), [])


if __name__ == "__main__":
    unittest.main()
