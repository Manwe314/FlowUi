"""Freeze workload, host and protocol decisions before any timed process starts."""

from pathlib import Path
from .build import machine, store_json

from .catalog import ROOT, WORKLOADS, Catalog, canonical, check_loads, file_hash, require, sha256
from Protocols.sweeps import sweeps

SECOND = 1_000_000_000
COLUMNS = ("levelIndex", "load", "warmupFrames", "intervals", "deadlineNs", "phase", "durationNs")


def make_plan(
    catalog: Catalog,
    case_id: str,
    profile_id: str,
    protocol_id: str | None,
    loads: list[int] | None,
    build: dict | None = None,
    variant: str | None = None,
) -> dict:
    case = catalog.cases[case_id]
    profile = catalog.profiles[profile_id]
    host = profile["host"]
    if protocol_id is None:
        protocol_id = "recording" if host == "recording" else case["protocol"]
    protocol = catalog.protocols[protocol_id]
    if protocol_id == "diagnose" and host == "native":
        require(
            profile_id == "native-immediate" and case_id == "layout.tiles",
            "native diagnostic control uses immediate tiles",
        )
    limits = catalog.limits
    require(
        host in case["hosts"] and host in protocol["hosts"],
        f"{profile_id} does not support {case_id} with {protocol_id}",
    )
    if loads is None:
        require(
            protocol["sequence"] not in ("balanced", "selected", "timed"),
            "specify candidate loads with --loads",
        )
        loads = (
            [2073600, 8294400]
            if case_id == "gpu.pixels" and variant in ("tiles", "glyphs")
            else case["levels"]
        )
    check_loads(case, loads)

    workload = WORKLOADS[case_id]
    if "variants" in case:
        variant = variant or case["variants"][0]
        require(variant in case["variants"], "unsupported case variant")
        workload = workload.for_variant(variant)
    else:
        require(not variant, "this case has no variants")
    sources = {name: file_hash(ROOT / "Workloads" / name) for name in workload.SOURCES}
    family = {
        key: value for key, value in case.items() if key not in ("levels", "protocol", "hosts")
    }
    if variant:
        family["variant"] = variant
    family_hash = sha256(canonical({"case": family, "sources": sources}))
    if case_id == "list.scroll" and protocol_id != "smoke":
        protocol = {
            **protocol,
            "warmupFrames": 600,
            "intervals": 0 if protocol_id == "soak" else 1200 if protocol_id == "confirm" else 600,
        }
    if case_id == "image.stream" and protocol_id in ("survey", "confirm", "history", "pressure"):
        protocol = {
            **protocol,
            "warmupFrames": 64,
            "intervals": 1024 if protocol_id == "confirm" else 256,
        }
    if case_id in ("gpu.pixels", "image.capacity", "viewport.resize"):
        require(protocol_id in ("survey", "smoke", "confirm", "operations"), "use isolated levels")
        if protocol_id == "smoke":
            loads = loads[:2]
        protocol = {**protocol, "sequence": "isolated"}
        if case_id == "image.capacity":
            protocol = {**protocol, "warmupFrames": 4, "intervals": 12, "repeats": 1}
        elif case_id == "viewport.resize":
            protocol = {**protocol, "warmupFrames": 4, "intervals": max(loads), "repeats": 1}
    warmup = protocol["warmupFrames"]
    intervals = protocol["intervals"]
    duration = protocol.get("durationSeconds", 0)
    frames = 2 + warmup + 1 + intervals  # stabilize, warm, mark, sample
    deadline = (
        limits["readinessSeconds"]
        + duration
        + (frames + limits["minimumFps"] - 1) // limits["minimumFps"]
    )
    require(deadline <= 7200, "deadline exceeds runner limits")
    chunks = (duration + 9) // 10
    stamps = chunks * 32769 if chunks else intervals + 1
    processes, fixtures = [], {}
    count = 0
    for sequence in sweeps(loads, protocol, host, case["seed"]):
        require(len(sequence) <= 128, "runner supports at most 128 levels per process")
        count += len(sequence)
        require(count * deadline <= limits["campaignSeconds"], "campaign time budget exceeded")
        levels = []
        for index, (load, phase) in enumerate(sequence):
            key = str(load)
            if key not in fixtures:
                budget = workload.estimate(load, frames)
                require(budget["nodes"] <= 8192, "Clay node budget exceeded")
                if host == "recording":
                    require(
                        budget["recordingBytes"] <= limits["traceBytes"], "trace budget exceeded"
                    )
                raw = workload.fixture_bytes(load, case["seed"])
                fixtures[key] = {
                    "estimate": budget,
                    "fixtureHash": sha256(raw),
                    "levelHash": sha256(canonical([family_hash, load]) + raw),
                    "initialDigest": str(workload.expected_digest(load, case["seed"], 0)),
                }
            levels.append(
                {
                    "levelIndex": index,
                    "load": load,
                    "warmupFrames": warmup,
                    "intervals": load if case_id == "viewport.resize" else intervals,
                    "deadlineNs": deadline * SECOND,
                    "phase": phase,
                    "durationNs": duration * SECOND,
                    "levelHash": fixtures[key]["levelHash"],
                }
            )
        processes.append({"directory": f"processes/{len(processes):03d}", "levels": levels})

    retained = count * (stamps * 160 + (chunks + 1) * 8192) + len(processes) * 32768
    if case_id.startswith("image."):
        retained += len(processes) * 17 * 1024 * 1024
    require(retained <= limits["retainedBytes"], "output exceeds retained-byte budget")
    estimate = {
        "processes": len(processes),
        "levels": count,
        "nominalSecondsAt60Hz": count * (duration + frames / 60),
        "maximumSeconds": count * deadline,
        "retainedBytes": retained,
    }
    environment = machine()
    return {
        "schemaVersion": 1,
        "case": case,
        "variant": variant,
        "profile": profile_id,
        "settings": profile,
        "environment": environment,
        "environmentHash": sha256(canonical(environment)),
        "protocol": protocol_id,
        "policy": protocol,
        "limits": limits,
        "protocolHash": sha256(canonical([protocol, limits])),
        "familyHash": family_hash,
        "workloadSources": sources,
        "fixtures": fixtures,
        "build": build,
        "processes": processes,
        "estimate": estimate,
    }


def level_table(levels: list[dict]) -> bytes:
    rows = ["\t".join(COLUMNS)]
    rows.extend("\t".join(str(level[key]) for key in COLUMNS) for level in levels)
    return ("\n".join(rows) + "\n").encode("ascii")


def write_plan(output: Path, plan: dict) -> str:
    """Write an immutable campaign. Hash exactly the bytes passed to storage."""
    output.mkdir(parents=True, exist_ok=False)
    store_json(
        output / "environment.json",
        {
            "schemaVersion": 1,
            "machine": plan["environment"],
            "build": plan["build"],
            "environmentHash": plan["environmentHash"],
        },
    )
    payload = canonical(plan) + b"\n"
    for process in plan["processes"]:
        directory = output / process["directory"]
        directory.mkdir(parents=True, exist_ok=False)
        with (directory / "levels.tsv").open("xb") as stream:
            stream.write(level_table(process["levels"]))
    with (output / "plan.json").open("xb") as stream:
        stream.write(payload)
    return sha256(payload)
