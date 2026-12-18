# The next introduction to FlowUi

*Editorial proposal for the [repository README](README.md) · 16 December 2026 · Based on the development checkout*

**I would introduce FlowUi by asking a developer to change the same slider twice.** First drag Volume down to 25%. Then open the inspector and reverse the direction of that slider. The thumb moves from a quarter of the way along the track to three quarters. The meter still reads 25%.

```text
                 After dragging           After reversing the slider
Meter            ███░░░░░░░░░  25%        ███░░░░░░░░░  25%
Volume           ━━━●────────  0.25       ────────●━━━  0.25
```

The first change belongs to the application. The second belongs to the interface. Now imagine you're building an editor. You've opened a particular document, scrolled to a long line and narrowed the window until the layout breaks. A restart means recreating those conditions before you can judge a fix.

**The benefit to sell is keeping the problem on screen while you try a change.** For a parameter the developer has exposed, FlowUi lets them do exactly that. The slider makes this benefit easy to see. The document explains why anyone would care.

## What changed enough to justify a new introduction

The opening argument has survived almost intact since the June checkout (`39055aee`). The [first paragraph](README.md#L3) names the ingredients. The next one explains where the headers live. Then [What is FlowUi?](README.md#L15) starts the introduction again, [Why Use FlowUi?](README.md#L21) starts with other libraries, and the reader meets ten feature bullets and five dependencies before seeing [a program](README.md#L54). That program paints a solid rectangle. It establishes that the renderer works and leaves almost everything distinctive about FlowUi invisible.

The history explains why simply updating that list would fail.

| What the repository gained | How it changes the reader's decision |
|---|---|
| [May's baseline](CHANGELOG.md#L65) already had typed elements, runtime editing and a Vulkan renderer. [August](CHANGELOG.md#L19) added themes, multiple windows and shared storage. | The interesting question became what survives between frames and what two windows can share. The example of [two windows reading one string](example/main.cpp#L101) answers that better than naming the storage system. |
| From August through November, the standard controls, inspector, performance and memory views, Changes and Catalogue took shape. | A developer can start with an existing control, understand its behavior and try a local edit. The [slider's own drag state](include/FSEL/Slider.hpp#L178) and the [demo's editable fields](tests/demo/DemoElementSchemas.hpp#L460) give us concrete examples of both sides. |
| November and December brought build-time provider selection, [managed launch](include/FlowUi/Public/Core/BootStrap/Run.hpp#L53) and a [browser build](CMakeIntegration.md#L37). | A new user needs to know who drives the frame and what their machine must support. Vulkan describes the native default. It no longer describes the whole architecture. |

Keep Clay prominent. Someone who already likes Clay can keep composing layouts that way and get working windows, input, text editing, controls and rendering around them. Calling the project a wrapper leaves that reader to guess how much infrastructure they still have to write.

## Who should feel addressed

Write first for **a C++ developer building a desktop tool, editor or data viewer**. They have a model they understand, perhaps a document, a set of measurements or a scene. They want controls around it. The choice they're weighing is whether to assemble input, rendering and debugging around Clay themselves. FlowUi offers those pieces together. In exchange, the native runtime drives the loop, and inspecting custom fields takes a little extra description in C++. That's a concrete trade a developer can evaluate.

There are three plausible ways to lead. Each attracts a different first question.

| Lead with | The question it invites | My decision |
|---|---|---|
| Clay and Vulkan | “Can I put my own rendering inside a layout?” | Name both early. Give the graphics developer a direct route to [viewports](docs/api/viewport_manager.md). Most app authors need to see what they can build before considering a renderer contract. |
| The developer interface | “Is this a visual application builder?” | Show it early, alongside the application. A full-screen inspector alone gives the wrong impression about where UI is authored and which tools ship by default. |
| Writing a tool around your data | “What would my code look like, and how would I change it?” | Lead here. A small piece of code and the running inspector can answer both questions in the same example. |

### The pitch I would test

> FlowUi is an immediate-mode UI runtime for C++23 desktop tools. Describe the interface each frame with Clay layouts and typed controls. Your application owns the data. FlowUi handles windows, input and rendering. With the optional inspector, you can try a different setting on one control while your work stays on screen.

Follow immediately with a quiet line such as **1.0 in development · Native default GLFW + Vulkan 1.3 · MIT**. Put **Run the gallery** and **Build your first app** below it. The first is a jump to instructions on this page. The second leads to the [quick start](docs/tutorials/quick_start.md). The reader who stops here should already know the language, the programming model, the reason to look further and the cost of trying the native build.

“Each frame” explains “immediate-mode” to someone who has never used Clay. “Your application owns the data” needs the example below it. FlowUi *does* retain interaction state. The distinction between a document and its caret is much easier to understand than a blanket claim about stateless UI. Explain which settings are editable at the first demonstration.

## The order I would publish

Use one column. Aim for roughly 400–550 words of public prose, one short C++ example and one shell block. Those are editing budgets. If the first screen needs a table of contents, there are probably too many independent stories.

| Order and proposed heading | What goes there | Why it goes there |
|---|---|---|
| 1 · **FlowUi** | Name once, pitch, status, two links. Keep the title small enough to see the beginning of the demo. | A visitor should be able to decide whether to scroll before downloading an image. |
| 2 · *No heading* | One real gallery detail, caption and an optional link to watch the edit. | A GUI library should show a GUI before asking the reader to evaluate C++ syntax. A caption makes a small, testable claim. |
| 3 · **One value, two controls** | Show the code for the picture. Explain who writes the value and who reads it. Add one sentence on how `FlowUi::run` calls the builder. | The immediate question after seeing the result is how much application code it costs. |
| 4 · **Change a running control** | One instance, one exposed field, one visible effect. Explain the difference between trying an edit and keeping it. | The reader now knows which parameter the inspector overrides and can predict what should stay the same. |
| 5 · **Run the gallery** | Native prerequisites, three commands, the first gesture and the expected result. Include the route to a small standalone project here too. | The early link lets an impatient reader skip straight here. Others arrive with a reason to install the dependencies. |
| 6 · **Where to go next** | A short fit statement, a few task links, browser status, versioned docs and license. | An evaluator can check constraints and a convinced developer can leave the page to build something. End there. |

### How much code earns a place

I would show this reduced version of the [Volume slider](tests/demo/main.cpp#L725) and [progress bar](tests/demo/main.cpp#L842). Label it **Inside a window builder**. It assumes the Flow Standard Element Library (FSEL) and theme are available. The gallery adds layout, labels and drag callbacks. Both controls there are named `"volume"` under different cards. Here the meter gets its own name and the slider's [default direction](include/FSEL/Slider.hpp#L172) is explicit so the reader can find the field in the recording.

```cpp
void drawVolume(FlowUi::UiManager& ui, double& volume) {
    ui.createElement(FlowUi::FSEL::kSlider, "volume")
        .setParameters({.roundingStep = 0.01, .value = &volume, .inverted = false})
        .draw();

    ui.createElement(FlowUi::FSEL::kProgressBar, "meter")
        .setParameters({.value = volume})
        .draw();
}
```

The most useful character in that sample is the **`&`** in `&volume`. The slider can [write the borrowed value](include/FSEL/Slider.hpp#L454). The meter receives [a copy for this frame](include/FSEL/ProgressBar.hpp#L33). The caller can keep that `double` in its own application state. The slider separately remembers whether a drag is in progress. That is enough to explain why an immediate-mode interface can still have memory.

Beside the sample, explain that [`FlowUi::run`](docs/api/app.md#L5) takes a builder that the native runtime calls each frame for that window. Link to a complete program with startup, lifetime and error handling. The inspector needs additional [field descriptions](tests/demo/DemoElementSchemas.hpp#L460). A reader can also try `.inverted = true` in C++ with the tools disabled.

## What the visitor should see

### The still has to work on its own

Use the [Immediate Gallery](tests/demo/main.cpp#L1174). In the captures I reviewed, the two Volume readouts sit together in the right column, with the horizontal slider close to the bottom edge. A full desktop shot shrinks the two numbers that explain the example. Putting the entire developer window beside it makes both windows harder to read.

Capture a fresh native run with enough height for the complete controls. Make one PNG from two equally scaled details, following the sketch at the top of this report. Take the first after the drag and the second after changing the direction. Mark the two states explicitly so nobody reads them as two simultaneous windows. If the labels, thumb or numbers become hard to read at phone width, stack the details vertically.

- **Alt text** could read “Before and after reversing Volume in the inspector, the thumb is on opposite sides of the track. Both meters read 25%.”
- **Caption** could read “Drag Volume and the meter follows. Reverse the slider in Inspect and the meter stays at 25%. The application still owns the same number.”

Link the still to a short recording and put a descriptive **Watch the slider edit** link in the caption. The explanation should work with playback blocked, motion disabled or images missing. Use the same image for the repository preview if the two numbers survive the crop. A full-width logo would spend that space identifying a project whose name is already on screen.

### The recording should answer one question

Can I change this control without touching the model? Record the following sequence on the revision being introduced before publishing the claim.

| Time | Picture and action | What it establishes |
|---|---|---|
| 0–4 s | Start at 0.64 and 64%, drag Volume to 0.25, release and pause on 25%. | Let both values settle. The [gallery draws the bar first](tests/demo/main.cpp#L1267), so avoid a claim about same-frame updates. |
| 4–9 s | Open the separate developer window. In Inspect, select the Slider named `volume` under the sliders card. Keep its type and name legible. | The reader can identify the exact control. Label the two crops **Application** and **Developer window**. |
| 9–14 s | Toggle [`inverted`](tests/demo/DemoElementSchemas.hpp#L463). Hold on the reversed thumb and the unchanged percentage. | [Direction](include/FSEL/Slider.hpp#L381) changes the mapping. At 50% the thumb would stay in the middle and the reader could miss the effect. |

Use captions and a visible pointer. Skip the title sequence, soundtrack and perpetual GIF loop. If the exact edit cannot be reproduced, use a single crop of the initial 0.64 and 64%, end the clip on the real inspection view and describe only what it shows. The slider and meter alone still teach the ownership model.

Give persistence one sentence after the clip. **You can review supported edits in Changes and compile them into a later build.** The [build integration](cmake/FlowUiBaking.cmake#L104) reads a saved manifest and generates C++ in the build tree. The application's source stays untouched. Save the full review, rebuild and relaunch demonstration for the [developer guide](docs/tutorials/developer_mode.md#L139). Show that sequence before claiming a particular edit survives a restart.

### What else deserves visual space

| Candidate | Recommendation |
|---|---|
| [Writing Studio](tests/demo/main.cpp#L1422) | The strongest second image. A selected passage, Soft wrap and the document status show how controls compose into a plausible editor. Put it at the end of the gallery guide and offer **Open writing studio** as the next action in the same binary. Promote it into the README if readers mistake FlowUi for a small widget collection. |
| Performance and memory graphs | Put a real capture in a worked diagnosis with a question, workload, build settings, axes and an interpretation. A frame timeline shows what a developer can investigate. A lone FPS counter or a comparison chart without a repeatable workload invites a speed claim we cannot support. |
| Architecture diagram | In the concepts guide, show one frame from application data through the builder, Clay layout and rendering, with the inspector observing the built UI. On the landing page the two uses of `volume` already explain the relationship that matters. |
| Browser embed | Offer a linked, versioned WebGL 2 playground once a public build reproduces the advertised interaction. Label exactly what runs there. The current [browser test](tests/RuntimeVerification/CMakeLists.txt#L6) runs a small consumer through shutdown. It establishes a different scope from the native gallery and its second window. |

Publish only curated, version-matched assets. Keep raw captures and logs in `.flowui/agentic/`, outside the public links. Check the still and playback from a signed-out view. If the recording disappears, the words, image and commands should still explain the project.

## Make the first click pay off

The [current instructions](README.md#L108) send readers to a release after teaching them the development API. In this repository the local `main` and tag `0.10.0` use `makeApplication` and a manual frame loop. They predate the gallery and the current authoring header. A user following both sets of directions can do everything right and still fail.

**Keep the introduction, source, commands and docs on the same revision.** Publish this story where the demo exists. Give tagged readers a separate link to their matching instructions. The [Doxygen workflow](.github/workflows/docs.yml#L3) publishes from `main` on push, so keep development links relative to the checkout.

For the development page I would offer one native trial from a [recursive checkout](.gitmodules). State the [build requirements](docs/tutorials/quick_start.md#L5) before the commands. Use CMake 3.25+, Ninja, a C++23 toolchain, a system GLFW package, Vulkan development files and either `glslc` or `glslangValidator`. Running the gallery needs a desktop and a compatible [Vulkan 1.3 device](src/FlowUi/Private/Providers/renderer/vulkan/vulkanService/Vk_Context.cpp#L389) with [swapchain maintenance support](docs/portability.md#L137).

```sh
cmake -S . -B build-gallery -G Ninja -DCMAKE_BUILD_TYPE=Debug \
  -DFLOW_UI_DEV_MODE=ON -DFLOW_UI_ENABLE_BAKED_CHANGES=OFF \
  -DCMAKE_POSITION_INDEPENDENT_CODE=ON
cmake --build build-gallery --target flowui_fsel_demo -j 4
./build-gallery/tests/RuntimeVerification/flowui_fsel_demo
```

End the instructions with the thing to try. **Drag Volume and watch the percentage above it. Press Ctrl+Shift+D to open the developer window.** The [gallery enables it](tests/demo/main.cpp#L1619) when compiled with developer support. In a user's own program, [runtime activation](include/FlowUi/Public/Core/BootStrap/configuration/DevToolsConfig.hpp#L57) is a separate choice.

Two flags here are specific to this trial. The [checked-in manifest](.flowui/changes/active.flowchanges#L19) names a header by an absolute path, and the [generator emits that path](tools/flowui-dev-generate/CppCodeGenerator.cpp#L185). Disabling baked changes keeps a first run independent of that machine and leaves live inspection available. Fix the manifest's portability before inviting readers to bake their own edits. Position-independent code resolved a PlutoSVG link failure with the local Clang C and GCC C++ toolchains. Move that workaround to troubleshooting once the shorter command has been checked on a fresh machine.

I built the gallery with GCC 12 and ran `flowui.fsel.demo_smoke` successfully with baking both enabled and disabled. I also syntax-checked the sample and exercised the demo schema through the override engine. Only the selected slider received `inverted = true` and the value remained 0.25. The smoke test and that targeted check leave the actual pointer gesture, inspector UI and saved-edit round trip to verify when recording.

## What to move, cut or keep

- **Keep a short path to a real app.** The gallery uses [test infrastructure](tests/demo/main.cpp#L16). The [standalone example](example/CMakeLists.txt#L15) demonstrates the integration a user should copy. Link it as **Open a second window on the same data**. Type, open the second window and keep typing. The shared string makes the benefit of managed windows visible.
- **Show where one control can lead.** Link **Turn three sliders into an [RGB picker](docs/tutorials/custom_elements.md#L54)** for someone interested in composition. Offer **Draw into a [Vulkan viewport](docs/tutorials/viewports_vulkan_interop.md)** for an app that has its own graphics. Explain that renderer selection happens at build time. Give the [Emscripten and WebGL 2 build](CMakeIntegration.md#L37) a clearly labelled preview link.
- **Move the reference material.** Keep `FlowUi::FlowUi` and `flowui_package_resources` together in [CMake integration](CMakeIntegration.md). Send options to the [glossary](docs/api/configuration-glossary.md#L438), asset deployment to [packaging](docs/portability.md) and the header map to [architecture](docs/internals/architecture.md). Keep [MIT](LICENSE) and a compact acknowledgement of Clay visible. Move the dependency inventory and credits together to the documentation.
- **Give the tools a second page.** Let [developer systems](docs/internals/dev_runtime.md) answer how to diagnose a slow frame or review a change. Link onward to [repeatable interaction checks](docs/agentic-verification.md) for automation users. CLI and MCP setup would make an optional workflow look like a prerequisite for drawing a button.
- **Cut the comparison with Dear ImGui, the repeated introduction and the generic “Why use” section.** Naming a mature alternative first invites a contest with no stated criteria. Readers can make a better choice from how FlowUi treats layout, application data, frame ownership and rendering. Skip badges for unverified platforms and a roadmap above the example.

## Tone and publication decisions

Write like a maintainer showing a colleague a working program. Use “you” for what the developer writes, and name FlowUi or Clay when one of them does the work. Prefer “Try a different slider direction while the app runs” to “iterate faster.” The first tells a reader how to check the claim. Reserve “hot reload” for actual code reloading, “cross-platform” for named, tested configurations and speed claims for reproducible measurements. Drop apologetic words like “niche” too. A clear audience conveys the scope without underselling it.

**Before switching the landing page**, check the path readers will actually follow.

1. Correct the [gallery guide](tests/demo/README.md#L11). It omits `RuntimeVerification` from the [current target path](tests/RuntimeVerification/CMakeLists.txt#L72).
2. Update the [developer tutorial](docs/tutorials/developer_mode.md#L25) from `makeApplication` to the [managed launch used by the quick start](docs/tutorials/quick_start.md#L156).
3. Keep the complete minimal program on [the Doxygen main page](docs/README.md#L77) and redirect the [CMake guide's backlink](CMakeIntegration.md#L17) there before removing the root example. Let the docs page own navigation. In a repository view, its [first quick-start link](docs/README.md#L19) currently adds an extra `docs/` directory.
4. Open every proposed link on the published revision. In particular, include the development checkout's new CMake guide and authoring headers wherever the introduction points to them.

Then put the rendered page in front of one Clay user and one C++ developer new to Clay. After the first screen, ask each what they could build and who owns the value. After the code, ask what will happen to the meter when the slider reverses. Finally let them find the matching build and try it unaided. If they can explain the edit but cannot start the demo, fix the instructions. If they can start it but remember only a gallery of widgets, change the opening image or caption. **The test of this introduction is whether someone can predict what their own code would do and knows where to start.**
