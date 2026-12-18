"""Expand selections before any build. Keep failures and exclusions in the denominator."""

from collections import Counter
import html
import os
import shutil
import sys
import xml.etree.ElementTree as ET

from . import standalone
from .build import store_json
from .campaign import campaign_plan, launch, runner_for, FAILURES, refine, replay_refinement
from .catalog import canonical, decode, file_hash, require
from .plan import make_plan
from Analyzer.report import report, _new_output
from Analyzer import lifetime
from Protocols.matrix import selection

OBSERVER_CONTROLS = {
    "timing-off": "off",
    "timing-0": "minimal",
    "timing-1": "summary",
    "timing-2": "balanced",
    "timing-3": "deep",
    "timing-clay": "balanced",
    "timing-errors": "errors",
    "timing-gpu": "gpu",
    "timing-memory": "memory",
}


def capability(catalog, row):
    dimension, name, profile = row["dimension"], row["case"], row["profile"]
    if dimension == "linux-clang":
        if not sys.platform.startswith("linux") or "clang" not in os.getenv("CXX", ""):
            return "requires Linux and an explicitly selected Clang toolchain"
    elif dimension == "windows-msvc":
        if sys.platform != "win32":
            return "requires a Windows MSVC builder"
    elif dimension not in OBSERVER_CONTROLS and dimension not in (
        "reference",
        "slots-1",
        "slots-2",
        "slots-3",
        "no-fsel",
        "no-icons",
        "neither",
        "shared",
        "lto",
        "sanitizer",
        "interop",
        "runtime-baking",
    ):
        return f"no qualified {dimension} build adapter"
    if profile == "build" or profile == "micro":
        return None
    if profile == "browser" and name == "viewport.resize":
        return "browser host has no Vulkan interop"
    if name.startswith("dev."):
        return None
    if protocol_needs_parent(row):
        if name not in catalog.cases:
            return "requires specialized operation replay"
    if name in lifetime.CASES:
        if catalog.profiles[profile]["host"] in ("recording", "native"):
            if name == "windows.churn" and profile == "recording" and max(row["loads"]) > 50:
                row["excludedLoads"] = [
                    {"load": load, "reason": "recording trace limit"}
                    for load in row["loads"]
                    if load > 50
                ]
                row["loads"] = [load for load in row["loads"] if load <= 50]
            return None
    if name == "pressure.recover" and profile in ("native-immediate", "native-defaults"):
        return None
    if name == "pressure.soak":
        return "requires explicitly confirmed --loads"
    if name in ("font.first", "icon.raster") and catalog.profiles[profile]["host"] == "native":
        return None
    if (name in ("input.overflow", "text.edit", "text.paste") and profile == "recording") or (
        name in ("input.overflow", "input.rate", "input.wheel", "text.edit", "text.paste")
        and catalog.profiles[profile]["host"] == "native"
    ):
        return None
    if name not in catalog.cases:
        return f"{name} has no verified {profile} adapter"
    if profile == "browser":
        if not shutil.which("emcmake"):
            return "activate the Emscripten toolchain"
    elif catalog.profiles[profile]["host"] not in catalog.cases[name]["hosts"]:
        return "host not in compiled case contract"
    if protocol_needs_parent(row):
        return "requires a matching parent survey"
    if profile == "recording":
        try:
            make_plan(catalog, name, profile, row["protocol"], row["loads"], variant=row["variant"])
        except ValueError as error:
            return str(error)
    return None


def protocol_needs_parent(row):
    return row["protocol"] in ("refine", "performance", "memory", "visual")


def special(folder, runner, name, profile, variant, loads, protocol, options):
    plots = not options.no_plots
    if name == "dev.observer":
        from Diagnostics.agentic import observer

        return observer(folder, runner, loads)
    if name.startswith("dev."):
        from Diagnostics.tools import journey

        return journey(name, folder, runner, loads, variant)
    if name in lifetime.CASES:
        return lifetime.run(
            folder, runner, name, profile, variant, loads, protocol == "smoke", plots
        )
    if name in ("font.first", "icon.raster"):
        from Diagnostics.resources import run

        return run(folder, runner, name, variant, loads, profile)
    if name in ("input.overflow", "input.rate", "input.wheel", "text.edit", "text.paste"):
        from Analyzer.inputs import run

        kwargs = {"variant": variant} if name.startswith("text.") else {}
        return run(
            folder,
            runner,
            name,
            loads,
            smoke=protocol == "smoke",
            plots=plots,
            profile=profile,
            **kwargs,
        )
    print(f"No verified adapter for {name} on {profile}", file=sys.stderr)
    return 3


def prepare(catalog, suite, profile=None, parent=None):
    assignments = selection(catalog, suite, profile)
    builds = set()
    counts = Counter()
    for ordinal, row in enumerate(assignments):
        row["id"] = f"case-{ordinal:04}"
        reason = capability(catalog, row)
        if reason == "requires a matching parent survey" and (parent or suite == "full"):
            reason = None
        row["exclusion"] = reason
        if reason:
            counts["excluded"] += 1
            continue
        name = row["case"]
        protocol = row["protocol"]
        size = len(row["loads"])
        builds.add(key(row, catalog))
        if row["profile"] == "build":
            counts["buildSamples"] += 5
        elif row["profile"] == "micro":
            repeats = 1 if protocol == "smoke" else 5
            counts["processes"] += repeats * size
            counts["levels"] += repeats * size
            counts["batches"] += repeats * size * (1 if repeats == 1 else 15)
        elif row["dimension"] in OBSERVER_CONTROLS:
            counts["processes"] += 1
            counts["levels"] += size
            counts["intervals"] += size * 240
        elif protocol_needs_parent(row) or name == "dev.observer":
            counts["adaptive"] += 1
        elif name == "pressure.recover":
            counts["processes"] += 1
            counts["levels"] += (size + 1) * 3
            counts["intervals"] += (size + 1) * 3 * (256 if row["variant"] == "images" else 240)
        elif name in ("input.rate", "input.wheel"):
            counts["processes"] += 3
            counts["levels"] += size * 3
            counts["offeredEvents"] += 3 * (
                sum(row["loads"]) * 10 if name == "input.rate" else 600 * size
            )
        elif name in lifetime.CASES:
            recording = row["profile"] == "recording"
            repeats = (
                1
                if protocol == "smoke"
                else 3 if name == "windows.concurrent" and not recording else 5
            )
            counts["processes"] += size * repeats
            counts["levels"] += size * repeats
            if name == "lifecycle.idle":
                counts["idleSeconds"] += size * repeats * 10
            if name == "windows.concurrent" or name.startswith("interaction."):
                counts["intervals"] += (
                    size * repeats * (12 if protocol == "smoke" else 32 if recording else 240)
                )
        elif name not in catalog.cases:
            repeats = 5 if name in ("text.edit", "text.paste") and protocol != "smoke" else 1
            counts["processes"] += size * repeats
            counts["levels"] += size * repeats
        elif name in ("gpu.pixels", "viewport.resize", "image.capacity"):
            repeats = 3 if name == "gpu.pixels" else 1
            counts["processes"] += size * repeats
            counts["levels"] += size * repeats
            counts["intervals"] += (
                sum(row["loads"])
                if name == "viewport.resize"
                else size * repeats * (12 if name == "image.capacity" else 240)
            )
        elif protocol in ("survey", "recording", "smoke"):
            policy = catalog.protocols[protocol]
            steps = (size + int(protocol == "survey")) * policy["repeats"]
            counts["processes"] += steps if row["profile"] == "recording" else policy["repeats"]
            counts["levels"] += steps
            intervals = (
                {"list.scroll": 600, "image.stream": 256}.get(name, policy["intervals"])
                if protocol == "survey"
                else policy["intervals"]
            )
            counts["intervals"] += steps * intervals
        else:
            counts["adaptive"] += 1
    counts.update(assignments=len(assignments), builds=len(builds))
    counts["nominalMeasuredSecondsAt60Hz"] = round(counts["intervals"] / 60, 2)
    counts["estimatedFrameBytes"] = counts["intervals"] * 160 + counts["levels"] * 8192
    return {
        "schemaVersion": 1,
        "suite": suite,
        "assignments": assignments,
        "estimate": dict(counts),
    }


def key(row, catalog):
    profile = row["profile"]
    settings = catalog.profiles.get(profile, {})
    return (
        settings.get("host", profile),
        settings.get("buildType"),
        canonical(settings.get("cmake")),
        row["dimension"] if row["dimension"] in ("sanitizer", "lto") else None,
    )


def publish(output, plan, results, *, source=None):
    root = source or output
    counts = Counter()
    rows = []
    tests = ET.Element("testsuite", name=plan["suite"])
    for row in plan["assignments"]:
        item = results.get(row["id"], {})
        status = item.get("status", "unattempted")
        reason = item.get("reason", "")
        counts[status] += 1
        identifier = " · ".join(
            str(value)
            for value in (
                row["case"],
                row["variant"],
                row["profile"],
                row["protocol"],
                row["dimension"],
            )
            if value
        )
        check = ET.SubElement(tests, "testcase", name=identifier)
        if status != "complete":
            ET.SubElement(
                check,
                "skipped" if status in ("unavailable", "unattempted") else "failure",
                message=reason or status,
            )
        folder = root / item.get("source", row["id"])
        pages = sorted(
            folder.glob("analysis/*/index.html"), key=lambda path: path.stat().st_mtime_ns
        )
        link = pages[-1] if pages else folder / "index.html"
        label = html.escape(identifier)
        if link.is_file():
            relative = os.path.relpath(link, output).replace(os.sep, "/")
            label = f'<a href="{html.escape(relative)}">{label}</a>'
        if "excludedLoads" in row:
            reason += " Excluded " + ", ".join(
                f"{entry['load']} ({entry['reason']})" for entry in row["excludedLoads"]
            )
        rows.append(
            f"<tr><td>{label}</td><td>{html.escape(status)}</td><td>{html.escape(reason)}</td></tr>"
        )
    tests.set("tests", str(len(tests)))
    tests.set("failures", str(counts["failed"]))
    tests.set("skipped", str(counts["unavailable"] + counts["unattempted"]))
    ET.ElementTree(tests).write(output / "junit.xml", encoding="utf-8", xml_declaration=True)
    store_json(
        output / "coverage.json",
        {
            "schemaVersion": 1,
            "counts": dict(counts),
            "results": results,
            "planHash": file_hash(root / "suite.json"),
        },
    )
    header = """<!doctype html><meta charset="utf-8"><title>FlowUi suite</title>
    <style>body{margin:4%;font:16px system-ui;color:#172734}td{padding:8px;border-bottom:1px solid #ccc}
    a{color:#006950}table{border-collapse:collapse;width:100%}</style>"""
    (output / "index.html").write_text(
        header
        + f"<h1>FlowUi · {html.escape(plan['suite'])}</h1><p>"
        + html.escape(str(dict(counts)))
        + "</p><table><thead><tr><th>Experiment</th><th>Status</th><th>Details</th></tr></thead>"
        + "".join(rows)
        + "</table>",
        encoding="utf-8",
    )
    print(output / "index.html", dict(counts))
    if any(item.get("exitCode") == 5 for item in results.values()):
        return 5
    return 4 if counts["failed"] else 3 if counts["unattempted"] or counts["unavailable"] else 0


def run_suite(options, catalog, output, parent=None):
    require(not options.runner, "a suite resolves its own host builds")
    plan = prepare(catalog, options.suite, options.profile, parent)
    output.mkdir(parents=True, exist_ok=False)
    store_json(output / "suite.json", plan)
    print(output / "suite.json", canonical(plan["estimate"]).decode(), flush=True)
    print(dict(Counter(row["exclusion"] for row in plan["assignments"] if row["exclusion"])))
    if options.plan_only:
        return 0
    results = {}
    broken = {}
    runners = {}
    parents = {}
    pending = []
    if parent:
        if (parent / "suite.json").is_file():
            parent_plan, receipts = sealed(parent)
            for record in parent_plan["assignments"]:
                if (
                    record["profile"] == "native-immediate"
                    and record["protocol"] == "survey"
                    and receipts.get(record["id"], {}).get("status") == "complete"
                    and record["dimension"] == "reference"
                ):
                    parents.setdefault(record["case"], parent / record["id"])
        else:
            parents[decode((parent / "plan.json").read_bytes())["case"]["id"]] = parent
    try:
        # Never compile while another timed process is running.
        for row in plan["assignments"]:
            identity = key(row, catalog)
            if row["exclusion"]:
                results[row["id"]] = {"status": "unavailable", "reason": row["exclusion"]}
            elif row["profile"] != "build" and identity not in runners and identity not in broken:
                extra = {
                    "lto": ("-DCMAKE_INTERPROCEDURAL_OPTIMIZATION=ON",),
                    "sanitizer": ("-DCMAKE_CXX_FLAGS=-fsanitize=address,undefined",),
                }.get(row["dimension"], ())
                try:
                    runners[identity] = runner_for(options, catalog, row["profile"], extra)
                except FAILURES as error:
                    broken[identity] = str(error)
        for row in plan["assignments"]:
            identifier = row["id"]
            if identifier in results:
                continue
            name, profile, variant = row["case"], row["profile"], row["variant"]
            protocol, loads = row["protocol"], row["loads"]
            identity = key(row, catalog)
            if identity in broken:
                results[identifier] = {"status": "failed", "reason": broken[identity]}
                continue
            folder = output / identifier
            runner = runners.get(identity)
            code = 0
            reason = ""
            print(identifier, name, profile, variant or "", protocol, flush=True)
            try:
                if profile == "build":
                    from .cost import run

                    code = run(
                        folder, options.source, variant, options.jobs, plots=not options.no_plots
                    )
                elif profile in ("micro", "browser"):
                    standalone.measure(
                        folder,
                        runner,
                        name,
                        variant,
                        loads,
                        protocol,
                        foreground=options.foreground,
                    )
                    pending.append((identifier, folder, True))
                elif row["dimension"] in OBSERVER_CONTROLS:
                    experiment = campaign_plan(
                        catalog, "layout.tiles", profile, "diagnose", loads, None, runner
                    )
                    experiment["observer"] = OBSERVER_CONTROLS[row["dimension"]]
                    experiment["dimension"] = row["dimension"]
                    code = launch(experiment, folder, runner, analyze=False)
                    pending.append((identifier, folder, False))
                elif name.startswith("dev."):
                    code = special(folder, runner, name, profile, variant, loads, protocol, options)
                elif protocol in ("performance", "memory", "visual", "refine"):
                    if name not in parents:
                        code, reason = 3, "matching native parent unavailable"
                    elif protocol == "refine":
                        code = refine(parents[name], folder, runner, catalog, options)
                    else:
                        from Diagnostics.agentic import diagnose

                        code = diagnose(parents[name], folder, runner, mode=protocol)
                        if (folder / "plan.json").is_file():
                            pending.append((identifier, folder, False))
                elif name == "pressure.recover":
                    subject = "layout.tiles" if variant == "tiles" else "image.stream"
                    experiment = campaign_plan(
                        catalog, subject, profile, "pressure", loads, None, runner
                    )
                    code = launch(experiment, folder, runner, analyze=False)
                    pending.append((identifier, folder, False))
                elif name not in catalog.cases:
                    code = special(folder, runner, name, profile, variant, loads, protocol, options)
                else:
                    if name == "image.capacity" and protocol == "operations":
                        protocol = "survey"
                    experiment = campaign_plan(
                        catalog, name, profile, protocol, loads, variant, runner
                    )
                    code = launch(experiment, folder, runner, analyze=False)
                    pending.append((identifier, folder, False))
                    if not code and profile == "native-immediate" and protocol == "survey":
                        parents.setdefault(name, folder)
            except FAILURES as error:
                code, reason = 4, str(error)
            results[identifier] = {
                "status": "complete" if not code else "unavailable" if code == 3 else "failed",
                "exitCode": code,
                "reason": reason,
            }
        for identifier, folder, is_standalone in pending:
            try:
                code = (
                    standalone.report(folder, not options.no_plots)
                    if is_standalone
                    else report(folder, plots=not options.no_plots, enforce=options.enforce)
                )
                if code and not results[identifier]["exitCode"]:
                    results[identifier].update(
                        status="unavailable" if code == 3 else "failed", exitCode=code
                    )
            except FAILURES as error:
                results[identifier].update(status="failed", reason=str(error), exitCode=4)
    finally:
        for identifier, item in results.items():
            if item["status"] == "complete":
                item["digests"] = evidence(output / item.get("source", identifier))
        verdict = publish(output, plan, results)
    return verdict


def replay_case(folder, options, *, member=False):
    if (folder / "pairs.json").is_file():
        from Analyzer.compare import paired_report

        return paired_report(folder, options)
    if (folder / "refinement.json").exists():
        return replay_refinement(folder, options)
    if options.enforce and not member:
        require(
            (folder / "plan.json").is_file()
            and isinstance(decode((folder / "plan.json").read_bytes()).get("case"), dict),
            "this operation has no frame budget",
        )
    if (folder / "observer.json").exists():
        from Diagnostics.agentic import replay_observer

        return replay_observer(folder)
    if (folder / "resources.json").exists() or (folder / "journey.json").exists():
        from Diagnostics.operations import replay

        return replay(folder)
    if (folder / "standalone.json").exists():
        return standalone.report(folder, not options.no_plots)
    if (folder / "lifetime.json").exists():
        return lifetime.report(folder, not options.no_plots)
    if (folder / "plan.json").is_file():
        plan = decode((folder / "plan.json").read_bytes())
        if plan.get("case") == "build.cost":
            from .cost import report as build_report

            return build_report(folder, plots=not options.no_plots)
        if plan.get("inputSchedule"):
            from Analyzer.inputs import report as inputs

            return inputs(folder, plots=not options.no_plots)
        if "processes" in plan and isinstance(plan["case"], dict):
            return report(folder, enforce=options.enforce, plots=not options.no_plots)
    raise ValueError(f"No replayable evidence at {folder}")


def evidence(folder):
    """Fingerprint durable measurements separately from regenerable analysis."""
    return {
        path.relative_to(folder).as_posix(): file_hash(path)
        for path in sorted(folder.rglob("*"))
        if path.is_file()
        and "analysis" not in path.relative_to(folder).parts
        and path.suffix in (".json", ".csv", ".tsv", ".jsonl")
    }


def sealed(root):
    plan = decode((root / "suite.json").read_bytes())
    summary = decode((root / "coverage.json").read_bytes())
    require(file_hash(root / "suite.json") == summary["planHash"], "coverage for different suite")
    for ordinal, row in enumerate(plan["assignments"]):
        key = row["id"]
        require(key == f"case-{ordinal:04}", "invalid suite member")
        item = summary["results"].get(key)
        if item and item["status"] == "complete":
            directory = root / item.get("source", key)
            require(
                directory.resolve().parent == root.resolve()
                and item.get("digests")
                and evidence(directory) == item["digests"],
                f"unsealed member {key}",
            )
    return plan, summary["results"]


def replay(root, options):
    plan, results = sealed(root)
    for row in plan["assignments"]:
        item = results.get(row["id"])
        if not item or item["status"] != "complete" or "source" in item:
            continue
        folder = root / row["id"]
        try:
            code = replay_case(folder, options, member=True)
            if code:
                item.update(status="failed", exitCode=code)
        except FAILURES as error:
            item.update(status="failed", reason=str(error), exitCode=4)
    return publish(_new_output(root), plan, results, source=root)


def merge(inputs, output):
    """Import checked member directories. Never pool timings across machines."""
    require(inputs and len(inputs) > 1, "merge requires two or more --inputs")
    records = [(root.resolve(), *sealed(root)) for root in inputs]
    require(len({plan["suite"] for _, plan, _ in records}) == 1, "cannot merge unrelated suites")
    output.mkdir(parents=True, exist_ok=False)
    members = []
    results = {}
    for root, plan, items in records:
        for record in plan["assignments"]:
            identifier = f"case-{len(members):04}"
            members.append(
                {
                    **record,
                    "id": identifier,
                    "sourceRun": root.name,
                    "sourceDigest": file_hash(root / "suite.json"),
                }
            )
            result = items.get(record["id"], {"status": "unattempted"})
            source = root / result.get("source", record["id"])
            if result["status"] == "complete":
                require(
                    not any(path.is_symlink() for path in source.rglob("*")), "symlink in member"
                )
                shutil.copytree(source, output / identifier)
            results[identifier] = {k: v for k, v in result.items() if k != "source"}
    plan = {"schemaVersion": 1, "suite": records[0][1]["suite"], "assignments": members}
    store_json(output / "suite.json", plan)
    return publish(output, plan, results)
