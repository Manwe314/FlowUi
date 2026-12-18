"""Plan, run, recover and refine one experiment without rewriting earlier samples."""

from copy import deepcopy
import shutil
import subprocess
import sys
import re

from .build import build, provenance, store_json, machine
from .catalog import canonical, decode, file_hash, probe, require
from .execute import execute, hashes
from .plan import make_plan, write_plan
from Analyzer.limits import refinement
from Analyzer.report import collect, report

FAILURES = (OSError, ValueError, KeyError, subprocess.SubprocessError, ImportError)


def runner_for(options, catalog, profile, extra=()):
    if options.runner:
        return options.runner.resolve(strict=True)
    return build(
        catalog,
        profile,
        options.root,
        options.source,
        options.jobs,
        tests=options.tests,
        extra=extra,
    )


def campaign_plan(catalog, name, profile, protocol, loads, variant, runner=None):
    info = (
        provenance(probe(runner, catalog.cases[name], profile, catalog.profiles))
        if runner
        else None
    )
    return make_plan(catalog, name, profile, protocol, loads, info, variant)


def launch(plan, output, runner=None, *, analyze=True, plots=True, enforce=False, reuse=None):
    digest = write_plan(output, plan)
    print(f"Plan {digest} in {output}")
    print(canonical(plan["estimate"]).decode(), flush=True)
    if not runner:
        print("Dry run · " + ("verified build" if plan["build"] else "provisional until compiled"))
        return 0
    code = 4
    try:
        if reuse:
            for process in plan["processes"]:
                relative = process["directory"]
                require(re.fullmatch(r"processes/[0-9]+", relative), "unsafe process directory")
                source = reuse / relative
                receipt = source / "outcome.json"
                if not receipt.exists():
                    continue
                require(
                    source.resolve().parent == reuse.resolve() / "processes"
                    and not any(member.is_symlink() for member in source.rglob("*")),
                    "unsafe links in resumed process",
                )
                outcome = decode(receipt.read_bytes())
                if (
                    outcome["status"] in ("complete", "safety_stop")
                    and outcome["exitCode"] == 0
                    and hashes(source) == outcome.get("sha256")
                    and outcome.get("planHash") == digest
                ):
                    shutil.copytree(source, output / relative, dirs_exist_ok=True)
            store_json(
                output / "resume.json",
                {"schemaVersion": 1, "parent": reuse.name, "parentHash": digest},
            )
        code = execute(runner, output, plan, digest)
    except FAILURES as error:
        print(f"Execution failed ({error})", file=sys.stderr)
    finally:
        if analyze:
            verdict = report(output, plots=plots, enforce=enforce)
    return code or (verdict if analyze else 0)


def resume(parent, output, options, catalog):
    plan = decode((parent / "plan.json").read_bytes())
    require(
        plan.get("build")
        and isinstance(plan.get("case"), dict)
        and plan.get("processes")
        and "diagnosis" not in plan,
        "resume requires a measured frame campaign",
    )
    # Never use a command or binary path read from externally supplied evidence.
    runner = runner_for(options, catalog, plan["profile"])
    info = provenance(probe(runner, plan["case"], plan["profile"], catalog.profiles))
    require(
        info["binaryHash"] == plan["build"]["binaryHash"] and machine() == plan["environment"],
        "resume needs the original binary and machine",
    )
    require(
        all(re.fullmatch(r"processes/[0-9]+", p["directory"]) for p in plan["processes"]),
        "invalid process path",
    )
    return launch(
        plan, output, runner, plots=not options.no_plots, enforce=options.enforce, reuse=parent
    )


def refine(parent, output, runner, catalog, options):
    original = collect(parent)
    plan = original["plan"]
    require(
        original["eligible"]
        and plan["protocol"] == "survey"
        and all(row["status"] == "complete" for row in original["levels"]),
        "refinement needs a complete, uncapped native survey",
    )
    name = plan["case"]["id"]
    require(not options.case or name == options.case, "requested case differs from parent")
    output.mkdir(parents=True, exist_ok=False)
    state = {
        "schemaVersion": 1,
        "parent": parent.name,
        "parentHash": original["planHash"],
        "rule": "fresh endpoints, then at most six legal midpoints",
        "results": [],
        "limits": original["limits"],
    }
    quantum = plan["case"]["axis"]["quantum"]

    def child(loads, protocol):
        fresh = campaign_plan(
            catalog, name, plan["profile"], protocol, loads, plan.get("variant"), runner
        )
        require(
            fresh["familyHash"] == plan["familyHash"]
            and fresh["environmentHash"] == plan["environmentHash"]
            and fresh["build"]["binaryHash"] == plan["build"]["binaryHash"],
            "parent, environment or binary changed before confirmation",
        )
        fresh["parent"] = {key: state[key] for key in ("parent", "parentHash", "rule")}
        folder = output / f"step-{len(state['results'])}"
        code = launch(fresh, folder, runner, plots=not options.no_plots)
        result = collect(folder)
        state["results"].append(
            {
                "directory": folder.name,
                "loads": loads,
                "protocol": protocol,
                "planHash": result["planHash"],
                "limits": result["limits"],
                "exitCode": code,
            }
        )
        store_json(output / "refinement.json", state)
        return code, result

    limits = dict(original["limits"])
    code = 0
    history = limits["status"] in ("non_monotonic", "unresolved")
    for iteration in range(7):
        chosen = refinement(
            limits,
            quantum,
            iteration,
            allowed=plan["case"]["levels"] if name == "gpu.pixels" else None,
        )
        if not chosen:
            break
        code, result = child(chosen, "confirm")
        if code:
            limits["status"] = "incomplete"
            break
        if not iteration:
            if result["limits"]["status"] != "bracketed":
                history = True
                limits["status"] = "endpoint_disagreement"
                break
            limits = deepcopy(result["limits"])
        else:
            verdict = result["primary"][0]["throughput"]
            if verdict not in ("above", "below"):
                history = True
                limits["status"] = "mixed"
                break
            limits["brackets"][0][0 if verdict == "above" else 1] = chosen[0]
            limits["highestPass"], limits["firstBelow"] = limits["brackets"][0]
            limits["lastPass"] = limits["highestPass"]
    if history:
        loads = sorted(set(p["load"] for p in original["primary"]))
        code, _ = child(loads, "history")
    state["limits"] = limits
    store_json(output / "refinement.json", state)
    print(f"Refinement {limits['status']} {limits['brackets']}")
    return code


def replay_refinement(folder, options):
    state = decode((folder / "refinement.json").read_bytes())
    verdict = 0
    for index, step in enumerate(state["results"]):
        require(step["directory"] == f"step-{index}", "invalid refinement directory")
        child = folder / step["directory"]
        plan_file = child / "plan.json"
        require(file_hash(plan_file) == step["planHash"], "refinement plan changed")
        plan = decode(plan_file.read_bytes())
        require(
            plan["parent"]["parentHash"] == state["parentHash"]
            and step["protocol"] == plan["protocol"]
            and step["loads"] == sorted(map(int, plan["fixtures"])),
            "wrong refinement child",
        )
        code = report(child, plots=not options.no_plots, enforce=options.enforce)
        verdict = max(verdict, code, step["exitCode"])
    print(f"Refinement {state['limits']['status']} {state['limits']['brackets']}")
    return verdict or (3 if options.enforce and not state["results"] else 0)
