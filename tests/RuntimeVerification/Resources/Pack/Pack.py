"""Verify the framework producer and installed metadata using isolated build trees."""

from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

case, cmake, work, current_pack = sys.argv[1:]
here = Path(__file__).resolve().parent
repo = here.parents[3]
modules = repo / "cmake"
font = "fonts/Inter.arfont"


def run(*arguments, error=None):
    command = [cmake, *map(str, arguments)]
    result = subprocess.run(command, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
    if error is None and result.returncode == 0:
        return
    if error and result.returncode and error in result.stdout:
        return
    raise RuntimeError(f"Unexpected result from {command}\n{result.stdout}")


def contents(directory):
    return {path.relative_to(directory).as_posix(): path.read_bytes()
            for path in directory.rglob("*") if path.is_file()}


def exercise(directory):
    source = directory / "source"
    build = directory / "build"
    prefix = directory / "installed"
    base = build / "flowui_resources/Debug"
    pack = base / "fixture pack"
    installed = prefix / "share/fixture pack"
    inputs = source / "module source"
    shader = inputs / "first"
    fixture_font = source / "assets" / font
    shutil.copytree(here / "Fixture", source)
    fixture_font.parent.mkdir(parents=True)
    fixture_font.write_bytes(b"fixture font")
    inputs.mkdir()
    shader.write_bytes(b"first")

    def configure(mode, *options, error=None):
        run("-S", source, "-B", build, "-G", "Ninja", "-DCMAKE_BUILD_TYPE=Debug",
            f"-Dmodules={modules.as_posix()}", f"-Dmode={mode}", *options, error=error)

    def verify(shaders):
        run("--build", build, "--target", "first_app", "second_app", "--parallel", 2)
        expected = {font: fixture_font.read_bytes()}
        expected.update({"shaders/" + name: data for name, data in shaders.items()})
        if not (contents(pack) == expected):
            raise AssertionError('contents(pack) == expected')
        if not ((base / 'inventory.txt').read_text().splitlines() == sorted(expected)):
            raise AssertionError("(base / 'inventory.txt').read_text().splitlines() == sorted(expected)")
        header = (build / "include/FlowUi/Private/ResourceInventory.hpp").read_text()
        if not ([line.strip().strip(',').strip('"') for line in header.splitlines() if line.strip().startswith('"')] == sorted(expected)):
            raise AssertionError('[line.strip().strip(\',\').strip(\'"\') for line in header.splitlines() if line.strip().startswith(\'"\')] == sorted(expected)')

    if case == "K05":
        arguments = "SHADER_DIRECTORY;module source;SHADER_TARGET;producer;SHADER_OUTPUTS;"
        for invalid, diagnostic in (
            ("SHADER_DIRECTORY;missing", "Missing SHADER_DIRECTORY"),
            ("SHADER_DIRECTORY;module source;SHADER_TARGET;producer", "require SHADER_DIRECTORY"),
            ("SHADER_DIRECTORY;module source;SHADER_OUTPUTS;first", "require SHADER_DIRECTORY"),
            (arguments.replace("producer", "unknown") + "first", "Missing SHADER_TARGET"),
            (arguments + "first;first", "Duplicate shader destination"),
            (arguments + "../escape", "outside SHADER_DIRECTORY"),
        ):
            configure("Invalid", f"-Dinvalid_arguments={invalid}", error=diagnostic)
        if not (not pack.exists()):
            raise AssertionError('not pack.exists()')
        return

    if case == "K04":
        configure("Generated")
        verify({"nested/module": b"first"})
        (build / "generated/nested/module").unlink()
        verify({"nested/module": b"first"})
        (pack / "shaders/nested/module").unlink()
        verify({"nested/module": b"first"})
        return

    configure("Source")
    verify({"first": b"first"})
    if case == "K02":
        configure("BuiltIn")
        verify({})
    elif case == "K03":
        nested = inputs / "ui" / "new module"
        nested.parent.mkdir()
        nested.write_bytes(b"\x00\x01\x02\n")
        verify({"first": b"first", "ui/new module": nested.read_bytes()})
    elif case == "K06":
        original = (pack / font).stat().st_mtime_ns
        shader.write_bytes(b"updated")
        verify({"first": b"updated"})
        if not ((pack / font).stat().st_mtime_ns == original):
            raise AssertionError('(pack / font).stat().st_mtime_ns == original')
        fixture_font.write_bytes(b"updated font")
        verify({"first": b"updated"})
        shader.rename(inputs / "new")
        verify({"new": b"updated"})
        (inputs / "new").unlink()
        verify({})
    elif case == "K07":
        tracked = (shader, fixture_font, pack / font, pack / "shaders/first",
                   base / "inventory.txt", base / "stage.stamp")
        before = [path.stat().st_mtime_ns for path in tracked]
        verify({"first": b"first"})
        if not ([path.stat().st_mtime_ns for path in tracked] == before):
            raise AssertionError('[path.stat().st_mtime_ns for path in tracked] == before')
    elif case == "K08":
        run("--install", build, "--prefix", prefix)
        moved = prefix.rename(directory / "moved")
        source.rename(directory / "old-source")
        build.rename(directory / "old-build")
        run("-S", here / "Fixture", "-B", build, "-G", "Ninja", "-DCONSUMER=ON",
            f"-DFlowUi_DIR={(moved / 'cmake').as_posix()}")
        metadata = {key: (build / (key + ".txt")).read_text()
                    for key in ("DIRECTORY", "SUBDIRECTORY", "FILES", "INVENTORY")}
        if not (metadata['SUBDIRECTORY'] == 'fixture pack'):
            raise AssertionError("metadata['SUBDIRECTORY'] == 'fixture pack'")
        if not (Path(metadata['DIRECTORY']) == moved / 'share/fixture pack'):
            raise AssertionError("Path(metadata['DIRECTORY']) == moved / 'share/fixture pack'")
        if not (metadata['FILES'].split(';') == [font, 'shaders/first']):
            raise AssertionError("metadata['FILES'].split(';') == [font, 'shaders/first']")
        if not (Path(metadata['INVENTORY']).read_text().splitlines() == [font, 'shaders/first']):
            raise AssertionError("Path(metadata['INVENTORY']).read_text().splitlines() == [font, 'shaders/first']")
    elif case == "K09":
        run("--install", build, "--prefix", prefix)
        (installed / "user-file").write_bytes(b"retained")
        shader.unlink()
        verify({})
        run("--install", build, "--prefix", prefix)
        if not (contents(installed) == {font: b'fixture font', 'user-file': b'retained'}):
            raise AssertionError("contents(installed) == {font: b'fixture font', 'user-file': b'retained'}")
        legacy = directory / "legacy"
        run(f"-DSOURCE_DIRECTORY={pack}", f"-DDESTINATION_DIRECTORY={legacy}",
            "-P", modules / "FlowUiStagePack.cmake")
        if not (contents(legacy) == contents(pack)):
            raise AssertionError('contents(legacy) == contents(pack)')
        (pack / font).unlink()
        run("--install", build, "--prefix", prefix, error="Missing or invalid FlowUi resource")
        if not ((installed / font).read_bytes() == b'fixture font'):
            raise AssertionError("(installed / font).read_bytes() == b'fixture font'")
    else:
        raise ValueError(case)


if case == "K01":
    files = contents(Path(current_pack))
    shaders = {f"shaders/flowui_ui_{kind}.{stage}.spv"
               for kind in ("solid", "msdf", "textured") for stage in ("vert", "frag")}
    if not (set(files) == shaders | {font}):
        raise AssertionError('set(files) == shaders | {font}')
    if not (all((files[name] and len(files[name]) % 4 == 0 for name in shaders))):
        raise AssertionError('all((files[name] and len(files[name]) % 4 == 0 for name in shaders))')
    if not (files[font] == (repo / 'assets' / font).read_bytes()):
        raise AssertionError("files[font] == (repo / 'assets' / font).read_bytes()")
else:
    with tempfile.TemporaryDirectory(dir=work, prefix=case + " ") as scratch:
        exercise(Path(scratch))

print("[checkpoint]", case)
