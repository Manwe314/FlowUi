"""Exercise the configuration resolver and reconcile observed setting combinations."""

from collections import Counter
from itertools import combinations, product
from pathlib import Path
import subprocess
import sys


FEATURES = ("BROWSER", "DEV_MODE", "FSELI", "ICON_MANAGER", "RUNTIME_FONT_BAKING",
            "BAKED_CHANGES", "VIEWPORT_INTEROP")
ADVANCED = ("INSTALL", "BUILD_FONT_BAKER", "AGENTIC_WORKFLOW", "DEV_CAPTURE_CLAY")
PROVIDERS = {"FONT_MSDF": "DistinctFontMsdfProvider", "ICON_RASTER": "DistinctIconRasterProvider"}
AXES = (*FEATURES, *ADVANCED, "BUILD_SHARED_LIBS", *PROVIDERS)
TRIPLES = (
    ("DEV_MODE", "DEV_CAPTURE_CLAY", "AGENTIC_WORKFLOW"),
    ("FSELI", "DEV_MODE", "ICON_MANAGER"),
    ("DEV_MODE", "AGENTIC_WORKFLOW", "BAKED_CHANGES"),
    ("BROWSER", "INSTALL", "BUILD_SHARED_LIBS"),
    ("BROWSER", "VIEWPORT_INTEROP", "BUILD_SHARED_LIBS"),
    ("BROWSER", "FSELI", "ICON_MANAGER"),
    ("ICON_MANAGER", "ICON_RASTER", "FSELI"),
    ("FONT_MSDF", "BUILD_FONT_BAKER", "RUNTIME_FONT_BAKING"),
)
GROUPS = (*combinations(AXES, 2), *TRIPLES)


def feasible(row):
    """Keep the test's legality rules independent of the CMake implementation."""
    return ((not row["DEV_MODE"] or row["FSELI"])
            and (row["DEV_MODE"] or not (row["AGENTIC_WORKFLOW"] or row["DEV_CAPTURE_CLAY"]))
            and (not row["BROWSER"] or not (row["INSTALL"] or row["BUILD_SHARED_LIBS"]
                                            or row["VIEWPORT_INTEROP"]))
            and (not row["ICON_RASTER"] or row["ICON_MANAGER"]))


def obligations(row):
    return frozenset(tuple((name, row[name]) for name in group) for group in GROUPS)


def select(candidates, required):
    # product() order breaks equal-gain ties independently of the Python hash seed.
    remaining = set(required)
    while remaining:
        row, covered = max(candidates, key=lambda item: len(remaining & item[1]))
        if not remaining.intersection(covered):
            raise RuntimeError(f"No candidate covers {sorted(remaining)}")
        remaining.difference_update(covered)
        yield row


def resolve(cmake, row):
    # Omit settings matching context-dependent defaults and request the others
    # using aliases so the observed values must come from the normalizer.
    defaults = dict.fromkeys(("BAKED_CHANGES", "VIEWPORT_INTEROP", "INSTALL", "BUILD_FONT_BAKER"),
                             not row["BROWSER"])
    defaults["DEV_CAPTURE_CLAY"] = row["DEV_MODE"]

    def request(names):
        return ";".join(name + (";yes" if row[name] else ";no")
                        for name in names if row[name] != defaults.get(name))

    command = [cmake, "-Dfeatures=" + request(FEATURES), "-Dadvanced=" + request(ADVANCED),
               "-DBUILD_SHARED_LIBS=" + ("ON" if row["BUILD_SHARED_LIBS"] else "OFF"),
               "-Dcustom_font=" + str(int(row["FONT_MSDF"])),
               "-Dcustom_icon=" + str(int(row["ICON_RASTER"])),
               "-P", str(Path(__file__).with_name("Resolve.cmake"))]
    result = subprocess.run(command, capture_output=True, text=True, timeout=15)
    if result.returncode:
        raise ValueError(f"resolver exited {result.returncode} {result.stderr}")
    values = {}
    for line in result.stdout.splitlines():
        if line.startswith("-- observed "):
            name, value = line[len("-- observed "):].split("=", 1)
            if name in values:
                raise ValueError(f"duplicate result {name}")
            values[name] = value
    if set(values) != {*AXES, "BUILD_TESTS"}:
        raise ValueError(f"unexpected result fields {sorted(values)}")
    if values.pop("BUILD_TESTS") != ("OFF" if row["BROWSER"] else "ON"):
        raise ValueError("wrong standalone test default")
    for name, provider in PROVIDERS.items():
        expected = f"{provider}.hpp|::FlowUi::test::{provider}"
        if values[name] not in ("|", expected):
            raise ValueError(f"invalid provider {name}={values[name]}")
        values[name] = "ON" if values[name] == expected else "OFF"
    if not set(values.values()) <= {"ON", "OFF"}:
        raise ValueError(f"unresolved options {values}")
    return {name: value == "ON" for name, value in values.items()}


def describe(items):
    return " ".join(f"{key}={int(value)}" for key, value in items)


def main(cmake):
    rows = (dict(zip(AXES, bits)) for bits in product((False, True), repeat=len(AXES)))
    candidates = [(row, obligations(row)) for row in rows if feasible(row)]
    required = set().union(*(covered for _, covered in candidates))
    observed = Counter()
    errors = []
    completed = 0
    for index, row in enumerate(select(candidates, required), 1):
        try:
            actual = resolve(cmake, row)
            if actual != row:
                raise ValueError(f"received {describe(actual.items())}")
        except (ValueError, subprocess.TimeoutExpired) as error:
            errors.append(f"row {index} requested {describe(row.items())} {error}")
            continue
        print(f"[event] settings.row {index} {describe(actual.items())}")
        completed += 1
        # Count only complete observations. A planned row cannot earn coverage.
        for group in GROUPS:
            observed[tuple((name, actual[name]) for name in group)] += 1
    for size, family in ((2, "pairs"), (3, "triples")):
        needed = {entry for entry in required if len(entry) == size}
        missing = needed.difference(observed)
        print(f"[event] settings.{family} covered={len(needed) - len(missing)}/{len(needed)} "
              f"rows={completed} feasible={len(candidates)}")
        errors.extend(f"uncovered {describe(entry)}" for entry in sorted(missing))
    if errors:
        raise SystemExit("\n".join(errors))
    print("[checkpoint] settings.matrix")


if __name__ == "__main__":
    main(sys.argv[1])
