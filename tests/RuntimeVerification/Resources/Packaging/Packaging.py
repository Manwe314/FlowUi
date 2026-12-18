"""Small executable fixtures for flowui_package_resources. Full library tests run separately."""
import os
from pathlib import Path
import subprocess
import sys
import tempfile


case, cmake, compiler, helpers, scratch, generated_headers = sys.argv[1:]
windows = os.name == "nt"
suffix = ".exe" if windows else ""


def command(*args, expected_error=None, **options):
    result = subprocess.run([cmake, *args], stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                            text=True, timeout=45, **options)
    if expected_error is None:
        if result.returncode:
            raise RuntimeError(result.stdout)
    elif not result.returncode or expected_error not in " ".join(result.stdout.split()):
        raise RuntimeError(f"Expected failure containing {expected_error!r}\n{result.stdout}")


def put(path, text):
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(text, encoding="utf-8")


def record(directory, name="studio"):
    return directory / (name + suffix + ".flowui-roots")


def roots(directory, name="studio"):
    lines = record(directory, name).read_text(encoding="utf-8").splitlines()
    fields = [line.split("=", 1) for line in lines]
    result = {key: (directory / path).resolve() for key, path in fields}
    if not (len(fields) == len(result) and 'flowui' in result):
        raise AssertionError("len(fields) == len(result) and 'flowui' in result")
    if not ((result['flowui'] / 'fonts/Inter.arfont').read_bytes() == b'private-font'):
        raise AssertionError("(result['flowui'] / 'fonts/Inter.arfont').read_bytes() == b'private-font'")
    return result


def configure(body, *, generator="Ninja", expected_error=None):
    put(source / "CMakeLists.txt", r"""
cmake_minimum_required(VERSION 3.25)
project(ResourcePackaging LANGUAGES CXX)
include("${helpers}/FlowUiResources.cmake")
add_library(FlowUi::FlowUi INTERFACE IMPORTED)
set_target_properties(FlowUi::FlowUi PROPERTIES
    FLOWUI_RESOURCE_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/pack"
    FLOWUI_RESOURCE_FILES "fonts/Inter.arfont"
    FLOWUI_RESOURCE_INVENTORY "${CMAKE_CURRENT_SOURCE_DIR}/inventory.txt"
    FLOWUI_RESOURCE_SUBDIRECTORY "flowui")
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")
add_executable(studio main.cpp)
""" + body)
    command("-S", source, "-B", build, "-G", generator, "-DCMAKE_BUILD_TYPE=Debug",
            "-DCMAKE_CXX_COMPILER=" + compiler, "-Dhelpers=" + Path(helpers).as_posix(),
            "-DCMAKE_INSTALL_PREFIX=" + (root / "unused").as_posix(), expected_error=expected_error)


def compile_app(*args):
    command("--build", build, "--parallel", "2", *args)


def deploy(**options):
    command("--install", build, "--prefix", install, **options)


def studio_rules(runtime="bin", destination="share/studio/assets"):
    return f"""
install(TARGETS studio RUNTIME DESTINATION "{runtime}")
install(DIRECTORY "app data/" DESTINATION "{destination}" PATTERN "excluded" EXCLUDE)
flowui_package_resources(studio ASSETS "app data" INSTALL
    RUNTIME_DESTINATION "{runtime}" ASSETS_DESTINATION "{destination}")
"""


def verify_install(prefix):
    selected = roots(prefix / "bin")
    if not (selected['assets'] == prefix / 'share/studio/assets'):
        raise AssertionError("selected['assets'] == prefix / 'share/studio/assets'")
    if not (selected['flowui'] == selected['assets'] / 'flowui'):
        raise AssertionError("selected['flowui'] == selected['assets'] / 'flowui'")
    if not ((selected['assets'] / 'hero.png').read_bytes() == b'application'):
        raise AssertionError("(selected['assets'] / 'hero.png').read_bytes() == b'application'")
    if not (not (selected['assets'] / 'excluded').exists()):
        raise AssertionError("not (selected['assets'] / 'excluded').exists()")
    if not (not (selected['assets'] / 'assets').exists()):
        raise AssertionError("not (selected['assets'] / 'assets').exists()")
    text = record(prefix / "bin").read_text(encoding="utf-8")
    if not (text == 'assets=../share/studio/assets\nflowui=../share/studio/assets/flowui\n'):
        raise AssertionError("text == 'assets=../share/studio/assets\\nflowui=../share/studio/assets/flowui\\n'")


def upgrade_and_restore():
    # Compile only the native discovery sources. The fixture uses the same service as a full
    # application and both configurations exercise the helper's per-config target metadata.
    put(source / "main.cpp", Path(__file__).with_name("Release.cpp").read_text())
    for config in ("Debug", "Release"):
        put(source / f"pack/{config}/fonts/Inter.arfont", "font-" + config)
        put(source / f"app data/{config}/hero.png", "image-" + config)
    configure(f'set(generated_headers "{Path(generated_headers).as_posix()}")\n' + r"""
target_compile_features(studio PRIVATE cxx_std_23)
target_include_directories(studio PRIVATE "${generated_headers}" "${helpers}/../include")
target_sources(studio PRIVATE
    "${helpers}/../src/FlowUi/Public/Core/Service/resources/Resources.cpp"
    "${helpers}/../src/FlowUi/Private/Core/Service/resources/discovery/ResourceDiscovery.cpp"
    "${helpers}/../src/FlowUi/Private/Providers/resources/native/NativeResourceService.cpp")
target_compile_definitions(studio PRIVATE
    FLOWUI_RESOURCE_BUILD_DIRECTORY="${CMAKE_BINARY_DIR}/absent"
    FLOWUI_RESOURCE_SUBDIRECTORY="flowui" FLOWUI_FIXTURE_RELEASE="$<CONFIG>")
target_link_libraries(studio PRIVATE ${CMAKE_DL_LIBS})
set_property(TARGET FlowUi::FlowUi PROPERTY FLOWUI_RESOURCE_DIRECTORY
    "${CMAKE_CURRENT_SOURCE_DIR}/pack/$<CONFIG>")
install(TARGETS studio RUNTIME DESTINATION bin)
install(FILES "app data/$<CONFIG>/hero.png" DESTINATION "share/$<CONFIG>/assets")
flowui_package_resources(studio ASSETS "app data" INSTALL ASSETS_DESTINATION "share/$<CONFIG>/assets")
""", generator="Ninja Multi-Config")
    moved = root / "moved 日本語"
    for config in ("Debug", "Release"):
        compile_app("--config", config)
        if not (f'/pack/{config}\n' in record(build / 'bin' / config).read_text(encoding='utf-8')):
            raise AssertionError("f'/pack/{config}\\n' in record(build / 'bin' / config).read_text(encoding='utf-8')")
        put(source / "app data/hero.png", "image-" + config)
        executable = build / "bin" / config / ("studio" + suffix)
        # CMake may consider files less than one second apart up to date.
        # Give each fixture a distinct timestamp even on a fast builder.
        timestamp = 1700000000 if config == "Debug" else 1700000010
        os.utime(executable, (timestamp, timestamp))
        subprocess.run([executable], cwd=root, check=True)
    put(install / "user/projects", "mine")
    put(record(install / "bin", "other"), "unrelated")
    original = {}
    for config in ("Debug", "Release", "Debug"):
        command("--install", build, "--prefix", install, "--config", config)
        install.rename(moved)
        executable = moved / "bin" / ("studio" + suffix)
        snapshot = executable.read_bytes(), record(moved / "bin").read_bytes()
        if not (snapshot == original.setdefault(config, snapshot)):
            raise AssertionError('snapshot == original.setdefault(config, snapshot)')
        if not (f'assets=../share/{config}/assets\n'.encode() in snapshot[1]):
            raise AssertionError("f'assets=../share/{config}/assets\\n'.encode() in snapshot[1]")
        if not ((moved / 'user/projects').read_text() == 'mine'):
            raise AssertionError("(moved / 'user/projects').read_text() == 'mine'")
        if not (record(moved / 'bin', 'other').read_text() == 'unrelated'):
            raise AssertionError("record(moved / 'bin', 'other').read_text() == 'unrelated'")
        subprocess.run([executable], cwd=root, check=True)
        moved.rename(install)
    if not (original['Debug'][0] != original['Release'][0]):
        raise AssertionError("original['Debug'][0] != original['Release'][0]")


def exercise():
    binary = build / "bin"
    if case == "N01":
        configure("flowui_package_resources(studio)")
        compile_app()
        deploy()
        if not (not install.exists() and (not list(build.rglob('*.flowui-roots')))):
            raise AssertionError("not install.exists() and (not list(build.rglob('*.flowui-roots')))")
        normal = Path("bin/flowui" if windows else "share/flowui")
        if not ((build / normal / 'fonts/Inter.arfont').read_bytes() == b'private-font'):
            raise AssertionError("(build / normal / 'fonts/Inter.arfont').read_bytes() == b'private-font'")
        if not (not (build / normal / 'hero.png').exists()):
            raise AssertionError("not (build / normal / 'hero.png').exists()")
    elif case == "N02":
        configure('flowui_package_resources(studio ASSETS "app data")')
        compile_app()
        selected = roots(binary)
        if not (selected == {'flowui': source / 'pack', 'assets': source / 'app data'}):
            raise AssertionError("selected == {'flowui': source / 'pack', 'assets': source / 'app data'}")
        if not (not (selected['assets'] / 'flowui').exists()):
            raise AssertionError("not (selected['assets'] / 'flowui').exists()")
        image = selected["assets"] / "hero.png"
        if not (image.read_bytes() == b'application'):
            raise AssertionError("image.read_bytes() == b'application'")
        put(image, "modified")
        subprocess.run([binary / ("studio" + suffix), image], cwd=root, check=True)
    elif case in ("N03", "N05"):
        configure(studio_rules())
        compile_app()
        if case == "N03":
            deploy()
            verify_install(install)
            if not ('studio' + suffix + '.flowui-roots' in (build / 'install_manifest.txt').read_text()):
                raise AssertionError("'studio' + suffix + '.flowui-roots' in (build / 'install_manifest.txt').read_text()")
        else:
            if windows:
                deploy()
                staged = install
            else:
                staging = root / "staging"
                deploy(env=dict(os.environ, DESTDIR=str(staging)))
                staged = staging / install.relative_to(install.anchor)
            moved = root / "moved tree"
            staged.rename(moved)
            source.rename(root / "hidden")
            verify_install(moved)
    elif case in ("N04", "N13"):
        custom = 'set(CMAKE_INSTALL_DATADIR "custom files")' if case == "N13" else ""
        configure(custom + """
install(TARGETS studio RUNTIME DESTINATION bin)
flowui_package_resources(studio INSTALL)
add_executable(deep main.cpp)
install(TARGETS deep RUNTIME DESTINATION a/b/c/d/e)
flowui_package_resources(deep INSTALL RUNTIME_DESTINATION a/b/c/d/e)
""")
        compile_app()
        deploy()
        deep = install / "a/b/c/d/e"
        if case == "N13":
            if not (roots(install / 'bin') == {'flowui': install / 'custom files/flowui'}):
                raise AssertionError("roots(install / 'bin') == {'flowui': install / 'custom files/flowui'}")
        else:
            if not (not record(install / 'bin').exists()):
                raise AssertionError("not record(install / 'bin').exists()")
            if not ((install / ('bin' if windows else 'share') / 'flowui/fonts/Inter.arfont').is_file()):
                raise AssertionError("(install / ('bin' if windows else 'share') / 'flowui/fonts/Inter.arfont').is_file()")
        if windows:
            if not (not record(deep, 'deep').exists() and (deep / 'flowui/fonts/Inter.arfont').is_file()):
                raise AssertionError("not record(deep, 'deep').exists() and (deep / 'flowui/fonts/Inter.arfont').is_file()")
        else:
            if not (roots(deep, 'deep') == {'flowui': install / ('custom files' if custom else 'share') / 'flowui'}):
                raise AssertionError("roots(deep, 'deep') == {'flowui': install / ('custom files' if custom else 'share') / 'flowui'}")
    elif case == "N06":
        fixed = root / "fixed"
        configure(studio_rules(destination=fixed.as_posix()))
        compile_app()
        deploy()
        if not (roots(install / 'bin')['assets'] == fixed):
            raise AssertionError("roots(install / 'bin')['assets'] == fixed")
        if not (record(install / 'bin').read_text().startswith('assets=' + fixed.as_posix())):
            raise AssertionError("record(install / 'bin').read_text().startswith('assets=' + fixed.as_posix())")
        configure(studio_rules(runtime=(fixed / "bin").as_posix()))
        compile_app()
        deploy()
        if not (roots(fixed / 'bin')['assets'] == install / 'share/studio/assets'):
            raise AssertionError("roots(fixed / 'bin')['assets'] == install / 'share/studio/assets'")
    elif case == "N07":
        configure('set_target_properties(studio PROPERTIES OUTPUT_NAME "renamed" DEBUG_POSTFIX "-dbg")\n'
                  + studio_rules(), generator="Ninja Multi-Config")
        for config, name in (("Debug", "renamed-dbg"), ("Release", "renamed")):
            compile_app("--config", config)
            command("--install", build, "--prefix", install, "--config", config)
            if not (roots(binary / config, name)['assets'] == source / 'app data'):
                raise AssertionError("roots(binary / config, name)['assets'] == source / 'app data'")
            if not (roots(install / 'bin', name)['assets'] == install / 'share/studio/assets'):
                raise AssertionError("roots(install / 'bin', name)['assets'] == install / 'share/studio/assets'")
    elif case == "N08":
        for app in ("first", "second"):
            put(source / app / "assets/hero.png", app)
            put(source / app / "CMakeLists.txt", f"""
add_executable({app} ../main.cpp)
set_target_properties({app} PROPERTIES OUTPUT_NAME "studio"
    RUNTIME_OUTPUT_DIRECTORY "${{CMAKE_BINARY_DIR}}/{app}/bin")
flowui_package_resources({app} ASSETS assets)
""")
        configure("add_subdirectory(first)\nadd_subdirectory(second)")
        compile_app()
        for app in ("first", "second"):
            if not ((roots(build / app / 'bin')['assets'] / 'hero.png').read_text() == app):
                raise AssertionError("(roots(build / app / 'bin')['assets'] / 'hero.png').read_text() == app")
        configure("""
flowui_package_resources(studio INSTALL)
set_property(TARGET FlowUi::FlowUi PROPERTY FLOWUI_RESOURCE_FILES "different")
add_executable(second main.cpp)
flowui_package_resources(second INSTALL)
""", expected_error="conflicting FlowUi resource inventories")
    elif case == "N09":
        for arguments, reason in [
            ("absent", "existing executable"),
            ("FlowUi::FlowUi", "buildable executable"),
            ("studio)\nflowui_package_resources(studio", "already declared"),
            ("studio ASSETS", "incomplete"),
            ('studio ASSETS ""', "empty"),
            ("studio UNKNOWN", "Unknown"),
            ("studio ASSETS absent", "existing directory"),
            ("studio RUNTIME_DESTINATION bin", "require INSTALL"),
            ("studio ASSETS pack INSTALL", "together"),
            ("studio INSTALL ASSETS_DESTINATION abc", "together"),
            ("studio DESTINATION pack", "DESTINATION was removed"),
            ("studio EXTRA_DIRECTORY extra", "EXTRA_DIRECTORY was removed"),
        ]:
            configure(f"flowui_package_resources({arguments})", expected_error=reason)
    elif case == "N10":
        put(source / "app data/reserved/keep", "important")
        configure('set_property(TARGET FlowUi::FlowUi PROPERTY FLOWUI_RESOURCE_SUBDIRECTORY reserved)\n'
                  + studio_rules(), expected_error="reserved framework")
        if not ((source / 'app data/reserved/keep').read_text() == 'important'):
            raise AssertionError("(source / 'app data/reserved/keep').read_text() == 'important'")
        for sidecar in ("flowui-files", "flowui-files.tmp", "flowui-copy.lock"):
            metadata = source / f"app data/flowui.{sidecar}"
            put(metadata, "important")
            configure(studio_rules(), expected_error="reserved framework")
            if not (metadata.read_text() == 'important'):
                raise AssertionError("metadata.read_text() == 'important'")
            metadata.unlink()
        configure(studio_rules(destination="unencodable\nvalue"), expected_error="cannot be encoded")
        configure(studio_rules())
        compile_app()
        put(install / "share/studio/assets/flowui/keep", "important")
        deploy(expected_error="collides with reserved")
        if not ((install / 'share/studio/assets/flowui/keep').read_text() == 'important'):
            raise AssertionError("(install / 'share/studio/assets/flowui/keep').read_text() == 'important'")
        install.rename(root / "conflict")
        deploy()
        put(record(binary, "other"), "keep")
        configure("install(TARGETS studio RUNTIME DESTINATION bin)\nflowui_package_resources(studio INSTALL)")
        compile_app()
        deploy()
        if not (not record(binary).exists() and (not record(install / 'bin').exists())):
            raise AssertionError("not record(binary).exists() and (not record(install / 'bin').exists())")
        if not (record(binary, 'other').read_text() == 'keep'):
            raise AssertionError("record(binary, 'other').read_text() == 'keep'")
        put(record(install / "bin"), "external")
        deploy(expected_error="cannot verify ownership")
        if not (record(install / 'bin').read_text() == 'external'):
            raise AssertionError("record(install / 'bin').read_text() == 'external'")
    elif case == "N11":
        configure(studio_rules())
        compile_app()
        original = record(binary).read_bytes()
        modified = (binary / ("studio" + suffix)).stat().st_mtime_ns
        record(binary).unlink()
        compile_app()
        if not (original == record(binary).read_bytes()):
            raise AssertionError('original == record(binary).read_bytes()')
        # A previous interrupted writer may leave its unique staging file behind.
        partial = Path(str(record(binary)) + ".interrupted")
        put(partial, "assets=part")
        put(source / "changed/hero.png", "changed")
        configure('flowui_package_resources(studio ASSETS changed)')
        compile_app()
        if not (roots(binary)['assets'] == source / 'changed'):
            raise AssertionError("roots(binary)['assets'] == source / 'changed'")
        if not ((binary / ('studio' + suffix)).stat().st_mtime_ns == modified):
            raise AssertionError("(binary / ('studio' + suffix)).stat().st_mtime_ns == modified")
        if not (partial.read_text() == 'assets=part'):
            raise AssertionError("partial.read_text() == 'assets=part'")
    elif case == "N12":
        configure(studio_rules())
        compile_app()
        deploy()
        relocated = root / "relocated 日本語"
        install.rename(relocated)
        verify_install(relocated)
        if not (record(relocated / 'bin').name == 'studio.exe.flowui-roots'):
            raise AssertionError("record(relocated / 'bin').name == 'studio.exe.flowui-roots'")
    elif case == "N14":
        configure("""
set_target_properties(studio PROPERTIES MACOSX_BUNDLE ON)
target_sources(studio PRIVATE "app data/hero.png")
set_source_files_properties("app data/hero.png" PROPERTIES MACOSX_PACKAGE_LOCATION "Resources/assets")
add_executable(viewer MACOSX_BUNDLE main.cpp)
install(TARGETS studio viewer BUNDLE DESTINATION .)
flowui_package_resources(studio ASSETS "app data" INSTALL ASSETS_DESTINATION assets)
flowui_package_resources(viewer INSTALL)
""")
        compile_app()
        deploy()
        relocated = root / "moved bundles"
        install.rename(relocated)
        for directory in (binary, relocated):
            resources = directory / "studio.app/Contents/Resources"
            if not (roots(resources)['flowui'] == resources / 'assets/flowui'):
                raise AssertionError("roots(resources)['flowui'] == resources / 'assets/flowui'")
            if not ((resources / 'assets/hero.png').read_bytes() == b'application'):
                raise AssertionError("(resources / 'assets/hero.png').read_bytes() == b'application'")
            resources = directory / "viewer.app/Contents/Resources"
            if not (not record(resources, 'viewer').exists()):
                raise AssertionError("not record(resources, 'viewer').exists()")
            if not ((resources / 'flowui/fonts/Inter.arfont').read_bytes() == b'private-font'):
                raise AssertionError("(resources / 'flowui/fonts/Inter.arfont').read_bytes() == b'private-font'")
        configure("set_target_properties(studio PROPERTIES MACOSX_BUNDLE ON)\n"
                  + studio_rules(), expected_error="conflicts with bundle")
    elif case == "Q04":
        upgrade_and_restore()
    else:
        raise ValueError(case)


with tempfile.TemporaryDirectory(prefix=case + " ", dir=scratch) as temporary:
    root = Path(temporary).resolve()
    source = root / "source"
    build = root / "build"
    install = root / "install assets"
    put(source / "inventory.txt", "fonts/Inter.arfont\n")
    put(source / "pack/fonts/Inter.arfont", "private-font")
    put(source / "app data/hero.png", "application")
    put(source / "app data/excluded", "private")
    put(source / "main.cpp", """
#include <cstdio>
int main(int argumentCount, char** arguments) {
    if (argumentCount != 2)
        return 2;
    auto* stream = std::fopen(arguments[1], "rb");
    if (!stream)
        return 3;
    const int first = std::fgetc(stream);
    std::fclose(stream);
    return first == 'm' ? 0 : 1;
}
""")
    exercise()

print("[checkpoint]", case)
