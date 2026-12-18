"""Read the independent profile, workload and protocol declarations."""

from dataclasses import dataclass
import hashlib
import json
from pathlib import Path
import subprocess

from Workloads import scenes, tiles

ROOT = Path(__file__).resolve().parents[2]
PROFILE_PATH = ROOT / "Profiles" / "profiles.json"
WORKLOADS = {"layout.tiles": tiles, **{name: scenes.Scene(name) for name in scenes.CONTRACTS}}
HOSTS = {"native", "recording", "profile", "browser", "micro"}


def require(condition, message: str) -> None:
    if not condition:
        raise ValueError(message)


def canonical(document) -> bytes:
    return json.dumps(document, sort_keys=True, ensure_ascii=False, allow_nan=False,
                      separators=(",", ":")).encode("utf-8")


def sha256(data: bytes) -> str:
    return hashlib.sha256(data).hexdigest()


def file_hash(path: Path) -> str:
    digest = hashlib.sha256()
    with path.open("rb") as stream:
        for chunk in iter(lambda: stream.read(1024 * 1024), b""):
            digest.update(chunk)
    return digest.hexdigest()


def _unique(pairs):
    result = dict(pairs)
    require(len(pairs) == len(result), "duplicate JSON key")
    return result


def decode(data: bytes) -> dict:
    document = json.loads(data, object_pairs_hook=_unique)
    require(type(document) is dict and type(document.get("schemaVersion")) is int
            and document["schemaVersion"] == 1, "expected schemaVersion 1")
    canonical(document)  # Reject NaN and infinity anywhere in the input.
    return document


def fields(document, names: str) -> None:
    require(type(document) is dict and document.keys() == set(names.split()),
            f"expected fields {names}")


def integer(value, minimum=1, maximum=2**32 - 1) -> bool:
    return type(value) is int and minimum <= value <= maximum


def _hosts(names) -> None:
    require(type(names) is list and names and all(type(name) is str for name in names)
            and len(names) == len(set(names)) and set(names) <= HOSTS, "invalid host list")


def check_loads(case: dict, loads: list[int]) -> None:
    if case["id"] in ("gpu.pixels", "image.capacity"):
        allowed = scenes.PIXELS if case["id"] == "gpu.pixels" else (254, 255, 256)
        require(type(loads) is list and all(integer(value) and value in allowed for value in loads),
                "unsupported framebuffer extent or descriptor boundary")
    minimum = {"frame.empty": 0, "list.scroll": 320}.get(case["id"], 1)
    require(type(loads) is list and loads
            and all(integer(load, minimum, case["maximum"]) and load % case["axis"]["quantum"] == 0
                    for load in loads)
            and loads == sorted(set(loads)), "loads must be legal, unique and increasing")


def validate_case(case: dict) -> None:
    fields(case, "schemaVersion id revision hosts axis levels maximum seed surface parameters "
                 "schedule protocol checks" + (" variants" if case.get("id") in scenes.VARIANTS else ""))
    fields(case["surface"], "width height scale")
    fields(case["axis"], "name unit quantum")
    _hosts(case["hosts"])
    require(type(case["id"]) is str and case["id"] in WORKLOADS
            and case["schedule"] == "fixed_frames", "unsupported workload or schedule")
    require(integer(case["revision"]) and integer(case["seed"], 0)
            and integer(case["maximum"], 0) and integer(case["axis"]["quantum"]),
            "invalid revision, seed, maximum or quantum")
    surface = case["surface"]
    require(integer(surface["width"]) and integer(surface["height"])
            and type(surface["scale"]) in (int, float) and surface["scale"] > 0
            and type(case["parameters"]) is dict and all(integer(value)
                for value in case["parameters"].values()), "invalid geometry")
    WORKLOADS[case["id"]].check_manifest(case)
    check_loads(case, case["levels"])


def _validate_profile(profile: dict) -> None:
    fields(profile, "host buildType presentMode frameSlots validation debugUtilities cmake")
    require(type(profile["host"]) is str and profile["host"] in HOSTS
            and profile["buildType"] in ("Release", "RelWithDebInfo", "Debug")
            and profile["presentMode"] in ("default", "fifo", "immediate")
            and type(profile["cmake"]) is dict, "unsupported profile settings")
    defaults = profile["presentMode"] == "default"
    require(integer(profile["frameSlots"], 0 if defaults else 1, 0 if defaults else 8)
            and all((profile[key] is None if defaults else type(profile[key]) is bool)
                    for key in ("validation", "debugUtilities")), "invalid renderer configuration")


def _validate_protocol(protocol: dict) -> None:
    timed = protocol.get("sequence") == "timed"
    fields(protocol, "hosts sequence repeats warmupFrames intervals"
           + (" durationSeconds" if timed else ""))
    _hosts(protocol["hosts"])
    require(protocol["sequence"] in ("smoke", "ramp-recover", "isolated", "balanced",
                                     "history", "selected", "timed", "staircases")
            and integer(protocol["repeats"], 1, 100)
            and integer(protocol["warmupFrames"], 0, 120)
            and integer(protocol["intervals"], 0 if timed else 1, 0 if timed else 1200)
            and (not timed or integer(protocol["durationSeconds"], 1, 3600)),
            "invalid protocol settings")
    if "recording" in protocol["hosts"]:
        require(protocol["sequence"] in ("smoke", "isolated")
                and protocol["warmupFrames"] <= 8 and protocol["intervals"] <= 32,
                "recording requires isolated bounded batches")


@dataclass(frozen=True)
class Catalog:
    profiles: dict
    cases: dict
    protocols: dict
    limits: dict

    @classmethod
    def load(cls):
        profiles = decode(PROFILE_PATH.read_bytes())
        protocols = decode((ROOT / "Protocols" / "protocols.json").read_bytes())
        fields(profiles, "schemaVersion profiles")
        fields(protocols, "schemaVersion protocols limits")
        limits = protocols["limits"]
        fields(limits, "readinessSeconds noProgressSeconds minimumFps campaignSeconds "
                      "traceBytes retainedBytes")
        require(all(integer(value, 1, 2**63 - 1) for value in limits.values()), "invalid limits")
        for group, validator in ((profiles["profiles"], _validate_profile),
                                 (protocols["protocols"], _validate_protocol)):
            require(type(group) is dict and group and all(group), "missing catalog entries")
            for settings in group.values():
                validator(settings)

        cases = {}
        for path in sorted((ROOT / "Workloads").glob("*.json")):
            case = decode(path.read_bytes())
            validate_case(case)
            require(path.stem == case["id"] and type(case["protocol"]) is str
                    and case["protocol"] in protocols["protocols"], f"invalid declaration {path.name}")
            cases[case["id"]] = case
        require(cases.keys() == WORKLOADS.keys(), "missing workload declaration")
        return cls(profiles["profiles"], cases, protocols["protocols"], limits)


def probe(runner: Path, case: dict, profile_id: str, profiles: dict) -> dict:
    """Reconcile the selected executable with its build record and checked-in inputs."""
    capabilities = decode(subprocess.run([runner, "--list"], check=True, stdout=subprocess.PIPE,
                                         timeout=30).stdout)
    profile = profiles[profile_id]
    profiles_hash = file_hash(PROFILE_PATH)
    require(capabilities.get("host") == profile["host"]
            and capabilities.get("profilesHash") == profiles_hash
            and type(capabilities.get("profiles")) is list
            and profile_id in capabilities["profiles"], "runner profile mismatch, rebuild the host")
    cases = capabilities.get("cases")
    require(type(cases) is list and all(type(value) is dict for value in cases),
            "missing compiled workload list")
    matches = [item for item in cases if item.get("id") == case["id"]]
    expected = {"revision": case["revision"], "maximum": case["maximum"],
                "axis": case["axis"]["name"], "schedule": case["schedule"],
                "manifestHash": file_hash(ROOT / "Workloads" / (case["id"] + ".json"))}
    require(len(matches) == 1 and all(matches[0].get(key) == value for key, value in expected.items()),
            "runner workload mismatch, rebuild the host")
    facts = decode(runner.with_name(runner.stem + "-build.json").read_bytes())
    require(type(facts.get("profile")) is str and type(facts.get("runner")) is str,
            "missing runner build record")
    built = profiles.get(facts["profile"])
    binary_hash = file_hash(runner)
    source_hashes = {name: file_hash(ROOT / "Workloads" / name)
                     for name in WORKLOADS[case["id"]].SOURCES if name.endswith((".hpp", ".cpp"))}
    require(facts.get("host") == profile["host"] and facts.get("buildType") == profile["buildType"]
            and facts.get("profilesSha256") == profiles_hash
            and facts.get("binaryHash") == binary_hash
            and all(facts.get("workloadSourceHashes", {}).get(name) == digest
                    for name, digest in source_hashes.items())
            and Path(facts.get("runner", "")).name == runner.name
            and built and all(built[key] == profile[key] for key in ("host", "cmake", "buildType")),
            "incompatible runner build record")
    return {"binaryHash": binary_hash, "facts": facts, "capabilities": capabilities}
