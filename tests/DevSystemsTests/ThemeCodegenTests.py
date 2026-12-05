"""Compile generated general/specific theme defaults and verify runtime resolution."""
import argparse
import copy
import json
import pathlib
import re
import shutil
import subprocess
import tempfile

parser = argparse.ArgumentParser()
parser.add_argument("--generator", type=pathlib.Path, required=True)
parser.add_argument("--compiler", required=True)
parser.add_argument("--fixture-directory", type=pathlib.Path, required=True)
parser.add_argument("--fixture-executable", type=pathlib.Path, required=True)
parser.add_argument("--source", type=pathlib.Path, required=True)
parser.add_argument("--build", type=pathlib.Path, required=True)
arguments = parser.parse_args()
arguments.generator = arguments.generator.resolve()
arguments.source = arguments.source.resolve()
arguments.build = arguments.build.resolve()
arguments.fixture_directory = arguments.fixture_directory.resolve()
arguments.fixture_executable = arguments.fixture_executable.resolve()
with tempfile.TemporaryDirectory(prefix="theme-codegen-", dir=arguments.build) as temporary:
    root = pathlib.Path(temporary)
    header = root / "TestTheme.hpp"
    header.write_text('#pragma once\n#include "FlowUi/Public/Core/graphics/TextureRef.hpp"\n'
                      '#include "FlowUi/Public/Core/managers/ActionManager.hpp"\n'
                      'namespace theme_test {\n'
                      'inline int actionInvocationCount = 0;\n'
                      'inline constexpr auto savedRecipe = FlowUi::UiAction(FlowUi::ResourceKey{"baked.fixture.save"}, '
                      '[]() noexcept { ++actionInvocationCount; });\n'
                      'struct Theme { float radius = 1; float alpha = 1; FlowUi::TextureRef texture{}; FlowUi::ActionCall action{}; }; }\n')
    entries = []
    # Specific records precede the wildcard in the input: emission must still layer it last.
    for variant, field, value in (("dark", "radius", "9.0f"), ("*", "radius", "5.0f"),
                                  ("*", "alpha", "0.5f")):
        entries.append({"targetKind": "Theme", "targetScope": "Definition", "themeType": "0x1234",
                        "themeVariant": variant, "fieldId": "0x1" if field == "radius" else "0x2",
                        "fieldPath": field, "ownerCppType": "theme_test::Theme",
                        "sourceHeader": "TestTheme.hpp", "cppValue": value})
    resource_key = 'icons/save"button;#key'
    texture_initializer = ('FlowUi::TextureRef::fromStable(FlowUi::ResourceDomain::Icon,' +
                           json.dumps(resource_key) + ',static_cast<FlowUi::TextureFitMode>(0),'
                           'true)')
    texture_entry = copy.deepcopy(entries[-1])
    texture_entry.update(fieldId="0x3", fieldPath="texture", cppValue=texture_initializer,
                         valueType="TextureRef", valueTypeId="0x45", valueJson=json.dumps({
                             "domain": 2, "key": resource_key, "fitMode": 0, "tintEnabled": True}))
    entries.append(texture_entry)
    action_name = "baked.fixture.save"
    action_token = 14695981039346656037
    for name_byte in action_name.encode("utf-8"):
        action_token = ((action_token ^ name_byte) * 1099511628211) & ((1 << 64) - 1)
    action_entry = copy.deepcopy(entries[0])
    action_entry.update(themeVariant="*", fieldId="0x4", fieldPath="action",
                        cppValue="FlowUi::ActionCall::fromStable(FlowUi::ActionCallKind::Ui," +
                                 str(action_token) + "ull,FlowUi::ResourceKeyFormatVersion)",
                        valueType="ActionCall", valueTypeId="0x46",
                        valueJson=json.dumps({"kind": 2, "id": action_token, "resourceKeyFormat": 1}))
    entries.insert(3, action_entry)
    raw_variant_value = 0x9358D19BFE01A323
    raw_variant_entry = copy.deepcopy(entries[0])
    raw_variant_entry.update(themeVariant="", themeVariantKey=hex(raw_variant_value),
                             resourceKeyFormat=1, cppValue="77.0f")
    entries.insert(4, raw_variant_entry)
    manifest = root / "active.flowchanges"
    manifest.write_text(json.dumps({"manifestVersion": 1, "schemaFingerprint": "0x0", "bakedChanges": entries}))
    subprocess.run([str(arguments.generator), "--manifest", str(manifest), "--output-dir", str(root)], check=True)
    # A global schema change must preserve valid assignments rather than erase saved work.
    schema_header = root / "schema.hpp"
    schema_header.write_text("#define FLOWUI_DEV_SCHEMA_FINGERPRINT 0x1234ull\n")
    stale = subprocess.run([str(arguments.generator), "--manifest", str(manifest), "--output-dir", str(root),
                            "--schema-header", str(schema_header)], capture_output=True, text=True, check=True)
    assert "preserving 6 saved entries" in stale.stderr, stale.stderr
    digest = 14695981039346656037
    for character in manifest.read_bytes():
        digest = ((digest ^ character) * 1099511628211) & ((1 << 64) - 1)
    driver = root / "main.cpp"
    driver.write_text('''#include "TestTheme.hpp"
#include "FlowUi/Private/Core/application/baking/BakedChanges.hpp"
#include "devSystems/devTooling/bake/DevBakeValidation.hpp"
#include <cassert>
int main() {
    static_assert(FlowUi::baked::hasBakedThemeChanges(0x1234));
    theme_test::Theme dark, light, future, raw;
    FlowUi::baked::applyBakedThemeErased(0x1234, "dark", &dark);
    FlowUi::baked::applyBakedThemeErased(0x1234, "light", &light);
    FlowUi::baked::applyBakedThemeErased(0x1234, "brand-new-variant", &future);
    FlowUi::baked::applyBakedThemeErased(0x1234,
        FlowUi::ResourceKey::fromValue(0x9358D19BFE01A323ull, FlowUi::ResourceKeyFormatVersion), &raw);
    assert(raw.radius == 77 && raw.alpha == .5f);
    assert(dark.radius == 9 && dark.alpha == .5f);
    assert(light.radius == 5 && light.alpha == .5f);
    assert(future.radius == 5 && future.alpha == .5f);
    assert(dark.texture.sourceKey.value == FlowUi::ResourceKey{"icons/save\\\"button;#key"}.value);
    assert(dark.texture.fitMode == FlowUi::TextureFitMode::Stretch);
    assert(dark.texture.tintEnabled);
    constexpr FlowUi::ResourceKey savedName{"baked.fixture.save"};
    static_assert(!FlowUi::ActionCall::fromStable(FlowUi::ActionCallKind::Ui, savedName.value, 0));
    static_assert(!FlowUi::ActionCall::fromStable(FlowUi::ActionCallKind::Ui, savedName.value,
                                                FlowUi::ResourceKeyFormatVersion + 1));
    assert(dark.action.stableReference().kind == FlowUi::ActionCallKind::Ui);
    assert(dark.action.stableReference().id == savedName.value);
    FlowUi::ActionManager actions;
    const auto prototype = actions.uiActions().make(theme_test::savedRecipe);
    assert(prototype);
    assert(actions.invoke(dark.action) == FlowUi::ActionInvocationStatus::Invoked);
    assert(actions.invoke(light.action) == FlowUi::ActionInvocationStatus::Invoked);
    assert(actions.invoke(future.action) == FlowUi::ActionInvocationStatus::Invoked);
    assert(actions.invoke(raw.action) == FlowUi::ActionInvocationStatus::Invoked);
    assert(theme_test::actionInvocationCount == 4);
#if FLOW_UI_DEV_MODE
    assert(FlowUi::baked::compiled_manifest_digest() == EXPECTED_DIGEST);
    const auto entries = FlowUi::baked::compiled_change_entries();
    assert(entries.size() == 6);
    assert(entries[4].themeVariantValue == 0x9358D19BFE01A323ull);
    assert(entries[4].resourceKeyFormat == FlowUi::ResourceKeyFormatVersion);
    assert(entries.back().field_path == "texture");
    assert(entries.back().value_type == 0x45 && entries.back().theme);
    assert(entries.back().theme_variant == "*");
    assert(entries.back().cpp_value.find("fromStable") != std::string_view::npos);
    assert(FlowUi::baked::compiled_memory_capacity_manifest_json().empty());
#endif
    using FlowUi::devSystems::tooling::generator_cpp_expression_valid;
    assert(generator_cpp_expression_valid("FlowUi::TextureRef::fromStable(FlowUi::ResourceDomain::Icon,\\\"key\\\")"));
    assert(generator_cpp_expression_valid("FlowUi::TextureRef::fromStable(FlowUi::ResourceDomain::Icon,\\\"FlowUi::TextureSamplingMode\\\",static_cast<FlowUi::TextureFitMode>(0),true)"));
    assert(!generator_cpp_expression_valid("FlowUi::TextureRef::fromStable(FlowUi::ResourceDomain::Icon,\\\"key\\\",static_cast<FlowUi::TextureFitMode>(0),static_cast<FlowUi::TextureSamplingMode>(1),true)"));
    assert(!generator_cpp_expression_valid("value; injected()"));
    assert(!generator_cpp_expression_valid("Thing{.value=2"));
    assert(!generator_cpp_expression_valid("Thing{.value=\\\"unterminated}"));
}
''')
    driver.write_text(driver.read_text().replace("EXPECTED_DIGEST", str(digest) + "ull"))
    if arguments.fixture_directory.exists():
        shutil.rmtree(arguments.fixture_directory)
    shutil.copytree(root, arguments.fixture_directory)
    subprocess.run(["cmake", "--build", str(arguments.build), "--target", "flowui_theme_codegen_fixture", "-j2"], check=True)
    subprocess.run([str(arguments.fixture_executable)], check=True)
    # Also check production header syntax here; real production execution uses this same
    # linked fixture target in a separately configured production profile.
    production_include = root / "production-include"
    production_header = production_include / "FlowUi" / "Public" / "Core" / "configuration" / "BuildConfig.hpp"
    production_header.parent.mkdir(parents=True)
    production_config = (arguments.build / "include" / "FlowUi" / "Public" / "Core" / "configuration" / "BuildConfig.hpp").read_text()
    production_config = re.sub(r"(#define FLOW_UI_DEV_MODE )\d+", r"\g<1>0", production_config)
    production_config = re.sub(r"(#define FLOW_UI_AGENTIC_WORKFLOW )\d+", r"\g<1>0", production_config)
    production_config = re.sub(r"(FLOW_UI_AGENTIC_WORKFLOW != )\d+", r"\g<1>0", production_config)
    production_config = re.sub(r"(FLOW_UI_DEV_MODE == )\d+", r"\g<1>0", production_config)
    production_config = re.sub(r"(FLOW_UI_AGENTIC_WORKFLOW == )\d+", r"\g<1>0", production_config)
    production_header.write_text(production_config)
    subprocess.run([arguments.compiler, "-std=c++23", "-DFLOW_UI_DEV_MODE=0", "-I" + str(root / "include"), "-I" + str(root),
                    "-I" + str(production_include),
                    "-I" + str(arguments.build / "include"), "-I" + str(arguments.source / "include"),
                    "-I" + str(arguments.source / "external"), str(root / "src/FlowUi/Private/Core/application/baking/BakedChanges.cpp"),
                    str(driver), "-fsyntax-only"], check=True)

    # Diagnose unsafe metadata with a concrete entry identity, while inspection/removal still works.
    original = json.loads(manifest.read_text())
    texture_metadata = json.loads(texture_entry["valueJson"])
    # Numeric saved actions must explicitly advertise the current name-token format.
    for saved_format in (None, 0, 2):
        legacy_action = copy.deepcopy(original)
        metadata = json.loads(action_entry["valueJson"])
        if saved_format is None:
            del metadata["resourceKeyFormat"]
        else:
            metadata["resourceKeyFormat"] = saved_format
        legacy_action["bakedChanges"][3]["valueJson"] = json.dumps(metadata)
        manifest.write_text(json.dumps(legacy_action))
        rejected = subprocess.run([str(arguments.generator), "--manifest", str(manifest), "--output-dir", str(root)],
                                  capture_output=True, text=True)
        assert rejected.returncode == 1 and "resourceKeyFormat 1" in rejected.stderr, rejected.stderr
        assert json.loads(manifest.read_text()) == legacy_action
    for saved_format in (None, 0, 2):
        legacy_variant = copy.deepcopy(original)
        if saved_format is None:
            del legacy_variant["bakedChanges"][4]["resourceKeyFormat"]
        else:
            legacy_variant["bakedChanges"][4]["resourceKeyFormat"] = saved_format
        manifest.write_text(json.dumps(legacy_variant))
        rejected = subprocess.run([str(arguments.generator), "--manifest", str(manifest), "--output-dir", str(root)],
                                  capture_output=True, text=True)
        assert rejected.returncode == 1 and "resourceKeyFormat 1" in rejected.stderr, rejected.stderr
        assert json.loads(manifest.read_text()) == legacy_variant
    # Supplied stable-texture metadata uses the same four-property contract as live edits.
    object_metadata = copy.deepcopy(original)
    object_metadata["bakedChanges"][-1]["valueJson"] = texture_metadata
    manifest.write_text(json.dumps(object_metadata))
    subprocess.run([str(arguments.generator), "--manifest", str(manifest), "--output-dir", str(root)], check=True)
    # Generator-only assignments intentionally support omitted reflected JSON.
    bare_texture = copy.deepcopy(original)
    del bare_texture["bakedChanges"][-1]["valueJson"]
    manifest.write_text(json.dumps(bare_texture))
    subprocess.run([str(arguments.generator), "--manifest", str(manifest), "--output-dir", str(root)], check=True)
    manifest.write_text(json.dumps({"manifestVersion": 1, "bakedChanges": []}))
    subprocess.run([str(arguments.generator), "--manifest", str(manifest), "--output-dir", str(root)], check=True)
    invalid_metadata = [dict(texture_metadata, samplingMode=0), dict(texture_metadata, samplingMode=1),
                        dict(texture_metadata, unexpected=True), dict(texture_metadata, domain=0),
                        dict(texture_metadata, domain="2"), dict(texture_metadata, domain=2.0),
                        dict(texture_metadata, fitMode=4), dict(texture_metadata, fitMode=0.0),
                        dict(texture_metadata, fitMode=1.5), dict(texture_metadata, fitMode=True),
                        dict(texture_metadata, tintEnabled=1), dict(texture_metadata, key=""),
                        None, []]
    for missing_property in ("domain", "key", "fitMode", "tintEnabled"):
        incomplete = copy.deepcopy(texture_metadata)
        del incomplete[missing_property]
        invalid_metadata.append(incomplete)
    for value_json in invalid_metadata:
        invalid_texture = copy.deepcopy(original)
        invalid_texture["bakedChanges"][-1]["valueJson"] = json.dumps(value_json)
        manifest.write_text(json.dumps(invalid_texture))
        rejected = subprocess.run([str(arguments.generator), "--manifest", str(manifest), "--output-dir", str(root)],
                                  capture_output=True, text=True)
        assert rejected.returncode == 1 and "texture valueJson" in rejected.stderr, rejected.stderr
        assert json.loads(manifest.read_text()) == invalid_texture
    for malformed_json in ("{", json.dumps(texture_metadata)[:-1] + ',"fitMode":1}',
                           '{"domain":02,"key":"key","fitMode":2,"tintEnabled":true}',
                           '{"domain":2,"key":"key","fitMode":02,"tintEnabled":true}',
                           '{"domain":2,"key":"key","fitMode":00,"tintEnabled":true}'):
        invalid_texture = copy.deepcopy(original)
        invalid_texture["bakedChanges"][-1]["valueJson"] = malformed_json
        manifest.write_text(json.dumps(invalid_texture))
        rejected = subprocess.run([str(arguments.generator), "--manifest", str(manifest), "--output-dir", str(root)],
                                  capture_output=True, text=True)
        assert rejected.returncode == 1 and "texture valueJson" in rejected.stderr, rejected.stderr
    obsolete = copy.deepcopy(original)
    obsolete["bakedChanges"][-1]["cppValue"] = texture_initializer.replace(
        ",true)", ",static_cast<FlowUi::TextureSamplingMode>(1),true)")
    manifest.write_text(json.dumps(obsolete))
    failed = subprocess.run([str(arguments.generator), "--manifest", str(manifest), "--output-dir", str(root)],
                            capture_output=True, text=True)
    assert failed.returncode == 1 and "bakedChanges[5]" in failed.stderr and "texture" in failed.stderr, failed.stderr
    inspected = subprocess.run([str(arguments.generator), "--manifest", str(manifest), "--inspect"],
                               capture_output=True, text=True, check=True)
    assert "unsafe or malformed" in inspected.stdout
    assert(json.loads(manifest.read_text()) == obsolete), "Rejection changed saved metadata"
    invalid = copy.deepcopy(original)
    invalid["bakedChanges"][1]["cppValue"] = "0; malicious()"
    invalid["customMetadata"] = {"preserve": "older tooling should retain unknown fields"}
    invalid["manifestVersion"] = 2
    invalid["memoryCapacity"] = {"version": 1, "enabled": False, "targets": []}
    manifest.write_text(json.dumps(invalid))
    failed = subprocess.run([str(arguments.generator), "--manifest", str(manifest), "--output-dir", str(root)],
                            capture_output=True, text=True)
    assert failed.returncode == 1 and "bakedChanges[1]" in failed.stderr and "radius" in failed.stderr, failed.stderr
    inspected = subprocess.run([str(arguments.generator), "--manifest", str(manifest), "--inspect"],
                               capture_output=True, text=True, check=True)
    assert "[1] Theme" in inspected.stdout and "unsafe or malformed" in inspected.stdout
    # CLI repair participates in the runtime's same-path writer lock.
    lock = pathlib.Path(str(manifest) + ".lock")
    lock.mkdir()
    locked_contents = manifest.read_bytes()
    rejected = subprocess.run([str(arguments.generator), "--manifest", str(manifest), "--remove-entry", "1"],
                              capture_output=True, text=True)
    assert rejected.returncode == 1 and "writer lock" in rejected.stderr and manifest.read_bytes() == locked_contents
    lock.rmdir()
    for removal_index in (1, 0, 1, 0, 0, 0):
        before = json.loads(manifest.read_text())
        expected = copy.deepcopy(before)
        del expected["bakedChanges"][removal_index]
        subprocess.run([str(arguments.generator), "--manifest", str(manifest), "--remove-entry", str(removal_index)],
                       check=True, capture_output=True)
        assert json.loads(manifest.read_text()) == expected, "Repair changed unrelated saved data"
    subprocess.run([str(arguments.generator), "--manifest", str(manifest), "--output-dir", str(root)], check=True)
    before_rejected_removal = manifest.read_bytes()
    rejected = subprocess.run([str(arguments.generator), "--manifest", str(manifest), "--remove-entry", "0"],
                              capture_output=True, text=True)
    assert rejected.returncode == 1 and manifest.read_bytes() == before_rejected_removal

    duplicates = copy.deepcopy(original)
    duplicates["bakedChanges"].append(copy.deepcopy(duplicates["bakedChanges"][0]))
    manifest.write_text(json.dumps(duplicates))
    rejected = subprocess.run([str(arguments.generator), "--manifest", str(manifest), "--output-dir", str(root)],
                              capture_output=True, text=True)
    assert rejected.returncode == 1 and "duplicate assignment destination" in rejected.stderr, rejected.stderr
    inspected = subprocess.run([str(arguments.generator), "--manifest", str(manifest), "--inspect"],
                               capture_output=True, text=True, check=True)
    assert "duplicate assignment destination" in inspected.stdout
print("Saved theme/texture payloads and versioned zero-argument UI recipes resolve and invoke correctly")
