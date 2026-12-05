"""Compile saved element assignments whose schema header also supplies production owner types."""

import argparse
import json
from pathlib import Path
import re
import subprocess
import tempfile


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--generator", type=Path, required=True)
    parser.add_argument("--compiler", required=True)
    parser.add_argument("--source", type=Path, required=True)
    parser.add_argument("--build", type=Path, required=True)
    args = parser.parse_args()
    args.source = args.source.resolve()
    args.build = args.build.resolve()
    args.generator = args.generator.resolve()
    with tempfile.TemporaryDirectory(prefix="element-codegen-", dir=args.build) as temporary:
        root = Path(temporary)
        manifest = root / "active.flowchanges"
        manifest.write_text(json.dumps({"manifestVersion": 1, "schemaFingerprint": "0x0", "bakedChanges": [{
            "targetKind": "Element", "targetScope": "Definition", "definitionId": "0x1234",
            "fieldPath": "sizing.width", "fieldId": "0x1",
            "ownerCppType": "FlowUi::FSEL::ButtonParameters",
            "sourceHeader": str(args.source / "tests/demo/DemoElementSchemas.hpp"),
            "cppValue": "Clay_SizingAxis{.type=static_cast<Clay__SizingType>(2)}"}]}))
        subprocess.run([str(args.generator), "--manifest", str(manifest), "--output-dir", str(root)], check=True)
        config = (args.build / "include/FlowUi/Public/Core/configuration/BuildConfig.hpp").read_text()
        for flag in ("FLOW_UI_DEV_MODE", "FLOW_UI_AGENTIC_WORKFLOW"):
            config = re.sub(rf"(#define {flag} )\d+", r"\g<1>0", config)
        config = re.sub(r"(FLOW_UI_AGENTIC_WORKFLOW != )\d+", r"\g<1>0", config)
        production_header = root / "production/FlowUi/Public/Core/configuration/BuildConfig.hpp"
        production_header.parent.mkdir(parents=True)
        production_header.write_text(config)
        driver = root / "main.cpp"
        driver.write_text('''#include "tests/demo/DemoElementSchemas.hpp"
#include "FlowUi/Private/Core/application/baking/BakedChanges.hpp"
#include <cassert>
int main() {
    static_assert(!FLOW_UI_DEV_MODE);
    FlowUi::FSEL::ButtonParameters parameters;
    FlowUi::baked::applyBakedParametersErased(FlowUi::FlowDefinitionID{0x1234}, {}, &parameters);
    assert(parameters.sizing.width.type == static_cast<Clay__SizingType>(2));
}
''')
        executable = root / "check"
        subprocess.run([args.compiler, "-std=c++23", "-I" + str(root / "include"),
                        "-I" + str(root / "production"), "-I" + str(args.build / "include"),
                        "-I" + str(args.source / "include"), "-I" + str(args.source),
                        "-I" + str(args.source / "external"),
                        str(root / "src/FlowUi/Private/Core/application/baking/BakedChanges.cpp"), str(driver),
                        "-o", str(executable)], check=True)
        subprocess.run([str(executable)], check=True)
    print("Saved FSEL element assignments compile and execute with development reflection disabled.")


if __name__ == "__main__":
    main()
