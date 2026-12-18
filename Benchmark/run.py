"""Plan, build, measure and analyze FlowUi campaigns independently of the library build."""

import argparse
from contextlib import nullcontext
from datetime import datetime, timezone
import os
from pathlib import Path
import sys
import uuid

sys.dont_write_bytecode = True
sys.path.insert(0, str(Path(__file__).resolve().parent / "python"))

from flowbench import standalone
from flowbench.build import machine_lock, store_json
from flowbench.catalog import ROOT, Catalog, canonical, decode, probe, require
from flowbench.campaign import campaign_plan, launch, runner_for, refine, resume, FAILURES
from flowbench.suite import run_suite, special, replay_case
from Protocols.matrix import SUITES, inventory
from Protocols.sweeps import geometric_loads
from Analyzer.report import report
from Analyzer import lifetime


def parse_args(catalog):
    parser = argparse.ArgumentParser(description=__doc__, allow_abbrev=False)
    parser.add_argument(
        "command",
        choices=(
            "list",
            "plan",
            "build",
            "run",
            "ramp",
            "point",
            "report",
            "resume",
            "diagnose",
            "refine",
            "compare",
            "pair",
            "merge",
            "archive",
        ),
    )
    parser.add_argument(
        "--root",
        type=Path,
        default=Path(
            os.environ.get(
                "FLOWUI_BENCH_ROOT", ROOT.parent / ".flowui/agentic/verification/benchmarks"
            )
        ),
        help="build and campaign store",
    )
    parser.add_argument("--source", type=Path, default=ROOT.parent, help="FlowUi checkout")
    parser.add_argument("--jobs", "-j", type=int, default=4)
    parser.add_argument(
        "--tests", action="store_true", help="build and run host tests before measuring"
    )
    parser.add_argument(
        "--runner", type=Path, help="use an existing binary in place of automatic building"
    )
    parser.add_argument("--profile", choices=catalog.profiles)
    parser.add_argument("--suite", choices=SUITES)
    parser.add_argument("--case", choices=sorted(inventory(catalog)))
    parser.add_argument("--variant")
    parser.add_argument("--protocol", choices=[*catalog.protocols, "operations"])
    parser.add_argument("--start", type=int)
    parser.add_argument("--maximum", type=int)
    parser.add_argument("--factor", type=int)
    parser.add_argument("--loads", help="ascending comma-separated levels")
    parser.add_argument("--load", type=int, help="isolated level for point")
    parser.add_argument("--output", type=Path, help="new campaign directory")
    parser.add_argument("--run", help="path or run ID of a saved campaign")
    parser.add_argument(
        "--mode", choices=("performance", "memory", "visual", "verify"), default="performance"
    )
    parser.add_argument("--base", help="saved campaign or, for pair, base checkout")
    parser.add_argument("--candidate", help="saved campaign or, for pair, candidate checkout")
    parser.add_argument("--seed", type=int, default=17, help="pair order and bootstrap seed")
    parser.add_argument("--inputs", nargs="+", type=Path, help="suite directories to merge")
    for option in ("plan-only", "no-plots", "foreground", "enforce"):
        parser.add_argument("--" + option, action="store_true")
    args = parser.parse_args()
    args.root = args.root.resolve()
    args.source = args.source.resolve(strict=True)
    require(
        not (
            args.suite
            and (
                args.case
                or args.variant
                or args.protocol
                or args.loads
                or any(
                    value is not None
                    for value in (args.load, args.start, args.factor, args.maximum)
                )
            )
        ),
        "suites declare their own workloads, variants and protocols",
    )
    require(not args.tests or not args.runner, "--tests requires an automatic build")
    require(not args.suite or args.command in ("plan", "run"), "use plan or run with --suite")
    require(
        not args.plan_only or args.command in ("plan", "run", "ramp", "point"),
        "invalid --plan-only",
    )
    args.plan_only |= args.command == "plan"
    return args


def locate(root, name):
    require(name, "provide the saved campaign path or ID")
    path = Path(name)
    return (path if path.exists() else root / "runs" / name).resolve(strict=True)


def levels(args):
    chosen = None
    if args.loads is not None:
        chosen = [int(value) for value in args.loads.split(",")]
    if args.load is not None:
        require(chosen is None, "select either --load or --loads")
        chosen = [args.load]
    if any(value is not None for value in (args.start, args.maximum, args.factor)):
        require(
            chosen is None and args.start is not None and args.maximum is not None,
            "specify a complete range without a separate load list",
        )
        chosen = geometric_loads(
            args.start, args.maximum, 2 if args.factor is None else args.factor, 1
        )
    if args.command == "point":
        require(chosen and len(chosen) == 1, "point requires one load")
    return chosen


def main():
    catalog = Catalog.load()
    options = parse_args(catalog)
    command = options.command
    cases = inventory(catalog)
    name = options.case or "layout.tiles"
    definition = cases[name]
    if options.enforce:
        require(
            command in ("report", "pair", "compare", "run", "ramp", "resume", "point"),
            "enforcement requires measured frame costs",
        )
        if command in ("run", "ramp", "point") and not options.suite:
            require(
                name in catalog.cases and options.profile != "browser",
                "this operation has no frame budget",
            )
    profile = options.profile or (
        "profile-balanced"
        if command == "diagnose" or name.startswith("dev.")
        else (
            "micro"
            if name.startswith("micro.")
            else (
                "native-immediate"
                if command in ("ramp", "point", "pair") or "recording" not in definition["hosts"]
                else "recording"
            )
        )
    )
    run_id = datetime.now(timezone.utc).strftime("%Y%m%dT%H%M%SZ-") + uuid.uuid4().hex[:12]
    output = (options.output or options.root / "runs" / run_id).resolve()
    parent = locate(options.root, options.run) if options.run else None
    if command == "archive":
        from flowbench.archive import archive

        require(parent and (parent / "plan.json").is_file(), "provide a frame campaign with --run")
        return archive(parent, output, plots=not options.no_plots)
    if command == "list":
        verified = None
        if options.runner:
            require(name in catalog.cases, "use the standalone runner --list for this host")
            verified = probe(
                options.runner.resolve(strict=True), catalog.cases[name], profile, catalog.profiles
            )
        print(
            canonical(
                {
                    "schemaVersion": 1,
                    "cases": list(cases.values()),
                    "suites": SUITES,
                    "profiles": list(catalog.profiles),
                    "protocols": [*catalog.protocols, "operations"],
                    "status": "selected build verified" if verified else "provisional",
                    "selectedBuild": verified,
                }
            ).decode()
        )
        return 0
    if command == "report":
        require(parent, "report requires --run")
        if (parent / "suite.json").exists():
            from flowbench.suite import replay

            return replay(parent, options)
        return replay_case(parent, options)
    if command == "compare":
        from Analyzer.compare import compare

        return compare(
            locate(options.root, options.base),
            locate(options.root, options.candidate),
            output,
            options.enforce,
            not options.no_plots,
        )
    if command == "merge":
        from flowbench.suite import merge

        return merge(options.inputs, output)
    require(not output.exists() or command == "build", f"output already exists {output}")
    with nullcontext() if options.plan_only else machine_lock():
        if options.suite:
            return run_suite(options, catalog, output, parent)
        if command == "build":
            require(not options.runner, "build selects its own output")
            print(runner_for(options, catalog, profile))
            return 0
        loads = levels(options)
        if command == "pair":
            from Analyzer.compare import pair

            return pair(options, catalog, output, name, profile, loads)
        if command in ("resume", "refine", "diagnose"):
            require(parent, "a parent --run is required")
            if command == "resume":
                return resume(parent, output, options, catalog)
            original = decode((parent / "plan.json").read_bytes())
            require(
                not options.case or original["case"]["id"] == name,
                "requested case differs from parent",
            )
            if command == "refine":
                runner = runner_for(options, catalog, original["profile"])
                return refine(parent, output, runner, catalog, options)
            from Diagnostics.agentic import diagnose

            runner = runner_for(options, catalog, profile)
            code = diagnose(parent, output, runner, loads, options.mode)
            if (output / "plan.json").exists():
                result = report(output, plots=not options.no_plots)
                return code or result
            return code

        variant = options.variant or definition["variants"][0]
        require(variant in definition["variants"], "unknown workload variant")
        if name == "pressure.recover":
            require(
                profile in ("native-immediate", "native-defaults"),
                "select a native pressure profile",
            )
            name = "layout.tiles" if variant == "tiles" else "image.stream"
            loads = loads or (definition["levels"] if variant == "tiles" else [8, 16, 32, 64])
            options.protocol = "pressure"
            variant = None
        if name == "pressure.soak":
            require(loads and len(loads) <= 2, "pass confirmed loads with --loads")
            name, variant, options.protocol = variant, None, "soak"
        if name == "build.cost":
            require(not loads and not options.profile, "build.cost selects its own configuration")
            if options.plan_only:
                output.mkdir(parents=True)
                store_json(
                    output / "plan.json",
                    {
                        "schemaVersion": 1,
                        "case": name,
                        "variant": variant,
                        "jobs": options.jobs,
                        "repeats": 5,
                    },
                )
                return 0
            from flowbench.cost import run

            return run(output, options.source, variant, options.jobs, plots=not options.no_plots)
        if profile in ("micro", "browser") or name not in catalog.cases:
            chosen = loads or definition["levels"]
            if name == "gpu.pixels" and variant in ("tiles", "glyphs"):
                chosen = loads or [2073600, 8294400]
                require(set(chosen) <= {2073600, 8294400}, "choose 1080p or 4K for this control")
            require(
                profile in definition["hosts"]
                or (
                    catalog.profiles[profile]["host"] == "native"
                    and (
                        name in lifetime.CASES
                        or name
                        in (
                            "input.wheel",
                            "input.rate",
                            "input.overflow",
                            "text.edit",
                            "text.paste",
                            "font.first",
                            "icon.raster",
                        )
                    )
                ),
                "incompatible host",
            )
            require(
                not loads
                or name == "input.overflow"
                or (chosen == sorted(set(chosen)) and set(chosen) <= set(definition["levels"])),
                "choose declared, ordered standalone loads",
            )
            protocol = options.protocol or ("survey" if profile == "browser" else "operations")
            require(protocol in ("smoke", "survey", "operations"), "unsupported operation protocol")
            if protocol == "smoke":
                chosen = chosen[:2]
            if options.plan_only:
                output.mkdir(parents=True)
                store_json(
                    output / "plan.json",
                    {
                        "schemaVersion": 1,
                        "case": definition,
                        "loads": chosen,
                        "profile": profile,
                        "variant": variant,
                        "protocol": protocol,
                        "provisional": True,
                    },
                )
                print(output / "plan.json")
                return 0
            if profile not in ("micro", "browser"):
                return special(
                    output,
                    runner_for(options, catalog, profile),
                    name,
                    profile,
                    variant,
                    chosen,
                    protocol,
                    options,
                )
            if profile == "browser" and name not in catalog.cases:
                print(f"{name} has no verified {profile} adapter", file=sys.stderr)
                return 3
            runner = runner_for(options, catalog, profile)
            standalone.measure(
                output, runner, name, variant, chosen, protocol, foreground=options.foreground
            )
            return standalone.report(output, not options.no_plots)
        protocol = options.protocol or (
            "confirm" if command == "point" and profile != "recording" else None
        )
        if protocol == "operations" and name == "image.capacity":
            protocol = "survey"
        require(protocol != "operations", "select a frame protocol")
        provisional = campaign_plan(catalog, name, profile, protocol, loads, variant)
        if options.plan_only and not options.runner:
            return launch(provisional, output)
        runner = runner_for(options, catalog, profile)
        plan = campaign_plan(catalog, name, profile, protocol, loads, variant, runner)
        return launch(
            plan,
            output,
            None if options.plan_only else runner,
            plots=not options.no_plots,
            enforce=options.enforce,
        )


if __name__ == "__main__":
    try:
        sys.exit(main())
    except KeyboardInterrupt:
        sys.exit(130)
    except FAILURES as error:
        print(f"Invalid campaign ({error})", file=sys.stderr)
        sys.exit(2)
