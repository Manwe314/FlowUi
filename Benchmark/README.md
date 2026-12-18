# FlowUi benchmarks

[Benchmark](CMakeLists.txt) is a standalone consumer of a FlowUi checkout. The library build and installed SDK have no dependency on this directory. The optional GitHub job skips its benchmark steps if [run.py](run.py) is absent.

## Choose a starting point

| Goal | Start with | What you need |
|---|---|---|
| Check that the harness works | `run --suite smoke --tests --no-plots` | A source checkout and build tools. No desktop required. |
| Find how much UI work fits in a frame | `ramp --case layout.tiles` | A visible Vulkan desktop with Immediate presentation support |
| Explain a slowdown | `diagnose --run` with a saved native survey | A matching checkout and a desktop capable of running the profiling build |
| Explore the available tests | `run --suite full --plan-only` | Python and the checkout. This only writes a plan. |

A **case** defines the work, such as drawing a grid of tiles. A **load** is the amount of work, such as 256 tiles. A **profile** selects the build and runtime settings. A **protocol** defines how often to repeat each load and when to measure it. A **suite** groups these experiments. A **campaign** is one saved run.

## Set up the checkout

Run commands from the **repository root**, the directory containing `Benchmark/`. Use Python 3.10 or newer. To build runners, install CMake 3.25 or newer, Ninja, a C++23 compiler and the [FlowUi build dependencies](../CMakeIntegration.md) for your target. Start in a shell where your compiler is available. For MSVC, use a Visual Studio developer shell.

```sh
git submodule update --init --recursive
```

Choose a writable output directory with room for builds and raw measurements. The examples below use a directory under your user profile. You can substitute a path on another drive. Set the variables once per shell.

**POSIX shell**

```sh
out="$HOME/flowui-benchmarks"
export FLOWUI_BENCH_ROOT="$out"
python3 -m venv "$out/venv"
. "$out/venv/bin/activate"
```

**Windows PowerShell**

```powershell
$out = Join-Path $HOME "flowui-benchmarks"
$env:FLOWUI_BENCH_ROOT = $out
py -3 -m venv "$out/venv"
& "$out/venv/Scripts/Activate.ps1"
```

The remaining examples use `python` from the activated environment. If you skip the virtual environment, use the Python 3 command available on your system. The command-line driver and text reports use only the Python standard library.

## First run

```sh
python Benchmark/run.py list
python Benchmark/run.py plan --suite core --profile native-immediate
python Benchmark/run.py run --suite smoke --tests --no-plots --output "$out/smoke"
```

Open `$out/smoke/index.html` in a browser. The smoke suite builds two runners, runs their CTest checks and launches short experiments. The recording runner inspects drawing commands without displaying a window. The microbenchmark runner times individual CPU operations. A successful smoke run verifies the harness and those operations. Use a native ramp to measure frame performance.

To add charts, install [the plotting packages](requirements.txt) and regenerate the report from the saved measurements.

```sh
python -m pip install -r Benchmark/requirements.txt
python Benchmark/run.py report --run "$out/smoke"
```

For reproducible installs on CPython 3.10 with manylinux x86-64 wheels, you can use [requirements.lock](requirements.lock) in place of `requirements.txt`.

### Where results go

* `--root` takes precedence over `FLOWUI_BENCH_ROOT`. If neither is set, the driver uses `.flowui/agentic/verification/benchmarks` in the checkout.
* The driver caches builds in `builds/` and creates a new `runs/<id>/` for each campaign. Use the printed path or generated ID with `--run`.
* **An explicit `--output` must name a new directory.** To repeat an example, change its output name or omit `--output` and use the printed path in later commands.
* Keep the entire campaign directory for offline analysis. You can remove cached builds to reclaim space. Resuming a campaign requires the original binary identity. The driver never purges earlier campaigns.

## Find a limit and explain it

Use a Vulkan desktop with space for a 1280 × 840 framebuffer at 1×. Keep the window visible. Start with the same application at increasing loads.

```sh
python Benchmark/run.py ramp --case layout.tiles --profile native-immediate --output "$out/survey"
python Benchmark/run.py point --case layout.tiles --load 1024 --protocol confirm
python Benchmark/run.py refine --run "$out/survey" --output "$out/confirmed"
python Benchmark/run.py diagnose --run "$out/survey" --loads 64,4096 --mode performance --output "$out/profile"
python Benchmark/run.py report --run "$out/survey"
```

Three independent applications each visit 64, 128, 256, 512, 1,024, 2,048 and 4,096 tiles and return to 64. Each step stabilizes twice, warms for 60 frames, records a starting observation and collects 240 intervals. A complete survey measures 5,760 intervals. Two successive completed ascending levels under 15 FPS stop escalation and permit recovery. Wrong geometry, unavailable requested presentation mode, rejected work and failure to retire invalidate the affected measurement.

Open the printed `analysis/v1/index.html` for the first report. Replays produce new versioned analysis directories. Check the first miss, worst interval, late streaks, whole-level and final-60 FPS and the return to base. The report links to CSV tables, raw evidence, SVG and PNG plots and JUnit results. Recorded turns use microseconds. Microbenchmarks use nanoseconds per operation. Browser callback timing, native post-draw cadence and physical display timing are distinct. **A passing native ramp cannot certify physical display FPS.**

Refinement requires a complete native Immediate survey. A crossing gets fresh endpoint confirmations and up to six legal midpoints. Mixed or non-monotonic results prompt a history check. Passing the entire ladder gives a lower bound. The driver never invents an untested crossing. Use `--loads` for specific points or `--start 100 --maximum 3000 --factor 2` for a new geometric ladder. Each change produces a new plan identity.

A diagnostic capture repeats selected loads in a separate optimized build with FlowUi developer tools enabled. Choose loads that completed successfully in the survey. Available modes are `performance`, `verify`, `memory` and `visual`. See [profiling and operation benchmarks](Diagnostics/README.md) for the controls, attribution, screenshot checks and evidence limits. Capture overhead belongs to the replay. The original timing series stays intact.

## Select work

| Command after `python Benchmark/run.py` | What it does |
|---|---|
| `run --suite full --plan-only` | Write the [workload matrix](Protocols/matrix.py), build selections, estimated process and observation counts, and exclusions. No applications start. |
| `run --suite pilot` | Run the standard native tile survey. |
| `run --suite core --output "$out/core"` | Run the 15 representative native workloads, including text, input, image streaming and concurrent windows. |
| `run --suite portable` | Run bounded recording ladders and calibrated CPU operations. |
| `run --suite limits --run "$out/core"` | Refine eligible surveys and exercise boundary and recovery cases. Soaks require explicit confirmed loads. |
| `run --suite diagnostics --run "$out/core"` | Select matching native parents and execute supported replays and Dev operations. |
| `run --suite browser --foreground` | Run supported WebGL scenes in Chromium using the active Emscripten toolchain. |
| `run --suite full` | Execute locally available assignments. This includes many builds and long runs. Inspect the dry plan first. |
| `resume --run "$out/survey"` | Reuse intact whole processes with the same plan, binary and machine in a new campaign. Repeat failed or missing sweeps. |
| `merge --inputs "$first" "$second"` | Verify seals and assemble separate results from two runs of the same suite. Machine results stay separate. |

The suite index, `suite.json`, `coverage.json` and `junit.xml` retain complete, failed, unavailable and unattempted assignments. Estimates cover fixed samples. Warmup, construction, capture overhead and adaptive refinements can increase elapsed time and storage. Use `--profile` to filter a suite and `--jobs` to cap build parallelism. The local coordinator serializes campaigns. Other applications can still affect timings.

Examples of individual experiments follow.

```sh
python Benchmark/run.py ramp --case controls.mixed --variant changing
python Benchmark/run.py ramp --case layout.tiles --protocol history --loads 64,512,4096
python Benchmark/run.py run --case input.rate --profile native-immediate --loads 125,1000
python Benchmark/run.py run --case input.overflow --profile recording
python Benchmark/run.py run --case text.edit --variant multibyte --profile recording
python Benchmark/run.py run --case lifecycle.start --variant reopen --profile native-immediate
python Benchmark/run.py run --case micro.keys --variant mismatch
python Benchmark/run.py ramp --case gpu.pixels --variant tiles
python Benchmark/run.py run --case font.first --profile native-runtime-baking
python Benchmark/run.py run --case pressure.recover --variant images
python Benchmark/run.py run --case build.cost --variant static --jobs 4
```

Use `run --case pressure.soak --variant list.scroll --loads 1000,10000` only if those levels have already been checked on your device. Each load runs for 30 minutes. Other supported subjects are `image.stream` and `input.drag`. The writer rotates bounded ten-second chunks with a shared boundary observation. Check memory, pending work and timing drift together. Resident memory growth alone cannot establish a leak.

## Archive and restore a run

Archive a completed frame run for later review. The [archive command](python/flowbench/archive.py) checks the original evidence, regenerates a report in a private copy and bundles the raw campaign with the replay code. It leaves the source run intact. Keep the SHA-256 digest separately with the reviewed revision. A snapshot of a dirty checkout stays provisional. No archive is automatically approved as a reference. Review logs and local paths before sharing it.

```sh
python Benchmark/run.py archive --run "$out/survey" --output "$out/frozen"
python -m zipfile -t "$out/frozen/campaign.zip"
python -m zipfile -e "$out/frozen/campaign.zip" "$out/restored"
python "$out/restored/Benchmark/run.py" report --run "$out/restored/campaign" --no-plots
```

The ZIP test checks file integrity. Before extracting a transferred archive, compare its SHA-256 digest with the separately saved digest. Use `sha256sum` on Linux, `shasum -a 256` on macOS or `Get-FileHash -Algorithm SHA256` in PowerShell.

## Compare changes

Set `$first` and `$second` to the two saved run directories for `compare` or `merge`. Use `compare --base "$first" --candidate "$second"` for matching saved frame campaigns. Incompatible workloads, environments, protocols, builds or surfaces are rejected. The result is observational. For a fresh paired experiment keep this benchmark tree fixed and pass two FlowUi checkouts. A useful control uses the same checkout twice.

```sh
python Benchmark/run.py pair --base . --candidate . --case layout.tiles --load 64
```

The driver runs ten AB and ten BA pairs in seeded random order. It resamples whole p95 differences 10,000 times and reports the median change and 95% interval against the larger of 0.20 ms and 5% of the reference. Dirty sources cannot qualify a paired decision. An interval crossing the allowance stays inconclusive. Use `report --run` on the paired directory to verify all 40 processes and rebuild the comparison table and graph offline.

By default, performance misses are visible observations. `--enforce` requests an absolute throughput and no-late-interval check on eligible frame data, or the paired decision for `pair`. Exit codes include 2 for invalid requests, 3 for unavailable or insufficient evidence, 4 for execution or verification failure, and 5 for an enforced miss. Missing data cannot qualify a budget. A suite can complete many assignments and still return a nonzero status.

## Architecture and builds

| Layer | Where to work |
|---|---|
| Profiles | [Named settings](Profiles/profiles.json), [renderer settings](Profiles/Operation.hpp) and [CMake resolution](cmake/Profiles.cmake) define compatible builds and runtime alternatives. |
| Workloads | [Tiles](Workloads/Tiles.cpp), [scenes](Workloads/Scene.cpp), [input](Workloads/Input.cpp), [lifetime](Workloads/Lifetime.cpp) and [CPU operations](Workloads/Operations.hpp) generate work and verify the resulting state. |
| Protocols | [Protocols](Protocols/protocols.json), [sweeps](Protocols/sweeps.py), [event clock](Protocols/Schedules.hpp) and [matrix](Protocols/matrix.py) control schedules, safety limits, alternatives and repetitions. |
| Analyzer | [Validation](Analyzer/validate.py), [metrics](Analyzer/metrics.py), [limits](Analyzer/limits.py), [plots](Analyzer/plots.py) and [reports](Analyzer/report.py) consume stored evidence offline. |

[The coordinator](python/flowbench/suite.py) builds before measuring, freezes the [plan](python/flowbench/plan.py), and [supervises](python/flowbench/execute.py) each process. C++ owns the real-time loop. A frame run retains build facts, machine metadata, launch commands, level tables, logs, result receipts, hashes and raw stamps. Specialized operations use their own receipts and units. [Build cost](python/flowbench/cost.py) uses five disposable source copies per variant, measures clean, no-op and incremental builds, stages the SDK and links a consumer.

### Manual native build

To build manually use a unique binary directory per configuration. Point `--source` or `BENCH_FLOWUI_SOURCE` at another checkout to change the library under test. Recording and CPU runners use the repository's recording provider. A source build with those test sources is required.

```sh
cmake -S Benchmark -B "$out/native" -G Ninja -DBENCH_PROFILE_NAME=native-immediate
cmake --build "$out/native" -j 4
ctest --test-dir "$out/native" --output-on-failure
python Benchmark/run.py ramp --case layout.tiles --runner "$out/native/bin/flowui_bench_native"
```

On Windows, append `.exe` to the runner path.

### Browser runs

Activate the Emscripten SDK in the same shell and confirm that `emcmake` is available. Install [the browser dependencies](requirements-browser.txt). The runner looks for Chromium or Google Chrome on the system, then falls back to Playwright’s Chromium.

```sh
python -m pip install -r Benchmark/requirements-browser.txt
python -m playwright install chromium
python Benchmark/run.py build --profile browser
python Benchmark/run.py run --suite browser --foreground
```

Headless automation permits software rendering and records the browser and renderer. A foreground run also checks focus. Each `gpu.pixels` size starts in its own browser or native process. The quads variant spans five framebuffer sizes. The tiles and glyphs variants keep 4,096 items fixed at 1080p and 4K. The [public consumer](cmake/InstalledConsumer/CMakeLists.txt) provides a separate installed SDK check.

## Add a workload

To add a scene, declare its version and legal levels under Workloads, add the generator and an independent [oracle](Workloads/scenes.py), register it in [CMake](cmake/Scenes.cmake) and the [matrix](Protocols/matrix.py), then test both successful work and corrupted evidence. Change the revision when the work or fixture changes. Run a small point and a boundary point on each supported host.

## Coverage and automation limits

The [implementation plan](../BenchmarksImpl.md) defines a larger qualification target. The matrix lists 51 runtime cases and the build experiment. A listed obligation can be unavailable. The dry plan records the reason for each excluded assignment.

* Input demand uses a normalized sink on the application thread. Drag sends a virtual focus event before the first press if necessary. Later loss of capture invalidates the run. Idle wake uses an independent timer and GLFW wake followed by a targeted click on that thread. Editing measures field operations with private paste data. OS event latency, system clipboard and final glyph display are separate measurements.
* The browser adapter covers frame scenes and isolated framebuffer sizes. Browser-specific input rate, wheel, popup, first-use, startup, idle and viewport replacement drivers remain unavailable. Refinement and Agentic replays for `input.rate`, `text.edit` and `windows.concurrent`, the baked-changes comparison and automated installed-SDK timing are also excluded. If `viewport.common` reports `RendererConfigurationInvalid` during Vulkan initialization, inspect the process log. That level has no valid timing result.
* Full plans include separate Dev builds for timing ceilings 0 through 3, a Clay capture build and controls for GPU timestamps, memory and errors. The primary `dev.observer` experiment uses one Balanced build for its runtime controls. Runtime font baking changes the build selection. The first-use experiment still measures supported glyphs of the startup face.
* The [CMake workflow](../.github/workflows/cmake.yml) and [documentation workflow](../.github/workflows/docs.yml) accept tag pushes and manual dispatch. Ordinary branch pushes do not start either workflow. The first job checks whether the revision is reachable from `origin/main`. Other jobs are skipped for unrelated tags. Hosted CI checks the portable smoke path and retains its reports for seven days. It makes no hardware performance decision.
