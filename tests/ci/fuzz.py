"""Keep generated inputs and minimized failures separate from the seed corpus."""
import os
from pathlib import Path
import re
import subprocess
import sys
import tempfile


def explore(program, seeds, family):
    root = Path(os.environ.get("FLOWUI_FUZZ_EVIDENCE", tempfile.gettempdir()))
    work = Path(tempfile.mkdtemp(prefix=family + "-", dir=root))
    corpus = work / "inputs"
    corpus.mkdir()
    if not (seeds / "plan.json").is_file():
        raise ValueError("Missing deterministic corpus")
    result = subprocess.run([program, "-runs=10000", "-max_len=4096", "-seed=17", corpus, seeds],
                            cwd=work, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                            text=True, errors="replace", timeout=270)
    print(result.stdout)
    if result.returncode or not re.search(r"^Done 10000 runs in ", result.stdout, re.M):
        raise RuntimeError(f"Incomplete {family} fuzz campaign")
    print("[checkpoint]", family)


if __name__ == "__main__":
    explore(Path(sys.argv[1]), Path(sys.argv[2]), sys.argv[3])
