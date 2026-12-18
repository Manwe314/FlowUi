# FlowUi verification

Start at the repository root with a C++23 compiler, Ninja, CMake 3.25 or newer, Python 3.10 or newer and the recursive submodules. The [runner](ci/run.py) configures and builds the selected project before asking CTest which cases it can run. The [profile list](ci/profiles/__init__.py) defines what each build must provide independently of CTest.

```sh
python3 -B tests/ci/run.py plan --profile recording-debug
python3 -B tests/ci/run.py run --profile recording-debug
python3 -B tests/ci/run.py run --profile recording-deferred-release
python3 -B tests/ci/run.py run --profile recording-debug --case flowui.app.editor.reorder
```

Use `--jobs 3` to limit parallel work. The runner creates a new evidence directory for every attempt under `.flowui/agentic/verification/tests/<profile>/<run>/`. Pass `--output "$scratch"` to put builds and results together in a temporary directory instead. The printed CTest command includes the build directory. Use `--build-dir "$build"` only for a matching toolchain and configuration. A focused selection is partial and cannot satisfy the full profile.

## Choose a boundary

| Profiles | What runs |
|---|---|
| `recording-debug`, `recording-release`, `recording-deferred-debug`, `recording-deferred-release` | Portable contracts, recording host, resource preparation and recovery, pointer routing, editor journeys and generated sequences. Native graphics headers are forbidden. |
| `recording-minimal`, `recording-font`, `recording-viewport`, `providers` | FSEL and icons disabled, runtime font baking using Inter, CPU viewport byte checks, and an alternate content provider application respectively. |
| `native-portable` | Build native Release and run the selected portable cases. |
| `native-debug`, `native-release`, `native-shared`, `native-no-interop`, `native-baked` | Native lifecycle and input, with private contract checks where available. Linux static builds also exercise real Vulkan failure paths. The baked profile uses a clean source view without the developer's active manifest. |
| `native-dev`, `native-dev-no-clay` | Dev and Agentic with Clay capture enabled or disabled, including live CLI, MCP, cancellation, verification and screenshots. |
| `resources-source`, `resources-installed`, `installed`, `installed-shared` | Asset packaging and isolated SDK consumers, including mismatch probes, relocation and restart. Linux file activity checks need `strace`. |
| `asan`, `tsan`, `coverage`, `fuzz`, `fuzz-schema` | Clang ASan with UBSan, concurrent storage under TSan, LLVM branch and region reporting, and two 10,000-run libFuzzer campaigns starting from the [corpus](corpus). The first explores paths, UTF-8 and numeric input. The second links the Agentic schema decoder. Select Clang via `CC` and `CXX` and provide matching LLVM tools. |
| `browser` | Emscripten, Playwright and Chromium. Verify input, canvas resize, image evidence and session retirement. See the [workflow](../.github/workflows/verify.yml) for versions and provisioning. |

### Desktop and installed applications

Linux desktop cases inject actual keyboard and pointer events. Use a disposable display with XTest and a Vulkan device. Set `FLOWUI_EDITOR_ISOLATED_DISPLAY=1` only inside that display. For the Dev profiles, install the [MCP dependencies](../tools/flowui-agent-mcp/requirements.lock) into the Python environment selected by CMake. A software Vulkan device is useful for local checks. The qualified hardware job requires a reviewed reference set on its designated runner.

```sh
xvfb-run -a -s "-screen 0 1600x1000x24" env FLOWUI_EDITOR_ISOLATED_DISPLAY=1 \
  python3 -B tests/ci/run.py run --profile native-dev
```

To check a static SDK, set `scratch` to a new directory. Use `native-shared` and `installed-shared` for the shared SDK.

```sh
python3 -B tests/ci/run.py run --profile native-portable --output "$scratch" --build-dir "$scratch/native"
cmake --install "$scratch/native" --prefix "$scratch/original"
mv "$scratch/original" "$scratch/moved SDK"
python3 -B tests/ci/run.py run --profile resources-installed --output "$scratch" --sdk "$scratch/moved SDK"
xvfb-run -a -s "-screen 0 1600x1000x24" env FLOWUI_EDITOR_ISOLATED_DISPLAY=1 \
  python3 -B tests/ci/run.py run --profile installed --output "$scratch" --sdk "$scratch/moved SDK"
```

## Read a failure

1. Open `summary.md` and follow the failing case to `result.json`. Check the first assertion, entered and completed steps, required checkpoints, cleanup and recent observations. The ordered trace is in `events.jsonl`. Use `tests.xml` and `ctest.log` for process exits, timeouts and sanitizer diagnostics.
2. Run the printed replay command. Supply the original compiler, build directory and relocated SDK when applicable. Replay checks the source, effective configuration, executable and fixture identities and runs only a locally registered case. A reproduced defect still returns a failure. A different first failure or a clean rerun is reported separately.

   ```sh
   python3 -B tests/ci/run.py replay --bundle "$run/cases/flowui.app.editor.generated/replay.zip" --build-dir "$build"
   ```

3. Generated failures carry the original and minimized traces. Replay feeds the original sequence back to the model. Promote the reduced sequence to a named regression. To explore another deterministic set, set `FLOWUI_TEST_TRACE_SEED` to an unsigned 32-bit integer before a full run. Each generated run enumerates legal prefixes to depth four and samples 32 traces of 64 steps.

An inconclusive result, required skip, missing terminal evidence or unexpected registration blocks verification. To validate the CI reconciliation checks in isolation run `python3 -B tests/ci/aggregate.py self-test`. See [visual review and calibration](../docs/agentic-verification.md) before adding a reference. Candidates require a human review of the environment, changed regions and reason. CI never approves them.

## Add a regression

For a pure boundary, start with a named input and expected value in the [value cases](cases/values). Use the [always-on checks](support/Checks.hpp) and [typed result helpers](support/Results.hpp). Check failed operations before accessing a value, then verify the state they must preserve.

For a journey, trace [popup dismissal](cases/editor/Journey.cpp) through these files.

1. Specify the initial record count and ordered gestures in [Actions.hpp](workloads/editor/Actions.hpp). The [model](workloads/editor/Model.hpp) owns stable IDs, ordering and drafts. The [editor](apps/editor/Editor.hpp) renders the actual controls.
2. Reuse an existing gesture where possible. The driver resolves a fresh visible target and uses the [recording](adapters/Recording.hpp) or [desktop](adapters/Desktop.cpp) adapter. It waits for submission progress and later callbacks before testing the outcome.
3. Write an independent expectation. For dismissal, verify zero Delete callbacks and both original rows. The paired activation case proves the underlying button actually works. Exercise a deliberately wrong observation before trusting a new check.
4. Register the case in [apps/CMakeLists.txt](apps/CMakeLists.txt) or its owning project with [flowui_register_case](CMake/RegisterCase.cmake). Declare the expected case and its mandatory checkpoints in [profiles](ci/profiles/__init__.py). For an editor gesture sequence, declare the independent step count in [evidence.py](ci/evidence.py). Increment the workload revision if its inputs or meaning change.
5. Run the case alone, then run each affected full profile. Verify clean retirement and the absence of unexpected callbacks or writes. Keep the fixture and all observation logic under `tests/`.

The [implementation plan](TestsImpl.md) records the design and migration decisions. The [recording provider](RendererTests/recording/Providers.cmake) is also used by the benchmark hosts. Keep reporting, timing policies and application oracles out of that module.
