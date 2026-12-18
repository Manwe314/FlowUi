"""Drive one WebGL canvas and require the application to retire cleanly."""

import base64
import os
from pathlib import Path
import shutil
import sys
import tempfile
from contextlib import contextmanager


def require(condition, description):
    if not condition:
        raise RuntimeError(description)


@contextmanager
def browser_environment():
    # Chromium adds a singleton socket below TMPDIR. Long evidence roots exceed
    # Linux's 108-byte socket path limit. Keep the same directory via a short alias.
    directory = tempfile.gettempdir()
    if sys.platform != "linux" or len(os.fsencode(directory)) < 60:
        yield dict(os.environ)
        return
    descriptor = os.open(directory, os.O_RDONLY | os.O_DIRECTORY)
    try:
        yield dict(os.environ, TMPDIR=f"/proc/{os.getpid()}/fd/{descriptor}")
    finally:
        os.close(descriptor)


def capture_canvas(page, name, width, height):
    # Read a browser screenshot, independent of the application and its draw commands.
    png = page.locator("#canvas").screenshot()
    destination = os.getenv("FLOWUI_BROWSER_EVIDENCE")
    if destination:
        output = Path(destination)
        output.mkdir(parents=True, exist_ok=True)
        (output / f"{name}.png").write_bytes(png)
    result = page.evaluate("""async source => {
        const image = new Image();
        image.src = source;
        await image.decode();
        const canvas = new OffscreenCanvas(image.width, image.height);
        const context = canvas.getContext("2d");
        context.drawImage(image, 0, 0);
        const pixel = (x, y) => Array.from(context.getImageData(x, y, 1, 1).data);
        return {width: image.width, height: image.height, inside: pixel(48, 24),
                outside: pixel(130, 80), corner: pixel(94, 44),
                dark: pixel(180, 36), light: pixel(244, 36),
                clipInside: pixel(263, 36), clipOutside: pixel(264, 36)};
    }""", "data:image/png;base64," + base64.b64encode(png).decode("ascii"))
    require((result["width"], result["height"]) == (width, height),
            f"{name} capture extent mismatch {result}")
    # PublicFixture emits an opaque blue rectangle 100 by 50 logical pixels.
    expected = [32, 96, 160, 255]
    require(result["inside"] == result["corner"] == expected and result["outside"] != expected,
            f"{name} protected rectangle is missing or invalid {result}")
    # Blend in linear light and encode to sRGB for the browser screenshot.
    def srgb(linear):
        return round(255 * (12.92 * linear if linear <= 0.0031308 else 1.055 * linear ** (1 / 2.4) - 0.055))

    opacity = 128 / 255
    dark = [srgb(opacity), 0, 0, 255]
    light = [255, srgb(1 - opacity), srgb(1 - opacity), 255]
    require(result["dark"] == dark and result["light"] == light,
            f"{name} incorrect alpha over black or white {result}")
    require(result["clipInside"] == result["light"] and result["clipOutside"] == result["outside"],
            f"{name} clipping moved or leaked {result}")
    print(f"[checkpoint] {name}.blend_clip")
    print(f"[event] {name} {result}")


def exercise(page, path):
    errors = []
    page.on("pageerror", lambda error: errors.append(str(error)))
    page.on("console", lambda message: print(message.text))
    page.set_default_timeout(20000)
    page.goto(path.resolve(strict=True).as_uri())
    page.wait_for_function("""() => window.Module?.testFrame?.sequence >= 2 &&
        Module.testFrame.width === 400 && Module.testFrame.height === 240""")
    capture_canvas(page, "initial", 400, 240)

    page.locator("#canvas").click(position={"x": 40, "y": 20})
    page.wait_for_function("""() => Module.testFrame.presses === 1 &&
        !Module.testFrame.down && Module.testFrame.focused""")
    page.keyboard.type("Flow")
    page.keyboard.insert_text(" λ")
    page.wait_for_function("() => Module.testFrame.text === 'Flow λ'")
    before = page.evaluate("Module.testFrame.sequence")
    page.set_viewport_size({"width": 640, "height": 360})
    page.wait_for_function("""prior => {
        const {sequence, width, height} = Module.testFrame;
        const canvas = Module.canvas;
        return sequence >= prior + 2 && width === 640 && height === 360 &&
               canvas.width === 640 && canvas.height === 360;
    }""", arg=before)
    capture_canvas(page, "resized", 640, 360)
    frame = page.evaluate("Module.testFrame")
    require(frame["text"] == "Flow λ" and frame["presses"] == 1 and not frame["down"],
            f"Text or pointer sequence changed during resize {frame}")
    print(f"[event] browser.input {frame}")
    page.evaluate("() => { Module.flowUiStop(); }")
    page.wait_for_function("() => !Module.flowUiDriver && !Module.flowUiCanvasHost")
    result = page.evaluate("Module.flowUiRetired")
    require(result["code"] == 0 and not errors and page.locator("#error").is_hidden(),
            f"Browser retirement failed with {result}, page errors {errors}")
    require(page.locator("textarea").count() == 0, "The keyboard input host survived shutdown")


def check_page(path):
    try:
        from playwright.sync_api import sync_playwright
    except ImportError:
        print("Browser smoke requires Python Playwright.")
        return 77
    with browser_environment() as environment, sync_playwright() as playwright:
        executable = (shutil.which("chromium") or shutil.which("google-chrome") or
                      shutil.which("chrome") or playwright.chromium.executable_path)
        if not Path(executable).is_file():
            print("Browser smoke requires Chromium or Chrome.")
            return 77
        browser = playwright.chromium.launch(executable_path=executable, env=environment,
                                             args=["--enable-unsafe-swiftshader"])
        try:
            page = browser.new_page(viewport={"width": 400, "height": 240}, device_scale_factor=1)
            exercise(page, path)
        finally:
            browser.close()
    print("[checkpoint] browser")
    return 0


if __name__ == "__main__":
    sys.exit(check_page(Path(sys.argv[1])))
