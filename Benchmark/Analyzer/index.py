"""Small offline report with relative links to the original observations."""

from html import escape
from pathlib import Path


STYLE = """
*{box-sizing:border-box}body{margin:0;background:#f4f7f8;color:#18344c;font:16px/1.5 system-ui,sans-serif}
main{max-width:1120px;padding:2rem;margin:auto}h1{font-size:clamp(1.7rem,4vw,2.4rem);margin:.5rem 0}
h2{font-size:1.25rem;margin:2.4rem 0 .6rem}p{margin:.45rem 0}a{color:#006d68;text-underline-offset:.2em}
small{font-size:13px;font-weight:650;letter-spacing:.04em;text-transform:uppercase;color:#466479}
strong{font-variant-numeric:tabular-nums}nav{background:#17324d;padding:1rem 1.4rem}
nav a{color:white;display:inline-block;margin:0 1.1rem .16rem 0}.scroll{overflow:auto}
section,figure{padding:1.2rem 1.35rem;margin:1.25rem 0;background:white;border:1px solid #d6e1e6}
section{border-left:5px solid #00776f}.warn{color:#982043}.muted{color:#536e80}
table{width:100%;border-collapse:collapse;font-size:.92rem;background:white;text-align:left}
th,td{font-variant-numeric:tabular-nums;border:1px solid #e1eaef;padding:.55rem .68rem;white-space:nowrap}
tr:target{background:#fff0ca}th{background:#e5edf1;font-size:.87rem}img{width:100%;height:auto}
figcaption{padding:.35rem 0}.reason{white-space:normal;min-width:9rem;overflow-wrap:anywhere}
code{overflow-wrap:anywhere}details{margin-top:1rem}summary{cursor:pointer}
"""


def text(value):
    if value is None:
        return "—"
    if isinstance(value, float):
        return f"{value:,.3f}"
    return escape(str(value))


def table(headers, rows):
    head = "".join(f"<th>{text(header)}</th>" for header in headers)
    return (f'<div class="scroll"><table><thead><tr>{head}</tr></thead>'
            f'<tbody>{"".join(rows)}</tbody></table></div>')


def row(fields, *, target="", reason=None):
    anchor = f' id="{text(target)}"' if target else ""
    cells = "".join(f"<td>{field}</td>" for field in fields)
    if reason is not None:
        cells += f'<td class="reason">{text(reason)}</td>'
    return f"<tr{anchor}>{cells}</tr>"


def _findings(summary):
    bound = summary["limits"]
    explanations = {
        "at_least": f'Every tested load met 60 FPS through {bound["highestPass"]}.',
        "below_minimum": f'The first tested load of {bound["firstBelow"]} already fell below 60 FPS.',
        "bracketed": f'Tested 60 FPS interval {bound["brackets"]}. Confirm both ends in fresh processes.',
        "non_monotonic": "A later point recovered. Check load history before claiming a single limit.",
        "unresolved": "Missing or mixed repeats leave the limit unresolved.",
        "unavailable": "This protocol or host cannot establish an uncapped 60 FPS limit.",
    }
    details = [explanations[bound["status"]]]
    for key, label in (("largestComplete", "Largest completed load"), ("lastPass", "Last passing prefix"),
                       ("highestPass", "Highest pass"), ("firstBelow", "First below target"),
                       ("firstHitch", "First late observation at load"),
                       ("firstTerminalDecline", "First weaker terminal verdict"),
                       ("firstFailure", "First incomplete load")):
        if bound[key] is not None:
            load = bound[key]
            details.append(f'{label} <a href="#load-{load}">{load}</a>.')
    if bound["failureReason"]:
        details.append(text(bound["failureReason"]))
    if bound["candidateBends"]:
        details.append(f'Candidate bends at {text(bound["candidateBends"])} need a replay.')
    return " ".join(details)


def _points(primary, recording, suffix=""):
    headers = ["Load", "Repeats", "Mean µs/turn"] if recording else [
        "Load", "Repeats", "FPS", "Final FPS", "60 FPS", "Late", "Longest streak"]
    headers += ["p95 ms", "p99 ms", "Worst ms", "Status"]
    rows = []
    for item in primary:
        load = item["load"]
        fields = [f'<a href="#first-{load}">{load}</a>', f'{item["valid"]}/{item["repeats"]}']
        keys = ["medianMeanTurnUs"] if recording else [
            "medianFps", "medianTerminalFps", "throughput", "late", "longestStreak"]
        fields.extend(text(item.get(key)) for key in [*keys, "medianP95Ms", "medianP99Ms", "worstMs"])
        rows.append(row(fields, target=f"load-{load}{suffix}", reason=item.get("reason", item["status"])))
    return table(headers, rows)


def _levels(run, levels):
    rows, seen = [], set()
    for item in levels:
        process, index = item["processId"], item["levelIndex"]
        directory = Path(process) / "result" / "levels" / str(index)
        links = []
        for label, path in (("Receipt", directory / "level.json"),
                            ("Samples", directory / ("stamps-0.csv" if item.get("chunks") else "stamps.csv")),
                            ("Log", Path(process) / "stderr.log")):
            if (run / path).is_file():
                links.append(f'<a href="../../{text(path.as_posix())}">{label}</a>')
        load = item["load"]
        fields = [text(process.split("/")[-1]), str(index), text(item["phase"]), text(load)]
        fields.extend(text(item.get(key)) for key in ("intervals", "meanMs", "worstInterval",
                                                     "worstMs", "firstLate", "lastLate"))
        fields.append(" · ".join(links))
        rows.append(row(fields, target=f"first-{load}" if load not in seen else "",
                        reason=item["reason"] or item["status"]))
        seen.add(load)
    return table(["Run", "Step", "Phase", "Load", "Intervals", "Mean ms", "Worst action",
                  "Worst ms", "First late", "Last late", "Raw data", "Status"], rows)


def index_html(run: Path, summary, data):
    title = text(summary.get("title", "Incomplete campaign"))
    parts = ['<!doctype html><html lang="en"><meta charset="utf-8">',
             '<meta name="viewport" content="width=device-width, initial-scale=1">',
             f'<title>{title}</title><style>{STYLE}</style><main>',
             f'<small>FlowUi · {text(run.name)} · analysis {text(summary["version"])}</small>',
             f"<h1>{title}</h1>"]
    links = {"../../plan.json": "Plan", "summary.json": "Summary", "junit.xml": "JUnit"}
    if "error" in summary:
        parts.append(f'<p class="warn">{text(summary["error"])}</p>')
    if "limits" in summary:
        links.update({"levels.csv": "Levels", "points.csv": "All series", "limits.json": "Bounds"})
        if "replay" in summary:
            links["../../index.html"] = "Replay"
        if "replay" in summary and (run / "contributors.csv").is_file():
            links["../../contributors.csv"] = "Attribution"
        device = text(summary.get("device", "No qualified device"))
        if "width" in summary:
            device += f' · {text(summary["mode"])} · {summary["width"]}×{summary["height"]}'
        repetitions = "repeat" if summary["repeats"] == 1 else "repeats"
        parts.append(f'<p>{device} · {text(summary["protocol"])} · {summary["repeats"]} {repetitions}</p>')
        parts.append(f'<section><small>{summary["measured"]} of {summary["planned"]} levels · '
                     f'{summary["intervals"]:,} intervals · {text(summary["verdict"]["evidence"])} evidence'
                     f'</small><p>{_findings(summary)}</p>')
        if summary["capacity"]:
            parts.append("<p>Capacity and recovery checks carry no throughput verdict.</p>")
        elif summary["recording"]:
            parts.append("<p>CPU time includes the recording provider and its retained trace history.</p>")
        else:
            parts.append("<p>Post-draw cadence measures producer progress. Physical display timing is unavailable.</p>")
        if "replay" not in summary or not (run / "contributors.csv").is_file():
            parts.append('<p class="muted">Cost attribution requires a separate diagnostic capture.</p>')
        parts.append("</section>")
    parts.append("<nav>" + "".join(f'<a href="{path}">{label}</a>' for path, label in links.items())
                 + "</nav>")
    if "limits" in summary:
        verdict = summary["verdict"]
        parts.append("<p>" + " · ".join(f"{label} <strong>{text(verdict[key])}</strong>" for key, label in
                     (("execution", "Execution"), ("correctness", "Work checks"),
                      ("throughput", "Throughput"), ("noLate", "No late intervals"))) + "</p>")
        parts.append(f'<h2>Load · {text(summary["axis"])}</h2>')
        if summary["capacity"]:
            seen = set()
            rows = []
            for item in data["levels"]:
                load = item["load"]
                keys = ("load", "capacityRejections", "capacityRecovered", "status")
                rows.append(row([text(item.get(key)) for key in keys],
                                target=f"load-{load}" if load not in seen else ""))
                seen.add(load)
            parts.append(table(["Load", "Rejections", "Recovered", "Status"], rows))
        elif summary["protocol"] == "pressure":
            for staircase in range(1, 4):
                parts.append(f"<h2>Staircase {staircase}</h2>")
                parts.append(_points([p for p in data["points"] if p["phase"] == "ascending"
                                      and p["seriesId"].endswith(f"/{staircase}")], False,
                                     f"-{staircase}" if staircase > 1 else ""))
            parts.append("<p>Rate and growth charts show the first staircase. Resource charts include all visits.</p>")
        else:
            parts.append(_points(data["primary"], summary["recording"]))
        parts.append('<p class="muted">Medians across independent processes. Worst is the largest individual interval. '
                     'Gaps retain missing evidence. The final rate uses up to 60 intervals. '
                     'Rolling windows count completions in (start, start + 1 second].</p>')
        for figure in summary["figures"]:
            stem, alt = text(figure["stem"]), text(figure["caption"])
            parts.append(f'<figure><a href="figures/{stem}.svg"><img alt="{alt}" loading="lazy" '
                         f'src="figures/{stem}.png"></a><figcaption>{alt} · '
                         f'<a href="figures/{stem}.csv">CSV</a> · '
                         f'<a href="figures/{stem}.svg">SVG</a></figcaption></figure>')
        parts.append("<h2>Original steps in execution order</h2>")
        parts.append(_levels(run, data["levels"]))
        parts.append('<p>For a chunked soak the samples link opens the first chunk. '
                     'Adjacent files share one boundary observation.</p>')
        parts.append('<h2>Reproduce a point</h2><p>Use a tested load with the original profile and fixture.</p>')
        command = f'python3 Benchmark/run.py point --case {data["plan"]["case"]["id"]} --profile {summary["profile"]}'
        if data["plan"].get("variant"):
            command += " --variant " + data["plan"]["variant"]
        if data["primary"]:
            command += f' --load {data["primary"][0]["load"]}'
        if summary["recording"]:
            command += " --protocol recording"
        parts.append(f"<code>{text(command)}</code>")
    return "".join(parts) + "</main></html>"
