"""Fresh-process first-use and same-window reuse of fonts and SVG textures."""
import csv
import os
from pathlib import Path
from statistics import median
import subprocess

from Analyzer.index import STYLE, row, table, text
from flowbench.build import provenance, store_json
from flowbench.catalog import Catalog, canonical, file_hash, probe, require, sha256
from flowbench.plan import level_table

CASES = {"font.first": (["cold", "reuse"], [8, 16, 32, 64, 128]),
         "icon.raster": (["16px", "48px"], [1, 4, 8, 16, 32, 64])}


def _run(directory, runner, mode, load, digest, profile):
    directory.mkdir()
    level = dict(levelIndex=0, load=load, warmupFrames=0, intervals=16,
                 deadlineNs=60_000_000_000, phase="isolated", durationNs=0)
    (directory / "level.tsv").write_bytes(level_table([level]))
    command = [runner, "--case", "layout.tiles", "--revision", "1", "--seed", "17",
               "--profile", profile, "--levels-file", "level.tsv", "--output", "result",
               "--plan-hash", digest]
    with (directory / "runner.log").open("xb") as stream:
        subprocess.run(command, cwd=directory, env=dict(os.environ, FLOWUI_BENCH_ASSET=mode),
                       stdout=stream, stderr=subprocess.STDOUT, check=True, timeout=60)
    return summarize(directory, mode, load)


def summarize(directory, mode, load):
    path = directory / "operations.csv"
    with path.open(newline="") as stream:
        samples = [{key: int(value) for key, value in item.items()}
                   for item in csv.DictReader(stream, strict=True)]
    require(len(samples) == 17 and len({sample["bindingOrEntries"] for sample in samples}) == 1,
            "incomplete first use or changed publication")
    previous = 0
    size = int(mode[:-2]) if mode.endswith("px") else 0
    for sample in samples:
        require(sample["completedUnits"] == load and sample["submissionSerial"] > previous
                and 0 < sample["buildNs"] <= sample["postDrawNs"]
                and sample["payloadBytes"] == load * 4 * size**2
                and (not size or sample["bindingOrEntries"] == load),
                "incorrect resource count, extent or submission")
        previous = sample["submissionSerial"]
    first = samples[0]["postDrawNs"] / 1e6
    reused = median(item["postDrawNs"] for item in samples[1:]) / 1e6
    return {"preparationMs": samples[0]["prepareNs"]/1e6, "firstMs": first,
            "medianReuseMs": reused, "primaryMs": reused if mode == "reuse" else first,
            "payloadBytes": samples[0]["payloadBytes"] if size else None,
            "sha256": file_hash(path)}


def run(output: Path, runner: Path, name: str, variant: str | None, loads: list[int],
        profile="native-immediate") -> int:
    """Capture each level in a fresh native process with sixteen subsequent reuses."""
    variants, approved = CASES[name]
    if variant:
        require(variant in variants, "unsupported resource variant")
        variants = [variant]
    require(loads and loads == sorted(set(loads)) and set(loads) <= set(approved),
            "unsupported first-use levels")
    runner = runner.resolve(strict=True)
    catalog = Catalog.load()
    build = provenance(probe(runner, catalog.cases["layout.tiles"], profile, catalog.profiles))
    output.mkdir(parents=True)
    request = {"schemaVersion": 1, "case": name, "loads": loads, "variants": variants,
               "profile": profile, "build": build}
    store_json(output / "resources.json", request)
    digest = sha256(canonical(request))
    results = []
    code = 0
    for mode in variants:
        for load in loads:
            directory = output / f"{mode}-{load}"
            item = {"schemaVersion": 1, "case": name, "variant": mode, "load": load,
                    "planHash": digest, "status": "complete"}
            try:
                item.update(_run(directory, runner, mode, load, digest, profile))
            except (OSError, ValueError, KeyError, subprocess.SubprocessError, csv.Error) as error:
                item.update(status="invalid_work", reason=str(error))
                code = 4
            results.append(item)
            store_json(directory / "result.json", item)
            print(f"{mode} · {load} · {item['status']}")
    publish(output, name, results)
    return code


def publish(output, name, results):
    headings = ["Variant", "Load", "Prepare ms", "First ms", "Median reuse ms", "RGBA bytes", "Status"]
    body = [f'<!doctype html><meta charset="utf-8"><title>{text(name)}</title><style>{STYLE}</style>',
            f'<main><small>FlowUi · first use</small><h1>{text(name)}</h1>',
            '<p>Each row starts a fresh process. Times run from the start of UI construction to the '
            'post-draw callback. Reuse covers the next sixteen submissions. RGBA bytes describe '
            'the unpadded source payload. The default face is already loaded at application startup.</p>',
            table(headings, [row([f'<a href="{item["variant"]}-{item["load"]}/result.json">'
                                  f'{text(item["variant"])}</a>', *[text(item.get(key)) for key in
                                  ("load", "preparationMs", "firstMs", "medianReuseMs", "payloadBytes", "status")]])
                             for item in results]), '</main>']
    (output / "index.html").write_text("".join(body), encoding="utf-8")
