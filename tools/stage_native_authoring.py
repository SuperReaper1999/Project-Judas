"""Record the Linux SDK runtime link and stage a checkout-independent authoring tree."""
import argparse
import json
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

import package_sdk


def record(output, command):
    subprocess.run(command, check=True)
    output.write_text(json.dumps(command))


def stage(build, destination, notices):
    if destination.exists() or destination.is_symlink():
        raise FileExistsError(f'Choose a new SDK directory: {destination}')
    identity = package_sdk.identity(build / 'judas-build-info-Release.json')
    if identity.get('vulkan'):
        if not notices:
            raise ValueError('Vulkan authoring requires --vulkan-notices matching the linked libraries')
        package_sdk.vulkan_notices(notices)
    command = json.loads((build / 'authoring/link.json').read_text())
    destination.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=destination.parent) as tmp:
        root = Path(tmp) / 'sdk'
        for component in ('JudasScriptCompiler', 'JudasAuthoring'):
            subprocess.run(['cmake', '--install', build, '--component', component,
                            '--prefix', root], check=True)
        for name in ('judas_editor', 'judas_export', 'judas_mod', 'judas', 'judas_sdk_script_check'):
            if package_sdk.probe_identity(root / 'bin' / name) != identity:
                raise ValueError('Rebuild judas_native_authoring before staging: ' + name)
        if identity.get('vulkan'):
            shutil.copytree(notices, root / package_sdk.VULKAN_NOTICES)
        (root / 'BUILD_INFO.json').write_text(json.dumps(identity, indent=2))
        kit = root / 'share/judas/player'
        kit.mkdir()
        args, inputs, skipped = [], {}, set()
        command = iter(command)
        compiler = next(command)
        for item in command:
            if item == '-o':
                next(command)
                continue
            if item == '-Wl,--export-dynamic-symbol=*13JudasCompiled*':
                args.append(item)
                continue
            if item.startswith(('-Wl,--dependency-file=', '-Wl,--export-dynamic-symbol=')):
                continue
            path = Path(item)
            if path.name in ('DesktopHost.cpp.o', 'DesktopDebugger.cpp.o'):
                skipped.add(path.name)
                continue
            if path.suffix in ('.a', '.o'):
                source = (build / path).resolve(strict=True)
                if path.name in inputs and inputs[path.name] != source:
                    raise ValueError('Ambiguous link input: ' + item)
                inputs[path.name] = source
                args.append(path.name)
            elif '/' not in item and (item.startswith(('-l', '-O', '-D', '-f', '-m')) or item == '-pthread'):
                args.append(item)
            elif path.is_absolute() and '.so' in path.suffixes and path.is_relative_to('/usr/lib'):
                args.append(item)
            else:
                raise ValueError('Unsupported portable link input: ' + item)
        if len(skipped) != 2 or not {'main.cpp.o', 'libjudas_native_engine.a'} <= inputs.keys():
            raise ValueError('Incomplete installed runtime link')
        if any('quickjs' in arg.lower() or arg == 'libjudas_engine.a' for arg in args):
            raise ValueError('Interpreter dependency in installed runtime')
        for name, source in inputs.items():
            shutil.copyfile(source, kit / name)
        files = [p for p in (root / 'share/judas').rglob('*') if p.is_file()]
        hashes = {str(p.relative_to(root)): package_sdk.digest(p) for p in files}
        (kit / 'link.json').write_text(json.dumps(dict(compiler=compiler, args=args, hashes=hashes), indent=2))
        root.rename(destination)


if __name__ == '__main__':
    if sys.argv[1:2] == ['--record']:
        record(Path(sys.argv[2]), sys.argv[3:])
    else:
        parser = argparse.ArgumentParser(description=__doc__)
        parser.add_argument('build', type=Path)
        parser.add_argument('destination', type=Path)
        parser.add_argument('--vulkan-notices', type=Path)
        args = parser.parse_args()
        stage(args.build.resolve(), args.destination.absolute(), args.vulkan_notices)
