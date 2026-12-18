# Standard element helpers

Include [FSEL.hpp](include/FSEL.hpp) for `FlowUi::FSEL`. With the `FLOWUI_FSELI` build option enabled, `FLOWUI_CONFIG_FSELI` is true, the public Flow header includes FSEL and startup registers and activates the `"default"` variant of `FSELTheme`. Use the checked [ThemeManager](docs/api/theme_manager.md) API to register your own variants. Theme font sizes use points and layout dimensions use layout pixels.

Pass a definition tag such as `FlowUi::FSEL::kButton` to `UiManager::createElement()`. The [element builder and context reference](docs/api/elements.md) covers drawing, identity, state and resources. Keep model pointers, text views, spans and action resources valid for the frame and for any invocation that uses them.

## Resource constructors

| Declaration | Behavior |
| --- | --- |
| `ComboBoxResources() = default` | Empty open/closed icon references. |
| `explicit ComboBoxResources(AppService& app)` | Resolve available semantic disclosure icon keys from the owning app. |
| `NumberInputResources() = default` | Empty increment/decrement icon references. |
| `explicit NumberInputResources(AppService& app)` | Resolve available semantic numeric icon keys from the owning app. |

Here `application` is an `AppService&`. These direct constructors throw `FlowUiException` on service or icon lookup errors. Missing keys and builds without icon support leave the corresponding references empty. The references do not extend icon or GPU lifetimes.

Normal resource preparation caches one immutable payload per definition across instances. Register standard artwork before the first request. Removing an icon invalidates its handle. Registering a replacement under the same key leaves the cached handle stale, so supply fresh per-instance overrides when changing artwork later.

```cpp
FlowUi::FSEL::ComboBoxResources comboArtwork{application};
FlowUi::FSEL::NumberInputResources numericArtwork{application};
```

See [ComboBox.hpp](include/FSEL/ComboBox.hpp), [NumberInput.hpp](include/FSEL/NumberInput.hpp) and [standard icon registration](docs/api/resources.md#registerstandardicons). These constructors can propagate errors to the enclosing application boundary.

## Slider visibility functions

Include [Slider.hpp](include/FSEL/Slider.hpp). All three functions are `[[nodiscard]] constexpr` and `noexcept`:

```cpp
SliderVisualParts operator|(SliderVisualParts left, SliderVisualParts right) noexcept;
SliderVisualParts operator&(SliderVisualParts left, SliderVisualParts right) noexcept;
bool hasSliderVisualPart(SliderVisualParts parts, SliderVisualParts part) noexcept;
```

`|` combines masks, `&` intersects masks, and `hasSliderVisualPart()` tests whether **any** requested bit is present. `None` always tests false; a composite requested mask does not require every bit. These helpers do not validate unrelated bits introduced through casts.

```cpp
constexpr auto trackAndThumb = FlowUi::FSEL::SliderVisualParts::Track |
                               FlowUi::FSEL::SliderVisualParts::Thumb;
static_assert(FlowUi::FSEL::hasSliderVisualPart(
    trackAndThumb, FlowUi::FSEL::SliderVisualParts::Thumb));
static_assert((trackAndThumb & FlowUi::FSEL::SliderVisualParts::Fill) ==
              FlowUi::FSEL::SliderVisualParts::None);
```

## Definition hooks

Standard elements use the `buildElement` or `constructElement` hooks and interaction contexts described in [element concepts](docs/api/elements.md). The framework supplies callback-scoped contexts and frame state. Call `draw()` on the builder for a self-contained control or pair `construct()` with `ui.drawConstructed()` for a container.

| Control family | Behavior |
| --- | --- |
| [Box](include/FSEL/Box.hpp), [Spacer](include/FSEL/Spacer.hpp), [Label](include/FSEL/Label.hpp), [ProgressBar](include/FSEL/ProgressBar.hpp) | Lay out children, reserve space, render text or display progress. |
| [Button](include/FSEL/Button.hpp), [Checkbox](include/FSEL/Checkbox.hpp), [Switch](include/FSEL/Switch.hpp) | Arm on press and activate or toggle on an eligible release while enabled. The separate `FlowUi::Button` invokes on press. |
| [RadioChoice](include/FSEL/RadioChoice.hpp), [SelectableSurface](include/FSEL/SelectableSurface.hpp) | Select on an eligible release. RadioChoice writes the bound choice before notification. |
| [ComboBox](include/FSEL/ComboBox.hpp), [PopupSurface](include/FSEL/PopupSurface.hpp) | ComboBox opens a list and commits a released option. PopupSurface hosts custom content using [popup placement and dismissal](docs/api/popup_manager.md). |
| [TextInput](include/FSEL/TextInput.hpp), [TextArea](include/FSEL/TextArea.hpp) | Single-line and multiline editing. The content owns selection presses. The frame consumes hover and blocks presses on padding. |
| [NumberInput](include/FSEL/NumberInput.hpp), [DragValue](include/FSEL/DragValue.hpp) | NumberInput routes presses separately to text and step buttons. The frame consumes hover and blocks other presses. DragValue supports horizontal dragging and text editing. Both offer signed, unsigned and floating-point tags. |
| [Slider](include/FSEL/Slider.hpp), [SplitterHandle](include/FSEL/SplitterHandle.hpp) | Drag a borrowed numeric value or resize a target extent. A missing target disables interaction and blocks pointer input. |

For text controls, `Live` publishes edits before `onChanged`. Under `OnCommit` this notification may precede publication, which happens on dirty focus loss or submission. Only an edited session fires `onCommit`. Submission fires `onSubmit` even for a clean session, after any commit. See [text synchronization and actions](include/FSEL/internal/TextFieldCommon.hpp).

Slider sorts the endpoints and uses [0, 1] if either is nonfinite. It clamps before snapping to a positive finite `roundingStep` measured from the lower bound and preserves both endpoints. A sampled release fires `onCommit` even outside the slider or with an unchanged value. Disablement or lost capture ends the drag without a commit.

Most frame and field operations return direct values. Standard elements use `FlowUi::ValueOrThrow` for checked theme, resource or named-identity results where they have no local fallback. See [checked results and direct calls](docs/api/result_handling.md), [ValueOrThrow](docs/api/values.md#colors-and-valueorthrow) and [element scope cleanup](docs/api/elements.md).
