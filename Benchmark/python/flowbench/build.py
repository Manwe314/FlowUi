"""One source consumer per toolchain and provider, with reproducible provenance."""

from contextlib import contextmanager
import os
from pathlib import Path
import platform
import shutil
import socket
import subprocess
import time

from .catalog import ROOT, canonical, decode, file_hash, require, sha256


def store_json(path, value):
    temp = path.with_suffix(path.suffix + ".tmp")
    temp.write_bytes(canonical(value) + b"\n")
    temp.replace(path)


def command(args, cwd=ROOT, timeout=10):
    try:
        result = subprocess.run(args, cwd=cwd, capture_output=True, timeout=timeout, check=True)
        return result.stdout.decode(errors="replace").strip()
    except (OSError, subprocess.SubprocessError):
        return None


def source_identity(source):
    revision = command(["git", "rev-parse", "HEAD"], source)
    changes = command(["git", "status", "--porcelain=v1", "--untracked-files=all"], source)
    files = {}
    if changes:
        for query in (
            ["diff", "HEAD", "--name-only"],
            ["ls-files", "--others", "--exclude-standard"],
        ):
            paths = subprocess.check_output(["git", *query, "-z"], cwd=source).split(b"\0")
            for name in paths:
                if name:
                    path = source / os.fsdecode(name)
                    files[os.fsdecode(name)] = file_hash(path) if path.is_file() else None
    return {
        "revision": revision,
        "dirty": None if changes is None else bool(changes),
        "dirtyDigest": sha256(canonical([changes, files])) if changes else None,
        "submodules": command(["git", "submodule", "status", "--recursive"], source),
    }


def read(path):
    try:
        return Path(path).read_text().strip()
    except OSError:
        return None


def machine():
    cpu = next(
        (
            line.split(":", 1)[1].strip()
            for line in (read("/proc/cpuinfo") or "").splitlines()
            if line.startswith("model name")
        ),
        platform.processor() or None,
    )
    memory = read("/proc/meminfo")
    displays = command(["xrandr", "--current"]) if os.getenv("DISPLAY") else None
    monitors = [line.split()[0] for line in (displays or "").splitlines() if " connected " in line]
    rates = [
        float(value.split("*")[0])
        for line in (displays or "").splitlines()
        for value in line.split()
        if "*" in value and value.split("*")[0].replace(".", "").isdigit()
    ]
    return {
        "system": platform.system(),
        "release": platform.release(),
        "architecture": platform.machine(),
        "python": platform.python_version(),
        "machine": sha256(platform.node().encode()),
        "cpu": cpu,
        "logicalCores": os.cpu_count(),
        "ramBytes": int(memory.split()[1]) * 1024 if memory else None,
        "powerPolicy": read("/sys/devices/system/cpu/cpu0/cpufreq/scaling_governor"),
        "monitor": monitors or None,
        "refreshHz": rates or None,
        "displayVerified": False,
        "session": os.getenv("XDG_SESSION_TYPE"),
        "compositor": os.getenv("XDG_CURRENT_DESKTOP"),
        "dpi": None,
        "gpu": command(["lspci", "-nn", "-d", "::0300"]),
        "driver": None,
        "adapterEvidence": "per-process level receipts",
    }


@contextmanager
def machine_lock():
    """Kernel releases the exclusive local lock on exit, even after a crash."""
    # CTest launches the same CLI recursively for the recording integration test.
    # Only synchronous descendants of the lock holder inherit this marker.
    if "FLOWUI_BENCH_LOCK_OWNER" in os.environ:
        yield
        return
    with socket.socket() as lock:
        try:
            lock.bind(("127.0.0.1", 47681))
            lock.listen(1)
        except OSError as error:
            raise ValueError(
                "this machine already has an active benchmark or port 47681 is busy"
            ) from error
        os.environ["FLOWUI_BENCH_LOCK_OWNER"] = str(os.getpid())
        try:
            yield
        finally:
            os.environ.pop("FLOWUI_BENCH_LOCK_OWNER", None)


def checked(args, directory, label, timeout=3600, environment=None):
    """Keep compiler and linker diagnostics out of the result stream."""
    start = time.perf_counter_ns()
    log = directory / (label + ".log")
    with log.open("wb") as stream:
        result = subprocess.run(
            args,
            cwd=directory,
            env=environment,
            timeout=timeout,
            stdout=stream,
            stderr=subprocess.STDOUT,
        )
    elapsed = time.perf_counter_ns() - start
    store_json(
        directory / (label + ".json"),
        {
            "schemaVersion": 1,
            "command": list(map(str, args)),
            "exitCode": result.returncode,
            "elapsedNs": elapsed,
        },
    )
    require(result.returncode == 0, f"{label} exited with {result.returncode}, see {log}")
    return elapsed


def build(catalog, profile_id, root, source, jobs, *, tests=False, extra=()):
    profile = catalog.profiles[profile_id]
    host = profile["host"]
    require(1 <= jobs <= 256, "invalid build parallelism")
    for marker in (
        "cmake/FlowUi.cmake",
        "external/plutosvg/plutovg/CMakeLists.txt",
        "external/msdf-atlas-gen/msdfgen/CMakeLists.txt",
    ):
        require((source / marker).is_file(), f"missing {marker}, initialize recursive submodules")
    for program in ("cmake", "ninja"):
        require(shutil.which(program), f"missing {program}")
    env = {
        key: os.getenv(key) for key in ("CC", "CXX", "CFLAGS", "CXXFLAGS", "LDFLAGS", "EM_CONFIG")
    }
    options = {key: profile[key] for key in ("host", "buildType", "cmake")}
    key = sha256(
        canonical(
            [
                str(source),
                str(ROOT),
                options,
                extra,
                env,
                command(["cmake", "--version"]),
                command(["ninja", "--version"]),
                command([os.environ.get("CXX", "c++"), "--version"]),
            ]
        )
    )
    directory = root / "builds" / (host + "-" + key[:16])
    directory.mkdir(parents=True, exist_ok=True)
    target = "flowui_bench_" + host
    configure = [
        "cmake",
        "-S",
        ROOT,
        "-B",
        directory,
        "-G",
        "Ninja",
        f"-DBENCH_FLOWUI_SOURCE={source}",
        f"-DBENCH_PROFILE_NAME={profile_id}",
        "-DBENCH_TESTS=ON",
        *extra,
    ]
    if host == "browser":
        require(shutil.which("emcmake"), "activate Emscripten before a browser build")
        configure.insert(0, "emcmake")
    print(f"Building {profile_id} in {directory}", flush=True)
    checked(configure, directory, "configure")
    checked(
        ["cmake", "--build", directory, "-j", str(jobs), "--target", "all" if tests else target],
        directory,
        "build",
    )
    if tests:
        checked(
            ["ctest", "--test-dir", directory, "--no-tests=error", "--output-on-failure"],
            directory,
            "ctest",
        )
    runner = Path((directory / f"runner-{profile['buildType']}.txt").read_text().strip())
    facts = decode((directory / "bin" / (target + "-build.json")).read_bytes())
    require(
        facts["binaryHash"] == file_hash(runner) and facts["host"] == host, "stale build record"
    )
    if host != "browser":
        capabilities = decode(
            subprocess.check_output([runner, "--list"], cwd=directory, timeout=30)
        )
        require(
            profile_id in capabilities["profiles"] and capabilities["cases"], "invalid registry"
        )
    return runner


def provenance(build):
    facts = build["facts"]
    source = Path(facts["flowUiSource"])
    commands = Path(facts["commands"])
    require(file_hash(commands) == facts["commandsHash"], "altered compiler command record")
    identity = source_identity(source)
    normalized = (
        commands.read_text()
        .replace(str(commands.parent), "<build>")
        .replace(str(source), "<source>")
    )
    build.update(
        source=identity,
        commandFingerprint=sha256(normalized.encode()),
        harnessDigest=sha256(
            canonical(
                {
                    str(path.relative_to(ROOT)): file_hash(path)
                    for path in ROOT.rglob("*")
                    if path.suffix in (".hpp", ".cpp", ".py", ".cmake", ".in")
                    and not any(part.startswith(".") for part in path.relative_to(ROOT).parts)
                }
            )
        ),
    )
    return build
