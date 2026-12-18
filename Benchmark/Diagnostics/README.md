# Profiling and operation benchmarks

Use the [benchmark driver](../run.py) from the repository root. Follow [the build instructions](../README.md) to choose a scratch root for builds and output. For example, after a native Immediate ramp has been saved at `$parent`, the following commands replay two loads and recheck the results without launching FlowUi again.

```sh
python3 Benchmark/run.py diagnose --run "$parent" --root "$out" --loads 64,4096 \
  --mode performance --output "$out/timing"
python3 Benchmark/run.py report --root "$out" --run "$out/timing"
```

[The coordinator](agentic.py) verifies the parent campaign and selects complete loads. Without an override it chooses the smallest and largest complete loads, the last passing prefix, first throughput miss, first late interval and first candidate change in slope when available. It checks the generated fixture and family digests, frame slots and presentation settings. Each capture starts in its own process. This tests recurrence at the same load. A particular hitch in the parent and the effects of earlier steps may not recur.

The control runs the matching Dev workload with the capture service off. For each standalone capture [the replay adapter](AgenticReplay.hpp) registers an application scenario and starts a private local endpoint. The coordinator checks process and instance identity before requesting a bounded capture. Each measured application tick must have one matching presentation, one verified action and a matching submission serial. Missing frames, unavailable features, incomplete sections and failed retirement invalidate the replay. The temporary live store is removed. Only inventoried capture files, request data, runner logs and benchmark receipts are retained.

| Mode | Requested evidence | Interpretation |
|---|---|---|
| `performance` | 120 warm ticks and 240 measured ticks with timing | CPU exclusive work and waits per track and GPU queue costs. Agentic can mark all frames as observed and exclude them from clean cadence. |
| `verify` | 120 warm ticks and 240 measured ticks with reduced observer activity | Clean segment counts, elapsed time, nearest-rank p95 and FPS cross-checked against FlowUi. This is a short check. A long release objective requires separate evidence. |
| `memory` | Independent memory replay | Live bytes averaged over observed source segments, time-weighted against the exporter. Sources may overlap. The figure cannot represent total process memory. |
| `visual` | Four independent frame checkpoints in one replay | Checks image identity, dimensions and submission. For tiles, checks background and every tile center against expected RGB including the pulse. |

Open `index.html` at the replay root for control and replay costs. The versioned [analysis report](../Analyzer/report.py) links to it. `diagnosis.json` contains per-load coverage, omitted observations, uncertainty, costs in nanoseconds and changes between matching zones. `contributors.csv` retains CPU track, role, scope, zone ID, total exclusive time and counts. GPU root time is separate. [The timing importer](timing.py) requires a complete hierarchy and consistent direct-child costs. It reports the incomplete application-scope Agentic callback separately and excludes this observer from attribution. It preserves suppressed-zone counters and independent GPU clocks when calibration is missing. Raw parent/child IDs and source locations remain in the capture. The [evidence reader](evidence.py) validates manifest digests, raw rows, producer identities and cadence on offline replay. These checks do not alter the parent run.

For hover, drag and button scenes the [replay adapter](AgenticReplay.hpp) injects each action before the next input poll. It checks the consumed state and previous interaction through the final release. A performance replay lowers the Balanced element retention threshold to zero so the CPU tree includes short parent invocations as well as their callbacks. This increases the capture cost. The importer rejects unmatched parent records.

## Measuring the observer

```sh
python3 Benchmark/run.py run --root "$out" --case dev.observer --loads 64,4096
```

This experiment uses a single optimized Dev binary with a compiled timing ceiling of Balanced. Minimal retains frame timing only. Summary and Balanced increase CPU detail. GPU timestamps, memory and errors are each added to Balanced separately. Default enables all three. Each capture phase then starts a fresh process with default monitoring. Read the control table and follow the individual performance, memory and visual reports. Timings are descriptive and include actual observer cost. To measure a separate compiled ceiling use a filtered matrix such as `run --suite full --profile profile-minimal`. The timing controls use the same tile sequence and retain the selected observer in each plan.

## Developer tool journeys

[The native journey runner](ToolJourney.hpp) drives the production developer components directly inside the benchmark window, using a fresh process per load and variant. Measurements cover semantic actions through post-draw with a separate build duration. They do not measure pointer dispatch or separate tool-window pacing.

| Case | Example arguments | Work and checks |
|---|---|---|
| `dev.inspect` | `--variant inspect` or `--variant catalogue` | Select registered nodes through the inspection controller and verify resolution against a real UI tree. The catalogue variant renders the production selector and verifies a unique matching asset after each query. |
| `dev.theme` | `--variant changed` or `--variant unchanged` | Submit edits through Dev overrides, render the theme inspector, check applied values and clear the override before exit. |
| `dev.history` | `--variant timeline` | Retain measured pre-roll intervals, advance or hold the selected frame, run the macro timeline layout and render its selection label. This measures the command and layout engine. Native viewport rendering, live capture freeze and memory-history interaction remain outside this case. |

## Resource first use

[The resource runner](../Workloads/FirstUse.hpp) measures native Immediate rendering, starting a fresh process for every requested size. Preparation and the first build through post-draw are separate measurements. The next 16 presentations provide a reuse median. Each row links to a receipt alongside the complete CSV.

* `font.first` selects distinct supported glyphs of the already-loaded startup face, excluding fallback indices. It checks the actual submitted text and atlas binding revision. The `cold` and `reuse` variants choose different primary values. Font file loading and runtime baking are separate costs.
* `icon.raster` uses deterministic distinct SVGs at `16px` or `48px`, exact cache sizes, stable texture identities, draw counts and post-timing CPU raster pixel checks. RGBA bytes describe unpadded source payloads. Device transfer traffic and final GPU pixels require independent probes.
