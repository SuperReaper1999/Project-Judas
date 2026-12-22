#!/usr/bin/env python3
"""Generate the immutable script registry and link it with an installed Linux player."""
import hashlib
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile


def build(project, destination):
    tools = Path(__file__).resolve().parent
    # The compact kit installs in bin/. Full SDK tools live beside BUILD_INFO.
    root = tools if (tools / 'BUILD_INFO.json').is_file() else tools.parent
    if root != tools and (tools.name != 'bin' or not (root / 'BUILD_INFO.json').is_file()):
        raise ValueError('Missing installed SDK build identity')
    compiler = root / 'share/judas/compiler'
    kit = root / 'share/judas/player'
    link = json.loads((kit / 'link.json').read_text())
    for name, expected in link['hashes'].items():
        with (root / name).open('rb') as stream:
            actual = hashlib.file_digest(stream, 'sha256').hexdigest()
        if actual != expected:
            raise ValueError('Installed compiler or player input changed: ' + name)
    with tempfile.TemporaryDirectory(dir=destination.parent) as tmp:
        source = Path(tmp) / 'JudasGameScript.cpp'
        obj = source.with_suffix('.cpp.o')
        env = dict(os.environ, JUDAS_TYPESCRIPT=str(compiler / 'parser/typescript.js'))
        subprocess.run(['/bin/sh', compiler / 'scripts/authoring_node.sh',
                        compiler / 'scripts/native_objects.mjs', project, source,
                        '--project', tools / 'judas_export'], check=True, cwd=compiler, env=env)
        subprocess.run([link['compiler'], '-std=gnu++17', '-DNDEBUG', '-O2', '-fno-fast-math',
                        '-ffp-contract=off', '-I', compiler / 'src', '-c', source, '-o', obj],
                       cwd=kit, check=True)
        player = Path(tmp) / 'judas'
        subprocess.run([link['compiler'], obj, *link['args'], '-o', player], cwd=kit, check=True)
        os.link(player, destination)


if __name__ == '__main__':
    try:
        build(Path(sys.argv[1]).resolve(strict=True), Path(sys.argv[2]).absolute())
    except (OSError, ValueError, KeyError, subprocess.CalledProcessError) as error:
        sys.exit(str(error))
