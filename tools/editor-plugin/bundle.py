"""Translate explicitly selected local Linux bundles to the editor's launch list."""
import argparse
import json
from pathlib import Path
import re


def unique(pairs):
    result = {}
    for key, value in pairs:
        if key in result:
            raise ValueError(f'duplicate key {key!r}')
        result[key] = value
    return result


def identifier(value):
    if not isinstance(value, str) or not re.fullmatch(r'[a-z0-9._-]{1,64}', value):
        raise ValueError('invalid plugin ID')
    return value


def version(value):
    if type(value) is not int or not 1 <= value <= 65535:
        raise ValueError('expected integer version 1–65535')
    return value


def read_bundle(directory):
    manifest = directory / 'plugin.json'
    library = directory / 'plugin.so'
    for path in (manifest, library):
        if path.is_symlink() or not path.is_file():
            raise ValueError(f'expected a regular file at {path}')
    with manifest.open('rb') as stream:
        raw = stream.read(16385)
    if len(raw) > 16384:
        raise ValueError('oversized manifest')
    obj = json.loads(raw.decode('utf-8'), object_pairs_hook=unique)
    if (not isinstance(obj, dict) or set(obj) - {'schema', 'id', 'version', 'requires'}
            or type(obj.get('schema')) is not int or obj['schema'] != 1):
        raise ValueError('expected schema 1 with id, version and optional requires')
    deps = obj.get('requires', {})
    if not isinstance(deps, dict):
        raise ValueError('expected a dependency map')
    return dict(id=identifier(obj.get('id')), version=version(obj.get('version')),
                path=str(library.resolve(strict=True)),
                requires={identifier(k): version(v) for k, v in deps.items()})


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('bundles', type=Path, nargs='+')
    args = parser.parse_args()
    if len(args.bundles) > 8:
        parser.error('at most eight bundles')
    entries = []
    for directory in args.bundles:
        try:
            entries.append(read_bundle(directory))
        except (ValueError, OSError, RecursionError) as exc:
            parser.error(f'{directory}: {exc}')
    # Dependency graph, conflicts and descriptor ABI stay with the editor.
    result = json.dumps(entries, separators=(',', ':'))
    if len(result) > 16384:
        parser.error('launch list exceeds 16 KiB')
    print(result)


if __name__ == '__main__':
    main()
