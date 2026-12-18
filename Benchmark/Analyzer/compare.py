"""Frozen-harness cost comparisons. Only randomized sessions support a paired verdict."""

from copy import deepcopy
import csv
from pathlib import Path
import random
from statistics import median

from flowbench.build import build, store_json
from flowbench.campaign import campaign_plan, launch
from flowbench.catalog import canonical, decode, file_hash, require, sha256
from .index import STYLE, row, table, text
from .report import collect, DEVICE


def decision(pairs, seed):
    """Resample whole paired differences, never individual frames."""
    require(
        len(pairs) == 20 and all(before > 0 and after > 0 for before, after in pairs),
        "twenty valid pairs are required",
    )
    rng = random.Random(seed)
    differences = [after - before for before, after in pairs]
    estimates = sorted(median(rng.choices(differences, k=20)) for _ in range(10000))
    low, high = estimates[249], estimates[9749]
    tolerance = max(0.2, 0.05 * median(before for before, _ in pairs))
    status = (
        "regression"
        if low > tolerance
        else "within_allowance" if high < tolerance else "inconclusive"
    )
    return dict(
        interval95Ms=[low, high],
        medianDeltaMs=median(differences),
        allowanceMs=tolerance,
        medianPercent=median(100 * (after - before) / before for before, after in pairs),
        status=status,
    )


def compatible(base, candidate):
    require(base.get("observer") == candidate.get("observer"), "different observer controls")
    for key in (
        "familyHash",
        "environmentHash",
        "profile",
        "settings",
        "protocolHash",
        "processes",
    ):
        require(base[key] == candidate[key], f"comparison mismatch in {key}")
    for key in ("harnessDigest", "commandFingerprint"):
        require(
            base["build"].get(key) and base["build"][key] == candidate["build"].get(key),
            f"comparison needs matching {key}",
        )
    for key in ("compiler", "compilerVersion", "buildType", "configSha256", "features", "linkage"):
        require(
            base["build"]["facts"][key] == candidate["build"]["facts"][key],
            f"build mismatch in {key}",
        )


def publish(output, data, plots=False):
    store_json(output / "comparison.json", data)
    body = [
        '<!doctype html><meta charset="utf-8"><title>FlowUi comparison</title>',
        f'<style>{STYLE}</style><main><small>FlowUi · {text(data["status"])}</small>',
        "<h1>Change in p95 frame time</h1><p>Positive changes indicate higher cost in the candidate.</p>",
        '<p><a href="comparison.json">Decision and raw numbers</a></p>',
    ]
    rows = data.get("rows", [])
    if "samples" in data:
        rows = [
            dict(
                pair=index + 1,
                order=data["order"][index],
                referenceP95Ms=item["A"]["p95Ms"],
                candidateP95Ms=item["B"]["p95Ms"],
                deltaP95Ms=item["B"]["p95Ms"] - item["A"]["p95Ms"],
                referenceLate=item["A"]["late"],
                candidateLate=item["B"]["late"],
            )
            for index, item in enumerate(data["samples"])
        ]
        low, high = data["interval95Ms"]
        body.append(
            f'<section><strong>{text(data["medianDeltaMs"])} ms</strong> median change '
            f'({text(data["medianPercent"])}%). 95% interval {text(low)} to {text(high)} ms. '
            f'Allowance {text(data["allowanceMs"])} ms.</section>'
        )
        if not data["cleanSources"]:
            body.append(
                '<p class="warn">Provisional result. Source checkouts have uncommitted changes or unknown revision state.</p>'
            )
    if data.get("reason") or data.get("failure"):
        body.append(f'<p>{text(data.get("reason",data.get("failure")))}</p>')
    if rows:
        columns = list(dict.fromkeys(key for item in rows for key in item))
        with (output / "comparison.csv").open("w", newline="", encoding="utf-8") as stream:
            writer = csv.DictWriter(stream, fieldnames=columns)
            writer.writeheader()
            writer.writerows(rows)
        if plots:
            import matplotlib

            matplotlib.use("Agg")
            from matplotlib import pyplot

            figure, axis = pyplot.subplots(figsize=(10, 4), layout="constrained")
            axis.axhline(0, color="#536e80", linewidth=1)
            if "allowanceMs" in data:
                axis.axhline(
                    data["allowanceMs"], color="#982043", linestyle="--", label="Allowance"
                )
            for label in sorted({item.get("phase", item.get("order")) for item in rows}):
                points = [
                    (index + 1, item["deltaP95Ms"])
                    for index, item in enumerate(rows)
                    if item.get("phase", item.get("order")) == label
                    and item["deltaP95Ms"] is not None
                ]
                if points:
                    axis.scatter(*zip(*points), label=label)
            axis.set(
                xlabel="Pair" if "samples" in data else "Planned visit",
                ylabel="Candidate − reference p95 (ms)",
            )
            if axis.collections:
                axis.legend()
            for suffix in ("svg", "png"):
                figure.savefig(output / f"comparison.{suffix}")
            pyplot.close(figure)
            body.append(
                '<figure><a href="comparison.svg"><img src="comparison.png" alt="Change in p95 by visit"></a></figure>'
            )
        body.append('<p><a href="comparison.csv">Download table</a></p>')
        body.append(table(columns, [row(text(item.get(key)) for key in columns) for item in rows]))
    (output / "index.html").write_text("".join(body) + "</main>", encoding="utf-8")
    print(output / "comparison.json", data["status"])


def compare(base, candidate, output, enforce=False, plots=True):
    left, right = collect(base), collect(candidate)
    compatible(left["plan"], right["plan"])
    rows = []
    for before, after in zip(left["levels"], right["levels"], strict=True):
        item = {
            "load": before["load"],
            "phase": before["phase"],
            "base": before["status"],
            "candidate": after["status"],
            "deltaP95Ms": None,
        }
        if before["status"] == after["status"] == "complete":
            require(
                all(before.get(key) == after.get(key) for key in DEVICE),
                "changed device or renderer",
            )
            require("p95Ms" in before and "p95Ms" in after, "missing p95 timing")
            item.update(
                deltaP95Ms=after["p95Ms"] - before["p95Ms"],
                candidateLate=after.get("late"),
                referenceP95Ms=before["p95Ms"],
                candidateP95Ms=after["p95Ms"],
            )
        rows.append(item)
    output.mkdir(parents=True, exist_ok=False)
    publish(
        output,
        {
            "schemaVersion": 1,
            "status": "observational",
            "base": left["planHash"],
            "candidate": right["planHash"],
            "rows": rows,
            "reason": "Independent campaigns lack randomized pair order",
        },
        plots,
    )
    return 3 if enforce or any(row["deltaP95Ms"] is None for row in rows) else 0


def pair(options, catalog, output, name, profile, loads):
    require(
        options.base and options.candidate and not options.runner and loads and len(loads) == 1,
        "pair requires --base and --candidate checkouts and one --load",
    )
    require(profile == "native-immediate", "paired enforcement requires native Immediate")
    require(name in catalog.cases and name != "image.capacity", "pair needs a frame timing case")
    runners = {}
    plans = {}
    for side, source in (("A", options.base), ("B", options.candidate)):
        runners[side] = build(
            catalog, profile, options.root, Path(source).resolve(strict=True), options.jobs
        )
        plan = campaign_plan(
            catalog, name, profile, "confirm", loads, options.variant, runners[side]
        )
        repeats = plan["policy"]["repeats"]
        plan["processes"] = plan["processes"][:1]
        plan["policy"] = {**plan["policy"], "repeats": 1}
        plan["protocolHash"] = sha256(canonical([plan["policy"], plan["limits"]]))
        plan["estimate"] = {
            key: (value / repeats if key == "nominalSecondsAt60Hz" else value // repeats)
            for key, value in plan["estimate"].items()
        }
        plans[side] = plan
    compatible(plans["A"], plans["B"])
    order = ["AB", "BA"] * 10
    random.Random(options.seed).shuffle(order)
    output.mkdir(parents=True, exist_ok=False)
    store_json(
        output / "pairs.json",
        {
            "schemaVersion": 1,
            "order": order,
            "seed": options.seed,
            "plans": plans,
            "metric": "p95Ms",
            "resamples": 10000,
            "absoluteMs": 0.2,
            "relative": 0.05,
        },
    )
    return paired_report(output, options, runners)


def paired_report(output, options, runners=None):
    """Recreate the same randomized experiment from its sealed processes, optionally running it."""
    manifest = decode((output / "pairs.json").read_bytes())
    plans, order = manifest["plans"], manifest["order"]
    expected = ["AB", "BA"] * 10
    random.Random(manifest["seed"]).shuffle(expected)
    require(
        order == expected
        and manifest["metric"] == "p95Ms"
        and manifest["resamples"] == 10000
        and manifest["absoluteMs"] == 0.2
        and manifest["relative"] == 0.05,
        "invalid paired protocol",
    )
    compatible(plans["A"], plans["B"])
    clean = all(item["build"]["source"]["dirty"] is False for item in plans.values())
    samples = []
    device = None
    for index, sides in enumerate(order):
        values = {}
        for side in sides:
            folder = output / f"pair-{index:02}" / side
            trial = deepcopy(plans[side])
            trial["pair"] = {
                "index": index,
                "order": sides,
                "side": side,
                "parentHash": file_hash(output / "pairs.json"),
            }
            code = launch(trial, folder, runners[side], analyze=False) if runners else 0
            if code:
                publish(
                    output,
                    {
                        "schemaVersion": 1,
                        "status": "incomplete",
                        "completed": samples,
                        "failure": str(folder.relative_to(output)),
                    },
                )
                return code
            collected = collect(folder)
            require(
                collected["plan"] == trial
                and collected["eligible"]
                and len(collected["levels"]) == 1,
                "wrong pair identity or measurement",
            )
            sample = collected["levels"][0]
            require(sample["status"] == "complete", "unqualified pair")
            current = [sample.get(key) for key in DEVICE]
            require(device is None or device == current, "device changed during pairing")
            device = current
            values[side] = {key: sample[key] for key in ("p95Ms", "late", "fps")}
        samples.append(values)
    result = decision(
        [(sample["A"]["p95Ms"], sample["B"]["p95Ms"]) for sample in samples], manifest["seed"]
    )
    publish(
        output,
        {
            "schemaVersion": 1,
            **result,
            "cleanSources": clean,
            "order": order,
            "samples": samples,
            "planHash": file_hash(output / "pairs.json"),
        },
        not options.no_plots,
    )
    if options.enforce and (not clean or result["status"] == "inconclusive"):
        return 3
    return (
        5
        if options.enforce
        and (result["status"] == "regression" or any(row["B"]["late"] for row in samples))
        else 0
    )
