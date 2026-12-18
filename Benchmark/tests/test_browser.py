"""Check the self-contained page with software WebGL. This test makes no GPU speed claim."""
from pathlib import Path
import shutil
import sys


def check_page(path: Path) -> int:
    try:
        from playwright.sync_api import sync_playwright
    except ImportError:
        print("Browser smoke requires Python Playwright")
        return 77
    with sync_playwright() as driver:
        executable = (shutil.which("chromium") or shutil.which("google-chrome")
                      or driver.chromium.executable_path)
        if not Path(executable).is_file():
            print("Browser smoke requires a Chromium browser")
            return 77
        browser = driver.chromium.launch(executable_path=executable, args=["--enable-unsafe-swiftshader"])
        page = browser.new_page(viewport={"width": 1280, "height": 840}, device_scale_factor=1)
        errors = []
        page.on("pageerror", lambda error: errors.append(str(error)))
        page.on("console", lambda message: print(message.text[:240]))
        page.goto(path.resolve().as_uri())
        page.wait_for_function("() => !!window.Module?.flowUiBenchmark")
        result = page.evaluate("Module.flowUiBenchmark")
        planned = page.evaluate("Module.flowUiBenchCapabilities")
        browser.close()
        if errors or result["status"] != "complete" or result["retirement"]["code"] != 0:
            raise RuntimeError(f"Browser run failed {errors} {str(result)[:400]}")
        if [item["load"] for item in result["levels"]] != planned["cases"][0]["levels"]:
            raise ValueError("Missing browser load")
        for level in result["levels"]:
            stamps = level["stamps"]
            if level["status"] != "complete" or len(stamps) != planned["intervals"] + 1:
                raise ValueError("Missing post-draw samples")
            for index, stamp in enumerate(stamps):
                if stamp["actionIndex"] != index or stamp["completedUnits"] != level["load"]:
                    raise ValueError("Incorrect browser work")
                if index and stamp["timeNs"] <= stamps[index - 1]["timeNs"]:
                    raise ValueError("Non-increasing clock")
            print(level["load"], "tiles with", len(stamps) - 1, "verified intervals")
        return 0


if __name__ == "__main__":
    sys.exit(check_page(Path(sys.argv[1])))
