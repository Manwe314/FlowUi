"""Read canonical RGB PPM captures, compare all pixels and enforce protected regions."""
from __future__ import annotations

import argparse
import hashlib
import math
import json
from pathlib import Path
import tempfile


def rgb(path: Path, width: int, height: int) -> bytes:
    header = f"P6\n{width} {height}\n255\n".encode()
    encoded = path.read_bytes()
    if not encoded.startswith(header) or len(encoded) != len(header) + 3 * width * height:
        raise ValueError(f"{path.name} has an unexpected size, encoding or payload length")
    return encoded[len(header):]


def compare(actual: bytes, reference: bytes, width: int, height: int,
            rules: dict, output: Path) -> None:
    if min(width, height) <= 0 or len(actual) != 3 * width * height or len(reference) != len(actual):
        raise ValueError("RGB payload dimensions disagree")
    if len(rules) < 2 or rules.get("window", {}).get("rect") != [0, 0, width, height]:
        raise ValueError("A full window and at least one protected region are required")
    diff = bytes(abs(first - second) for first, second in zip(actual, reference))
    report = {}
    failed = []
    for name, rule in rules.items():
        left, top, region_width, region_height = rule["rect"]
        tolerance, budget = rule["max_channel_error"], rule["max_changed_fraction"]
        if not (0 <= left < left + region_width <= width and
                0 <= top < top + region_height <= height and
                0 <= tolerance < 255 and 0 <= budget < 1):
            raise ValueError(f"{name} has invalid bounds or tolerance")
        changed = 0
        bounds = [width, height, -1, -1]
        for row in range(top, top + region_height):
            for column in range(left, left + region_width):
                index = 3 * (row * width + column)
                if max(diff[index:index + 3]) > tolerance:
                    changed += 1
                    bounds = [min(bounds[0], column), min(bounds[1], row),
                              max(bounds[2], column), max(bounds[3], row)]
        fraction = changed / (region_width * region_height)
        report[name] = {"changed": changed, "fraction": fraction, "bounds": bounds if changed else None}
        if fraction > budget:
            failed.append(name)
    output.with_suffix(".comparison.json").write_text(json.dumps(report, indent=2))
    if failed:
        output.with_suffix(".diff.ppm").write_bytes(f"P6\n{width} {height}\n255\n".encode() + diff)
        raise AssertionError(f"Image regression in {failed}: {report}")


def check_capture(path: Path, image: dict, tree: dict, baseline: Path | None) -> None:
    width, height = image["width"], image["height"]
    actual = rgb(path, width, height)
    if actual == actual[:3] * (width * height):
        raise AssertionError(f"Blank capture {path.name}")
    if not tree["complete"] or tree["truncated"] or int(image["submission"]["serial"]) <= 0:
        raise AssertionError(f"Incomplete tree or submission for {path.name}")
    # Locate text through a stable identity. Geometry is absent in Flow-only builds.
    suffix = "editor.body" if path.stem == "records-visual" else "/tab-catalogue"
    matches = [node for node in tree["flow_nodes"] if node["debug_name"].endswith(suffix)]
    if len(matches) != 1:
        raise AssertionError(f"Expected exactly one {suffix} node in {path.name}")
    if tree.get("clay_nodes"):
        bounds = tree["clay_nodes"][matches[0]["clay_root"]]["bounds"]
        scale_x = image["crop"]["logical_to_physical_scale_x"]
        scale_y = image["crop"]["logical_to_physical_scale_y"]
        left = math.ceil((bounds["x"] + 6) * scale_x)
        top = math.ceil((bounds["y"] + 6) * scale_y)
        right = math.floor((bounds["x"] + bounds["width"] - 6) * scale_x)
        bottom = math.floor((bounds["y"] + bounds["height"] - 6) * scale_y)
        if not (0 <= left < right <= width and 0 <= top < bottom <= height):
            raise AssertionError(f"Clipped {suffix} in {path.name}")
        colors = {actual[3 * index:3 * index + 3] for row in range(top, bottom)
                  for index in range(row * width + left, row * width + right)}
        if len(colors) < 3:
            raise AssertionError(f"Missing text in {suffix} of {path.name}")
    elif tree.get("clay_status") != "disabled":
        raise AssertionError("Missing Clay evidence without a declared Flow-only build")
    if baseline is None:
        return
    entry = json.loads((baseline / "references.json").read_text())[path.stem]
    if entry["environment"] != environment(image):
        raise ValueError(f"{path.name} was captured in a different environment")
    reference = rgb(baseline / path.name, width, height)
    if entry["revision"] != 1 or hashlib.sha256(reference).hexdigest() != entry["rgb_sha256"]:
        raise ValueError(f"Missing or unreviewed baseline for {path.name}")
    compare(actual, reference, width, height, entry["regions"], path)


def verify_comparator() -> None:
    """A permissive window tolerance must never conceal a protected one-pixel error."""
    rules = {
        "window": {"rect": [0, 0, 8, 2], "max_channel_error": 3, "max_changed_fraction": .2},
        "glyph": {"rect": [0, 0, 4, 2], "max_channel_error": 0, "max_changed_fraction": 0},
        "icon": {"rect": [4, 0, 4, 2], "max_channel_error": 0, "max_changed_fraction": 0},
    }
    reference = bytes((0, 0, 0, 255, 255, 255, 0, 0, 0, 0, 0, 0,
                       32, 96, 160, 32, 96, 160, 0, 0, 0, 0, 0, 0)) * 2
    with tempfile.TemporaryDirectory() as temporary:
        path = Path(temporary) / "capture.ppm"
        compare(reference, reference, 8, 2, rules, path)
        for name, altered in [
            ("glyph", bytes(6) + reference[6:]),
            ("icon", reference[:12] + bytes((31, 96, 161)) + reference[15:]),
            ("window", bytes(48)),
            ("window", reference[3:] + reference[:3]),
        ]:
            try:
                compare(altered, reference, 8, 2, rules, path)
            except AssertionError as error:
                report = json.loads(path.with_suffix(".comparison.json").read_text())
                if (f"'{name}'" not in str(error).split(":", 1)[0] or not report[name]["changed"]
                        or not path.with_suffix(".diff.ppm").is_file()):
                    raise
            else:
                raise AssertionError(f"Uncaught corruption in {name}")
        for broken in ({"window":rules["window"]}, {**rules,"glyph":{**rules["glyph"],"rect":[0,0,9,2]}}):
            try:
                compare(reference, reference, 8, 2, broken, path)
            except ValueError:
                continue
            raise AssertionError("Invalid reference regions were accepted")
    print("[checkpoint] visual")


def environment(image: dict) -> dict:
    return {key: image[key] for key in ("source_color_space", "source_pixel_format", "crop", "theme_revision")}


def calibrate(runs: list[Path], destination: Path) -> None:
    """Prepare a separate candidate for review. Never update an approved reference."""
    if len(set(run.resolve(strict=True) for run in runs)) < 2:
        raise ValueError("Provide at least two distinct successful verification runs")
    width, height = 1100, 720
    protected = {
        "records-visual": {"body": [498, 392, 378, 228], "activate": [22, 91, 100, 26]},
        "developer-visual": {"catalogue": [520, 50, 91, 28], "inspect": [5, 50, 75, 28]},
    }
    destination.mkdir(parents=True, exist_ok=False)
    candidates = {}
    for case, regions in protected.items():
        measurements = []
        captures = []
        identities = set()
        for directory in runs:
            report = json.loads((directory / "visual-report.json").read_text())
            if report["verdict"] != "pass" or not report["cleanup"]["completed"]:
                raise ValueError(f"Unverified capture in {directory}")
            selected, = (item for item in report["cases"] if item["case_id"] == case)
            image = selected["checkpoints"][0]["image"]
            identities.add(image["run_id"])
            measurements.append(environment(image))
            captures.append(rgb(directory / f"{case}.ppm", width, height))
        if len(identities) != len(runs) or any(entry != measurements[0] for entry in measurements):
            raise ValueError(f"Expected independent runs from one rendering environment for {case}")
        reference = captures[0]
        if reference == reference[:3] * (width * height):
            raise ValueError(f"Blank calibration image for {case}")
        rules = {name: {"rect": rect, "max_channel_error": 0, "max_changed_fraction": 0}
                 for name, rect in regions.items()}
        # Keep each protected interior exact. Only estimate variation outside those regions.
        rules["window"] = {"rect":[0,0,width,height], "max_channel_error":0, "max_changed_fraction":0.005}
        noise = []
        for index, observed in enumerate(captures[1:], 1):
            output = destination / f"{case}-{index}.ppm"
            compare(observed, reference, width, height, rules, output)
            noise.append(json.loads(output.with_suffix(".comparison.json").read_text())["window"]["fraction"])
        rules["window"]["max_changed_fraction"] = max(noise)
        candidates[case] = {"revision":1, "environment": measurements[0], "regions": rules,
                            "rgb_sha256":hashlib.sha256(reference).hexdigest()}
        (destination / f"{case}.ppm").write_bytes((runs[0] / f"{case}.ppm").read_bytes())
    (destination / "candidates.json").write_text(json.dumps(candidates,indent=2) + "\n")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--calibrate", nargs="+", type=Path)
    parser.add_argument("--output", type=Path)
    options = parser.parse_args()
    if options.calibrate and options.output:
        calibrate(options.calibrate, options.output)
    elif options.calibrate or options.output:
        parser.error("--calibrate and --output must be supplied together")
    else:
        verify_comparator()
