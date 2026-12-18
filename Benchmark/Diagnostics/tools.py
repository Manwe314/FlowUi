"""Fixed journeys through developer tools, with one disposable native process per row."""
import csv
import os
from pathlib import Path
from statistics import median
import subprocess

from Analyzer.index import STYLE, row, table, text
from flowbench.build import provenance, store_json
from flowbench.catalog import Catalog, canonical, file_hash, probe, require, sha256
from flowbench.plan import level_table

CASES = {
    "dev.inspect": ([16, 64, 256, 512, 1024], ["inspect", "catalogue"]),
    "dev.theme": ([1, 8, 32, 64], ["changed", "unchanged"]),
    "dev.history": ([16, 64, 256, 512, 1024], ["timeline"])
}


def _run(directory, runner, mode, load, digest):
    directory.mkdir()
    operations = load if mode in ("changed", "unchanged") else 16
    level = dict(levelIndex=0, load=load, warmupFrames=4, intervals=operations,
                 deadlineNs=60_000_000_000, phase="isolated", durationNs=0)
    (directory / "level.tsv").write_bytes(level_table([level]))
    command = [runner, "--case", "layout.tiles", "--revision", "1", "--seed", "17",
               "--profile", "profile-balanced", "--levels-file", "level.tsv", "--output", "result",
               "--plan-hash", digest]
    with (directory / "runner.log").open("xb") as stream:
        subprocess.run(command, cwd=directory, env=dict(os.environ, FLOWUI_BENCH_TOOL=mode),
                       stdout=stream, stderr=subprocess.STDOUT, check=True, timeout=60)
    return summarize(directory, mode, load)


def summarize(directory, mode, load):
    operations = load if mode in ("changed", "unchanged") else 16
    path = directory / "journey.csv"
    with path.open(newline="") as stream:
        samples = [{key: int(value) for key, value in item.items()}
                   for item in csv.DictReader(stream, strict=True)]
    require(len(samples) == operations, "incomplete journey")
    previous = selected = 0
    for index, sample in enumerate(samples):
        if mode == "timeline":
            selected += int(index % 4 != 2)
        elif mode in ("inspect", "catalogue"):
            selected = index * (load - 1) // (operations - 1)
        else:
            selected = 8 if mode == "unchanged" else 12 + index % 5
        require(sample["selected"] == selected and sample["timeNs"] > previous
                and 0 < sample["buildNs"] <= sample["displayNs"], "wrong tool state or ordering")
        previous = sample["timeNs"]
    return {"actions": operations, "medianBuildMs": median(item["buildNs"] for item in samples) / 1e6,
            "medianPostDrawMs": median(item["displayNs"] for item in samples) / 1e6,
            "rebuilds": samples[-1]["rebuilds"] - samples[0]["rebuilds"],
            "sha256": file_hash(path)}


def journey(case_id: str, output: Path, runner: Path, loads: list[int] | None = None,
            variant: str | None = None) -> int:
    available, modes = CASES[case_id]
    if variant:
        require(variant in modes, "unsupported developer tool variant")
        modes = [variant]
    loads = loads if loads is not None else available
    require(loads and loads == sorted(set(loads)) and set(loads) <= set(available),
            "unsupported developer tool loads")
    runner = runner.resolve(strict=True)
    catalog = Catalog.load()
    build = provenance(probe(runner, catalog.cases["layout.tiles"], "profile-balanced", catalog.profiles))
    output.mkdir(parents=True)
    request = {"schemaVersion": 1, "case": case_id, "loads": loads, "modes": modes, "build": build}
    store_json(output / "journey.json", request)
    digest = sha256(canonical(request))
    results = []
    code = 0
    for mode in modes:
        for load in loads:
            directory = output / f"{mode}-{load}"
            item = {"schemaVersion": 1, "case": case_id, "variant": mode, "load": load,
                    "planHash": digest, "status": "complete"}
            try:
                item.update(_run(directory, runner, mode, load, digest))
            except (OSError, ValueError, KeyError, subprocess.SubprocessError, csv.Error) as error:
                item.update(status="invalid_work", reason=str(error))
                code = 4
            results.append(item)
            store_json(directory / "result.json", item)
            print(f"{mode} · {load} · {item['status']}")
    publish(output, case_id, results)
    return code


def publish(output, case_id, results):
    headings = ["Variant", "Load", "Actions", "Median build ms", "Median post-draw ms", "Status"]
    body = [f'<!doctype html><meta charset="utf-8"><title>{text(case_id)}</title><style>{STYLE}</style>',
            f'<main><small>FlowUi · developer tools</small><h1>{text(case_id)}</h1>',
            '<p>Each row starts a fresh process. Post-draw measures request to callback in the '
            'benchmark window. Timeline covers the command and layout engine with a selection label.</p>',
            table(headings, [row([f'<a href="{item["variant"]}-{item["load"]}/result.json">'
                                  f'{text(item["variant"])}</a>', *[text(item.get(key)) for key in
                                  ("load", "actions", "medianBuildMs", "medianPostDrawMs", "status")]])
                             for item in results]), '</main>']
    (output / "index.html").write_text("".join(body), encoding="utf-8")
