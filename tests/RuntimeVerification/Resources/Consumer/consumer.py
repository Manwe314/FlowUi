"""Build application-owned inputs, then exercise the installed clients in isolation."""

import codecs
import hashlib
import os
from pathlib import Path
import re
import shutil
import struct
import subprocess
import sys
import tempfile
import zlib


def png(width):
    def chunk(kind, data):
        return (struct.pack(">I", len(data)) + kind + data
                + struct.pack(">I", zlib.crc32(kind + data)))

    return (b"\x89PNG\r\n\x1a\n"
            + chunk(b"IHDR", struct.pack(">IIBBBBB", width, 1, 8, 6, 0, 0, 0))
            + chunk(b"IDAT", zlib.compress(b"\0" + b"\x60\xb4\x5a\xff" * width))
            + chunk(b"IEND", b""))


def generate(pack, assets):
    for folder in ("fonts", "images", "icons"):
        (assets / folder).mkdir(parents=True, exist_ok=True)
    for name in ("Body", "BodyBold", "Italic", "BoldItalic"):
        shutil.copyfile(pack / "fonts/Inter.arfont", assets / "fonts" / (name + ".arfont"))
    (assets / "images/hero.png").write_bytes(png(2))
    (assets / "images/logo.png").write_bytes(png(1))
    (assets / "icons/check.svg").write_text(
        '<svg width="4" height="4"><rect width="4" height="4"/></svg>')
    (assets / "excluded.txt").write_text("The application excludes this file.")


def digests(directory):
    return {path.relative_to(directory): hashlib.sha256(path.read_bytes()).digest()
            for path in directory.rglob("*") if path.is_file()}


def check_trace(trace, case, installed_pack):
    # strace quotes non-ASCII path bytes in octal, including this fixture's moved prefix.
    phase = None
    launches = records = completed = 0
    shaders = []
    for line in trace.read_bytes().splitlines():
        if b'"trace.start"' in line:
            launches += 1
            records = 0
            phase = "startup"
        elif b'"trace.steady"' in line:
            if phase != "startup" or records != 1:
                raise RuntimeError(f"Expected one deployment record read, got {records}")
            phase = "steady"
        elif b'"trace.stop"' in line:
            if phase != "steady":
                raise RuntimeError("Missing steady-frame marker")
            phase = None
            completed += 1
        elif b'"trace.late"' in line:
            phase = "late"
        elif phase == "steady":
            if any(name in line for name in (b".flowui-roots", b"/proc/self/exe",
                                             b".spv", b".arfont", b".png", b".svg")):
                raise RuntimeError(f"Unexpected resource lookup in a steady frame: {line!r}")
        elif phase and b"O_RDONLY" in line:
            if b".flowui-roots" in line:
                if phase == "late":
                    raise RuntimeError("The new window reread the deployment record")
                records += 1
            if phase == "late" and b".spv" in line:
                quoted = re.search(rb'"((?:[^"\\]|\\.)*)"', line)
                shaders.append(Path(os.fsdecode(codecs.escape_decode(quoted[1])[0])))
    if case == "I06" and sorted(shaders) != sorted(installed_pack.glob("shaders/*.spv")):
        raise RuntimeError(f"Expected fresh shader reads from the prepared pack, got {shaders}")
    if case == "I09" and (launches != 10 or completed != launches):
        raise RuntimeError("Missing launch or steady-frame observations")


def verify(scenario, pack, assets, cmake, config, executable, asset_dir,
           pack_name, data_dir, library_dir, trace_tool):
    viewer = scenario == "I02"
    with tempfile.TemporaryDirectory(dir=Path.cwd()) as temporary:
        sandbox = Path(temporary)
        prefix = sandbox / "original prefix"
        subprocess.run([cmake, "--install", ".", "--config", config, "--prefix", prefix],
                       check=True)
        moved = sandbox / "relocated café"
        prefix.rename(moved)
        binary = moved / executable
        installed_assets = moved / asset_dir
        minimal = binary.parent if os.name == "nt" else moved / data_dir
        installed_pack = (minimal if viewer else installed_assets) / pack_name
        originals = digests(pack)
        if digests(installed_pack) != originals:
            raise RuntimeError("The installed pack differs from the SDK inventory")
        shipped = digests(assets)
        del shipped[Path("excluded.txt")]
        if (installed_assets / "excluded.txt").exists():
            raise RuntimeError("Application install filters were bypassed")
        record = Path(str(binary) + ".flowui-roots")
        if not viewer:
            entries = dict(line.split("=", 1) for line in record.read_text("utf-8").splitlines())
            for key, expected in (("assets", installed_assets), ("flowui", installed_pack)):
                relative = Path(entries[key])
                if relative.is_absolute() or not (record.parent / relative).samefile(expected):
                    raise RuntimeError(f"Incorrect deployed mapping for {key}")

        # Give each child a foreign working directory. Supply valid images of the wrong size.
        working = sandbox / "foreign"
        (working / "fonts").mkdir(parents=True)
        (working / "fonts/Inter.arfont").write_bytes(b"decoy")
        (working / "images").mkdir()
        (working / "images/hero.png").write_bytes(png(1))
        (working / "images/logo.png").write_bytes(png(2))
        env = os.environ.copy()
        env.pop("FLOWUI_RESOURCE_ROOT", None)
        loader = {"win32": "PATH", "darwin": "DYLD_LIBRARY_PATH"}.get(sys.platform, "LD_LIBRARY_PATH")
        env[loader] = os.pathsep.join(filter(None, (str(binary.parent), library_dir, env.get(loader))))
        # Write UTF-8 test expectations separately so Unicode paths survive Windows main().
        (working / "expected").write_text(f"{installed_pack}\n{installed_assets}\n{record}\n", "utf-8")

        def launch(case):
            if case in ("I06", "I09"):
                trace = sandbox / "files.trace"
                subprocess.run([trace_tool, "-f", "-qq", "-s", "4096", "-e", "trace=%file",
                                "-o", trace, binary, case], cwd=working, env=env,
                               check=True, timeout=200)
                check_trace(trace, case, installed_pack)
            else:
                subprocess.run([binary, case], cwd=working, env=env, check=True, timeout=30)

        # Only the disposable, generated assets may be moved. Leave the caller's SDK untouched.
        hidden = sandbox / "source-hidden"
        assets.rename(hidden)
        try:
            if scenario == "I05":
                shader = Path("shaders/flowui_ui_textured.frag.spv")
                (installed_assets / shader.parent).mkdir()
                shutil.copyfile(installed_pack / shader, installed_assets / shader)
                (installed_pack / shader).unlink()
                launch("missing")
                (installed_pack / shader).write_bytes(b"")
                launch("empty")
                (installed_pack / shader).write_bytes(b"bad")
                launch("truncated")
            else:
                launch(scenario)
                if digests(installed_pack) != originals:
                    raise RuntimeError("Framework files changed during the run")
                actual = digests(installed_assets)
                if any(actual.get(name) != digest for name, digest in shipped.items()):
                    raise RuntimeError("Application assets were missing or changed")
        finally:
            hidden.rename(assets)


if __name__ == "__main__":
    operation, source, application, *arguments = sys.argv[1:]
    if operation == "generate":
        generate(Path(source), Path(application))
    else:
        verify(operation, Path(source), Path(application), *arguments)

        print("[checkpoint]", operation)
