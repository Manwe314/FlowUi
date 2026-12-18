"""Move the deployed editor and its pack, then restart it from a foreign directory."""

import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile


def verify(program, pack, library, arguments):
    with tempfile.TemporaryDirectory(prefix="FlowUi deployment ") as folder:
        temporary = Path(folder)
        original = temporary / "original"
        binary = original / "bin"
        binary.mkdir(parents=True)
        shutil.copy2(program, binary)
        shutil.copytree(pack, original / "share" / pack.name)
        if ".so" in library.suffixes:
            # Include the SDK's versioned renderer and font dependencies as well.
            for dependency in library.parent.glob("*.so*"):
                if dependency.is_file():
                    shutil.copy2(dependency, binary)
        moved = original.rename(temporary / "moved editor")
        foreign = temporary / "unrelated working directory"
        foreign.mkdir()
        environment = dict(os.environ, LD_LIBRARY_PATH=str(moved / "bin"))
        subprocess.run([moved / "bin" / program.name, *arguments], cwd=foreign,
                       env=environment, timeout=25, check=True)
        if any(foreign.iterdir()):
            raise RuntimeError("The editor left state in the foreign directory")
    print("[checkpoint] relocated")


if __name__ == "__main__":
    verify(*(Path(value) for value in sys.argv[1:4]), sys.argv[4:])
