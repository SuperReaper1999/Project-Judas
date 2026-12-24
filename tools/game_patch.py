"""Local Linux game deltas. Inputs must be quiescent, trusted export directories."""
import argparse
import ctypes
import hashlib
import json
import os
from pathlib import Path
import re
import shutil
import stat
import subprocess
import sys
import tempfile

LIMIT = 32 * 1024 * 1024
DIGEST = re.compile('[0-9a-f]{64}')


def require(ok, message):
    if not ok:
        raise ValueError(message)


def canonical(data):
    return json.dumps(data, sort_keys=True, separators=(',', ':'), allow_nan=False).encode()


def identity(data):
    return hashlib.sha256(canonical(data)).hexdigest()


def safe(name):
    require(isinstance(name, str) and not name.lower().endswith('.save') and name.isprintable() and ':' not in name and
            '\\' not in name and all(part not in ('', '.', '..', 'saves')
                                    for part in name.lower().split('/')), f'unsafe path {name!r}')
    name.encode('utf-8')


def inventory(root):
    records = {}

    def walk(directory):
        for path in directory.iterdir():
            name = path.relative_to(root).as_posix()
            safe(name)
            info = path.lstat()
            mode = stat.S_IMODE(info.st_mode)
            require(mode <= 0o777, f'special permissions on {name}')
            if stat.S_ISDIR(info.st_mode):
                records[name] = {'mode': mode}
                walk(path)
            else:
                require(stat.S_ISREG(info.st_mode), f'link or special file {name}')
                with path.open('rb') as stream:
                    digest = hashlib.file_digest(stream, 'sha256').hexdigest()
                records[name] = {'mode': mode, 'bytes': info.st_size, 'sha256': digest}

    walk(root)
    return records


def package(root):
    files = inventory(root)

    def read(name):
        require(files[name]['bytes'] <= LIMIT, f'oversized {name}')
        return (root / name).read_text(encoding='utf-8')

    marker = re.fullmatch('JudasPackage 1\nproject "game.judasproj"\nsave-id "([0-9a-f]{64})"\n',
                          read('judas-package.txt'))
    require(marker, 'invalid game marker')
    project = read('game.judasproj')
    require(project.startswith('JudasProject 1\n') and
            re.findall('^save-identity "([^"]*)"$', project, re.M) == [marker[1]], 'save identity mismatch')
    provenance = json.loads(read('BUILD_PROVENANCE.json'))
    runtime = provenance['runtime']
    require(provenance['schema'] == 1 and runtime['platform'] == 'Linux' and
            runtime['architecture'] and all(runtime[key] == provenance['exporter'][key]
                                            for key in ('platform', 'architecture', 'build_id')) and
            files['judas']['mode'] & 0o100 and files['judas']['sha256'] == provenance['runtime_sha256'],
            'invalid Linux runtime or provenance')
    deps = json.loads(read('DEPENDENCIES.json'))
    require(deps['version'] == 1 and all(isinstance(deps[k], list)
                                         for k in ('included', 'scenes', 'auxiliary')), 'invalid dependencies')
    startup = re.findall('^startup-scene "([^"]+)"$', project, re.M)
    require(len(startup) == 1 and startup[0] in deps['scenes'], 'missing startup scene')
    expected = {'game-icon.png', 'engine/licenses/DejaVuSans.txt',
                'game.judasproj', 'judas', 'judas-package.txt', 'RUNTIME_REQUIREMENTS.txt',
                'BUILD_PROVENANCE.json', 'DEPENDENCIES.json', 'engine/licenses/Judas.txt',
                'engine/third_party/RUNTIME_NOTICES.txt', 'engine/assets/fonts/DejaVuSans.ttf',
                *deps['scenes'], *deps['auxiliary']}
    for asset in deps['included']:
        name = asset['path']
        require(all(files[name][k] == asset[k] for k in ('sha256', 'bytes')), f'damaged asset {name}')
        meta = read(name + '.judasmeta').splitlines()
        require(meta[:3] == ['JudasAssetMeta 1', f'id "{asset["id"]}"', f'type {asset["type"]}'],
                f'bad asset metadata {name}')
        expected.update((name, name + '.judasmeta'))
    for name in expected:
        require('bytes' in files.get(name, {}), f'missing package file {name}')
    for name, record in files.items():
        if 'bytes' in record:
            require(name in expected or
                    name.startswith(('engine/assets/', 'engine/licenses/', 'engine/third_party/')) or
                    Path(name).name in ('LICENSE', 'LICENSE.txt', 'LICENSE.md', 'COPYING'),
                    f'unexpected package file {name}')
    files['.'] = {'mode': stat.S_IMODE(root.stat().st_mode)}
    return (marker[1], runtime['architecture']), files


def payload(base, target):
    # Only destination paths from the validated target are ever written.
    blobs = {}
    require(set(target['.']) == {'mode'}, 'missing package root')
    for name, entry in target.items():
        if name != '.':
            safe(name)
        require(isinstance(entry, dict) and type(entry['mode']) is int and
                0 <= entry['mode'] <= 0o777, f'invalid mode {name}')
        if '/' in name:
            require(set(target[name.rsplit('/', 1)[0]]) == {'mode'}, f'invalid parent {name}')
        if set(entry) == {'mode'}:
            continue
        require(set(entry) == {'mode', 'bytes', 'sha256'} and type(entry['bytes']) is int and
                entry['bytes'] >= 0 and DIGEST.fullmatch(entry['sha256']), f'invalid file {name}')
        if base.get(name, {}).get('sha256') != entry['sha256']:
            blobs[entry['sha256']] = name
    return blobs


def validate_delta(root, base, pin):
    contents = inventory(root)
    meta = contents['patch.json']
    require(meta['bytes'] <= LIMIT and meta['sha256'] == pin, 'patch manifest digest mismatch')
    data = json.loads((root / 'patch.json').read_bytes())
    require(identity(data) == pin and set(data) == {'format', 'base', 'target', 'files'} and
            data['format'] == 'JudasGameDelta1' and data['base'] == identity(base),
            'wrong base or patch format')
    target = data['files']
    require(isinstance(target, dict) and identity(target) == data['target'], 'wrong target digest')
    blobs = payload(base, target)
    require(set(contents) == {'patch.json', 'payload', *('payload/' + h for h in blobs)}
            and set(contents['payload']) == {'mode'}, 'missing or unexpected payload')
    for digest, name in blobs.items():
        entry = contents['payload/' + digest]
        require(entry['sha256'] == digest and entry['bytes'] == target[name]['bytes'],
                f'corrupt payload for {name}')
    return target


def reconstruct(root, base, delta, target, stage):
    for name, entry in sorted(target.items()):
        dest = stage / name
        if 'sha256' not in entry:
            if name != ".":
                dest.mkdir()
            continue
        digest = entry['sha256']
        source = root / name if base.get(name, {}).get('sha256') == digest else delta / 'payload' / digest
        shutil.copyfile(source, dest)
        dest.chmod(entry['mode'])
    for name in sorted(target, key=lambda n: len(Path(n).parts), reverse=True):
        if 'sha256' not in target[name]:
            (stage / name).chmod(target[name]['mode'])


def run(action, first, second, output, pin=None):
    require(action in ('create', 'stage'), 'unknown operation')
    paths = [Path(p).absolute() for p in (first, second, output)]
    for path in paths:
        require(path.resolve() == path and not path.is_symlink(), f'linked path {path}')
        require(sum(path.is_relative_to(other) for other in paths) == 1, 'overlapping paths')
    root, other, out = paths
    require(root.is_dir() and other.is_dir() and not out.exists(), 'need two inputs and a fresh output')
    game, base = package(root)
    with tempfile.TemporaryDirectory(dir=out.parent, prefix='.judas-delta-') as temp:
        stage = Path(temp) / 'game'
        stage.mkdir()
        delta = other
        if action == 'create':
            new_game, target = package(other)
            require(game == new_game, 'different game or architecture')
            delta = Path(temp) / 'patch'
            (delta / 'payload').mkdir(parents=True)
            data = dict(format='JudasGameDelta1', base=identity(base), target=identity(target), files=target)
            pin = identity(data)
            (delta / 'patch.json').write_bytes(canonical(data))
            for digest, name in payload(base, target).items():
                shutil.copyfile(other / name, delta / 'payload' / digest)
        target = validate_delta(delta, base, pin)
        reconstruct(root, base, delta, target, stage)
        require(package(stage) == (game, target), 'reconstructed game differs from target')
        # Linux RENAME_NOREPLACE also protects against a concurrent output creator.
        rename = ctypes.CDLL(None, use_errno=True).renameat2
        source = delta if action == 'create' else stage
        if rename(-100, os.fsencode(source), -100, os.fsencode(out), 1):
            error = ctypes.get_errno()
            raise OSError(error, os.strerror(error), out)
    return dict(patch=pin, base=identity(base), target=identity(target),
                added=sorted(target.keys() - base.keys()), removed=sorted(base.keys() - target.keys()),
                changed=sorted(k for k in base.keys() & target.keys() if base[k] != target[k]))


def prepare(project, base, output, exporter):
    """Editor entry point. Caller supplies the trusted sibling exporter."""
    if sys.version_info < (3, 11):
        raise ValueError('Python 3.11 or newer is required')
    project = project.resolve(strict=True)
    base, output = base.absolute(), output.absolute()
    require(project.is_file() and project.suffix == '.judasproj', 'expected a project file')
    for path in (base, output):
        require(path.resolve() == path and not path.is_symlink(), f'linked or ambiguous path {path}')
        require(not path.is_relative_to(project.parent) and not project.is_relative_to(path),
                'choose paths outside the project')
    require(not output.exists() and output.parent.is_dir(), 'choose a new folder under an existing parent')
    require(not output.is_relative_to(base), 'patch folder must be outside the prior game')
    require(base.is_dir(), 'previous game folder not found')
    package(base)  # Reject damaged inputs before spending time compiling.
    with tempfile.TemporaryDirectory(dir=output.parent, prefix='.judas-patch-export-') as work:
        target = Path(work) / 'target'
        result = subprocess.run([exporter, project, target], stdout=subprocess.PIPE,
                                stderr=subprocess.STDOUT, timeout=1500)
        log = result.stdout.decode('utf-8', errors='replace').strip()
        require(result.returncode == 0, 'full export failed: ' + log[-4096:])
        receipt = run('create', base, target, output)
        size = sum(f.stat().st_size for f in output.rglob('*') if f.is_file())
        full_size = sum(f.stat().st_size for f in target.rglob('*') if f.is_file())
        print(f'Patch ready: {output}\nPatch {size:,} bytes including manifest. Full game {full_size:,} bytes.')
        print('  |  '.join(f'{len(receipt[k])} {k}' for k in ('added', 'changed', 'removed')))
        for key in ('base', 'target', 'patch'):
            print(f'{key.capitalize()} SHA-256: {receipt[key]}')
        for key in ('added', 'changed', 'removed'):
            paths = receipt[key]
            print(f'{key.capitalize()} ({len(paths)}):', ', '.join(paths[:8]) or 'none',
                  '...' if len(paths) > 8 else '')
        print('Test saves separately. Keep the original game.')
        warnings = [line for line in log.splitlines() if not line.startswith('Exported ')]
        if warnings:
            print('Exporter diagnostics:', '\n'.join(warnings)[:4096])


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    commands = parser.add_subparsers(dest='action', required=True)
    for name, args in [('create', ('base', 'target', 'patch')), ('stage', ('base', 'patch', 'output'))]:
        sub = commands.add_parser(name)
        for arg in args:
            sub.add_argument(arg, type=Path)
        if name == 'stage':
            sub.add_argument('--sha256', required=True)
    editor = commands.add_parser('prepare', help='export a saved project using a trusted local exporter')
    for arg in ('project', 'base', 'output', 'exporter'):
        editor.add_argument(arg, type=Path)
    args = parser.parse_args()
    try:
        if args.action == 'prepare':
            prepare(args.project, args.base, args.output, args.exporter)
        else:
            print(json.dumps(run('create', args.base, args.target, args.patch) if args.action == 'create'
                             else run('stage', args.base, args.patch, args.output, args.sha256), indent=2))
    except (OSError, ValueError, KeyError, TypeError, RecursionError, AttributeError,
            subprocess.TimeoutExpired) as exc:
        if args.action == 'prepare':
            parser.exit(2, f'{exc}\n')
        parser.error(str(exc))
