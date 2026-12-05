#!/usr/bin/env python3
"""Record the executed no-SDK implementation closure and optionally reclaim verified binaries."""
import argparse
import hashlib
import json
from pathlib import Path
import re
import shutil
import subprocess

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument('--build', type=Path, required=True)
parser.add_argument('--evidence', type=Path, required=True)
parser.add_argument('--reclaim', action='store_true')
parser.add_argument('--build-root', type=Path, help='Explicit temporary build root, including goinfre')
args = parser.parse_args()
repository = Path(__file__).resolve().parents[3]
verification = (repository / '.flowui/agentic/verification').resolve()
build = args.build.resolve()
evidence = args.evidence.resolve()
build_root = args.build_root.resolve() if args.build_root else verification
if not build.is_relative_to(build_root) or build == build_root or not evidence.is_relative_to(verification):
    parser.error('Build must be inside the declared build root; evidence must be under repository verification')
evidence.mkdir(parents=True, exist_ok=True)

def execute(label, command):
    completed = subprocess.run(command, text=True, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
    (evidence / (label + '.log')).write_text(completed.stdout)
    if completed.returncode:
        raise SystemExit(f'{label} failed with exit code {completed.returncode}')
    return completed.stdout

def digest(path):
    result = hashlib.sha256()
    with path.open('rb') as stream:
        while chunk := stream.read(1024 * 1024):
            result.update(chunk)
    return result.hexdigest()

commands = execute('implementation-commands', ['ninja', '-C', str(build), '-t', 'commands', 'flowui'])
dependencies = execute('implementation-dependencies', ['ninja', '-C', str(build), '-t', 'deps'])
sources = sorted(set(re.findall(r' -c (\S+)', commands)))
native_sources = [source for source in sources if '/Providers/renderer/vulkan/' in source or '/Providers/platform/glfw/' in source]
observed_dependencies = sorted(set(line.strip() for line in dependencies.splitlines() if line.startswith('    ')))
native_dependencies = [path for path in observed_dependencies if re.search(r'/(vulkan|GLFW)/|/vk_mem_alloc\.h$', path)]
libraries = list((build / 'flowui').glob('libflowui.a')) + list((build / 'flowui').glob('libflowui.so'))
if len(libraries) != 1:
    raise SystemExit('Expected one actual configured library')
symbols = execute('undefined-symbols', ['nm', '-u', str(libraries[0])])
native_symbols = sorted(set(re.findall(r'\b(?:vk[A-Z]\w*|vma[A-Z]\w*|glfw\w*)\b', symbols)))
exports = list((build / 'flowui').glob('FlowUiConfig.cmake'))
if len(exports) != 1:
    raise SystemExit('Expected configured package dependency file')
configuration = exports[0].read_text()
native_packages = re.findall(r'find_dependency\(\s*(Vulkan|glfw3|glslang)\b', configuration)
source_hashes = {}
for source in sources:
    path = Path(source)
    if path.is_file() and path.is_relative_to(repository):
        source_hashes[str(path.relative_to(repository))] = digest(path)
report = {'native_sources': native_sources, 'native_dependencies': native_dependencies,
          'native_symbols': native_symbols, 'native_package_requests': native_packages,
          'compiled_source_count': len(sources), 'dependency_count': len(observed_dependencies),
          'source_sha256': source_hashes, 'library': {'name': libraries[0].name,
              'bytes': libraries[0].stat().st_size, 'sha256': digest(libraries[0])},
          'commands_exit_code': 0, 'dependencies_exit_code': 0, 'symbols_exit_code': 0}
if native_sources or native_dependencies or native_symbols or native_packages:
    (evidence / 'result.json').write_text(json.dumps(report, indent=2) + '\n')
    raise SystemExit('Recording output contains an unexpected native dependency')
report['passed'] = True
shutil.copy2(build / 'CMakeCache.txt', evidence / 'CMakeCache.txt')
shutil.copy2(exports[0], evidence / 'FlowUiConfig.cmake')
for generated in build.glob('flowui/include/FlowUi/Public/Core/configuration/BuildConfig.hpp'):
    shutil.copy2(generated, evidence / 'BuildConfig.hpp')
if args.reclaim:
    if not build.name.startswith('recording-app'):
        parser.error('Only recording fixture build trees may be reclaimed')
    reclaimed = 0
    candidates = [build / 'flowui/CMakeFiles/flowui.dir']
    candidates += list((build / 'CMakeFiles').glob('flowui_recording*.dir'))
    candidates += libraries + [path for path in build.glob('flowui_recording*') if path.is_file()]
    for path in candidates:
        if path.is_symlink():
            temporary = path.resolve()
            if not temporary.is_relative_to(Path('/tmp/flowui-phase4-final-intermediates')):
                raise SystemExit('Refusing to remove an unrelated intermediate symlink')
            reclaimed += sum(item.stat().st_size for item in temporary.rglob('*') if item.is_file())
            shutil.rmtree(temporary)
            path.unlink()
        elif path.is_dir():
            reclaimed += sum(item.stat().st_size for item in path.rglob('*') if item.is_file())
            shutil.rmtree(path)
        elif path.is_file():
            reclaimed += path.stat().st_size
            path.unlink()
    report['reclaimed_bytes'] = reclaimed
(evidence / 'result.json').write_text(json.dumps(report, indent=2) + '\n')
print(f"SDK-free dependency closure passed: {len(sources)} compiled sources; {len(observed_dependencies)} headers/dependencies")
