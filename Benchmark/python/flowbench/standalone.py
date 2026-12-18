"""Micro and browser campaigns own their clocks and never use the native FPS verdict."""

import csv
from functools import partial
from html import escape
from http.server import SimpleHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path
import shutil
from statistics import median
import subprocess
from threading import Thread

from .build import machine, store_json
from .catalog import canonical, decode, file_hash, require
from Analyzer.metrics import summarize_stamps
from Workloads.scenes import PIXELS


def extent(name, loads):
    if name == "gpu.pixels":
        require(len(loads) == 1 and loads[0] in PIXELS, "expected one approved framebuffer")
        return PIXELS[loads[0]]
    return 1280, 840


def browser(runner, plan):
    from playwright.sync_api import sync_playwright

    server = ThreadingHTTPServer(
        ("127.0.0.1", 0), partial(SimpleHTTPRequestHandler, directory=str(runner.parent))
    )
    worker = Thread(target=server.serve_forever, daemon=True)
    worker.start()
    try:
        with sync_playwright() as driver:
            executable = (
                shutil.which("chromium")
                or shutil.which("google-chrome")
                or driver.chromium.executable_path
            )
            require(Path(executable).is_file(), "no Chromium available for the browser driver")
            app = driver.chromium.launch(
                executable_path=executable,
                headless=not plan["foreground"],
                args=[] if plan["foreground"] else ["--enable-unsafe-swiftshader"],
            )
            width, height = extent(plan["case"], plan["loads"])
            page = app.new_page(viewport={"width": width, "height": height}, device_scale_factor=1)
            errors = []
            page.on("pageerror", lambda error: errors.append(str(error)))
            config = {
                "width": width,
                "height": height,
                "id": plan["case"],
                "variant": plan["variant"] or "",
                "levels": plan["loads"],
                "warmup": plan["warmup"],
                "intervals": plan["intervals"],
            }
            page.add_init_script("window.flowUiBenchPlan=" + canonical(config).decode())
            page.goto(f"http://127.0.0.1:{server.server_port}/{runner.name}")
            page.bring_to_front()
            page.wait_for_function("() => !!window.Module?.flowUiBenchmark")
            page.evaluate("() => { Module.flowUiBenchmark.then(data => window.flowResult=data) }")
            timeout = len(plan["loads"]) * (31000 + 200 * (plan["warmup"] + plan["intervals"]))
            page.wait_for_function("() => !!window.flowResult", timeout=timeout)
            result = page.evaluate("window.flowResult")
            current = page.evaluate("Module.flowUiBenchCapabilities.cases[0]")
            require(
                not errors
                and current["id"] == config["id"]
                and current["variant"] == config["variant"],
                f"wrong page contract or browser error {errors}",
            )
            result.update(schemaVersion=1, browser=app.version, selection=current)
            app.close()
            return result
    finally:
        server.shutdown()
        worker.join()
        server.server_close()


def measure(output, runner, name, variant, loads, protocol, *, foreground=False):
    micro = name.startswith("micro.")
    require(
        protocol in (("smoke", "operations") if micro else ("smoke", "survey")),
        "unsupported standalone protocol",
    )
    quick = protocol == "smoke"
    repeats = 1 if quick else 5 if micro else 3
    if micro:
        registered = decode(subprocess.check_output([runner, "--list"], timeout=20))["cases"]
        require(
            any(
                row["id"] == name
                and row["revision"] == 1
                and variant in row["variants"]
                and set(loads) <= set(row["levels"])
                for row in registered
            ),
            "wrong micro registry",
        )
    isolated = micro or name == "gpu.pixels"
    schedule = [loads] if not isolated else [[load] for load in loads]
    processes = schedule * repeats
    if not isolated and not quick:
        processes = [loads + [loads[0]]] * repeats
    scroll = name == "list.scroll"
    stream = name == "image.stream"
    plan = {
        "schemaVersion": 1,
        "case": name,
        "variant": variant,
        "protocol": protocol,
        "foreground": foreground,
        "warmup": 4 if quick else 600 if scroll else 64 if stream else 60,
        "intervals": 12 if quick else 600 if scroll else 256 if stream else 240,
        "processes": processes,
        "binaryHash": file_hash(runner),
        "environment": machine(),
        "host": "micro" if micro else "browser",
    }
    output.mkdir(parents=True, exist_ok=False)
    store_json(output / "standalone.json", plan)
    hashes = {}
    for ordinal, sequence in enumerate(processes):
        path = output / f"process-{ordinal:03d}.json"
        if micro:
            args = [runner, "--case", name, "--variant", variant, "--load", str(sequence[0])]
            if quick:
                args.append("--smoke")
            child = subprocess.run(
                args, cwd=output, stdout=subprocess.PIPE, stderr=subprocess.PIPE, timeout=120
            )
            (output / f"process-{ordinal:03d}.log").write_bytes(child.stderr)
            require(child.returncode == 0, f"{name} exited with {child.returncode}")
            result = {
                "schemaVersion": 1,
                "samples": [decode(line) for line in child.stdout.splitlines()],
            }
        else:
            result = browser(runner, {**plan, "loads": sequence})
        store_json(path, result)
        hashes[path.name] = file_hash(path)
    store_json(
        output / "sealed.json",
        {"schemaVersion": 1, "sha256": hashes, "planHash": file_hash(output / "standalone.json")},
    )


def report(run, plots=True):
    plan = decode((run / "standalone.json").read_bytes())
    seal = decode((run / "sealed.json").read_bytes())
    require(file_hash(run / "standalone.json") == seal["planHash"], "standalone plan changed")
    micro = plan["host"] == "micro"
    rows = []
    for ordinal, loads in enumerate(plan["processes"]):
        path = run / f"process-{ordinal:03d}.json"
        require(file_hash(path) == seal["sha256"][path.name], "altered standalone evidence")
        result = decode(path.read_bytes())
        if micro:
            samples = result["samples"]
            expected = 1 if plan["protocol"] == "smoke" else 15
            require(
                len(samples) == expected
                and all(
                    item["case"] == plan["case"]
                    and item["variant"] == plan["variant"]
                    and item["load"] == loads[0]
                    and item["batch"] == index
                    and item["elapsedNs"] > 0
                    and item["completedOps"] == samples[0]["completedOps"] > 0
                    for index, item in enumerate(samples, 1)
                ),
                "incomplete micro batches",
            )
            rows.append(
                dict(
                    process=ordinal,
                    load=loads[0],
                    phase="isolated",
                    nsPerOp=median(s["elapsedNs"] / s["completedOps"] for s in samples),
                    controlNsPerOp=median(s["controlNs"] / s["completedOps"] for s in samples),
                    batches=len(samples),
                    resolved=all(s["resolved"] for s in samples),
                )
            )
        else:
            require(
                result["selection"]["id"] == plan["case"]
                and result["selection"]["variant"] == (plan["variant"] or "")
                and result["selection"]["levels"] == loads
                and result["selection"]["revision"] == 1
                and (not plan["foreground"] or not result["lostFocus"])
                and result["status"] == "complete"
                and result["retirement"]["code"] == 0
                and not result["hiddenDuringRun"]
                and (result["width"], result["height"], result["dpr"])
                == (*extent(plan["case"], loads), 1)
                and [item["load"] for item in result["levels"]] == loads,
                "incomplete browser result",
            )
            for index, item in enumerate(result["levels"]):
                require(item["status"] == "complete", "invalid browser work")
                stamps = item["stamps"]
                data = summarize_stamps(stamps, intervals=plan["intervals"], load=item["load"])
                renderer = result["renderer"] or "unknown"
                software = any(
                    word in renderer.lower() for word in ("swiftshader", "software", "llvmpipe")
                )
                rows.append(
                    dict(
                        process=ordinal,
                        load=item["load"],
                        phase=(
                            "isolated"
                            if plan["case"] == "gpu.pixels"
                            else (
                                "recovery"
                                if plan["protocol"] == "survey" and index == len(loads) - 1
                                else "ascending"
                            )
                        ),
                        callbackMs=data["meanMs"],
                        buildToDrawMs=median(s["buildToDrawNs"] for s in stamps[1:]) / 1e6,
                        renderer=renderer,
                        browser=result["browser"],
                        software=software,
                        qualification=(
                            "unqualified"
                            if software
                            or renderer == "unknown"
                            or result["lostFocus"]
                            or not plan["foreground"]
                            else "foreground"
                        ),
                    )
                )
    require(rows, "empty result")
    from Analyzer.report import _new_output

    output = _new_output(run)
    with (output / "levels.csv").open("w", newline="") as stream:
        writer = csv.DictWriter(stream, fieldnames=rows[0].keys())
        writer.writeheader()
        writer.writerows(rows)
    title = escape(f"{plan['case']} · {plan['variant'] or 'default'} · {plan['protocol']}")
    html = f'<!doctype html><meta charset="utf-8"><title>{title}</title><h1>{title}</h1>'
    if plots:
        import matplotlib

        matplotlib.use("Agg")
        from matplotlib import pyplot

        fig, axis = pyplot.subplots(figsize=(9, 4), layout="constrained")
        field = "nsPerOp" if micro else "callbackMs"
        for phase in sorted({item["phase"] for item in rows}):
            values = [item for item in rows if item["phase"] == phase]
            axis.scatter([r["load"] for r in values], [r[field] for r in values], label=phase)
        axis.set(
            xlabel="Load",
            ylabel="ns / operation" if micro else "Post-draw interval (ms)",
            title=title,
        )
        axis.legend()
        for suffix in ("png", "svg"):
            fig.savefig(output / f"observations.{suffix}")
        pyplot.close(fig)
        html += '<img src="observations.svg" alt="Per-process observations">'
    html += (
        '<p><a href="levels.csv">Observations</a></p><table><tr>'
        + "".join(f"<th>{escape(key)}</th>" for key in rows[0])
        + "</tr>"
    )
    for row in rows:
        html += (
            "<tr>" + "".join(f"<td>{escape(str(value))}</td>" for value in row.values()) + "</tr>"
        )
    (output / "index.html").write_text(html + "</table>", encoding="utf-8")
    store_json(
        output / "summary.json",
        {"schemaVersion": 1, "observations": rows, "planHash": seal["planHash"]},
    )
    print(output / "index.html")
    return 0
