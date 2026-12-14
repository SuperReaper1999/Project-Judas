"""Exercise a moved Linux compiler component with its own parser and cache."""
import os
from pathlib import Path
import subprocess
import sys
import tempfile


def prove(build, scratch):
    project = Path(__file__).resolve().parents[1] / 'Delivery.judasproj'
    with tempfile.TemporaryDirectory(dir=scratch) as tmp:
        root = Path(tmp).resolve()
        stage = root / 'stage'
        subprocess.run(['cmake', '--install', build, '--component', 'JudasScriptCompiler',
                        '--prefix', stage], check=True, stdout=subprocess.DEVNULL)
        sdk = stage.rename(root / 'Moved SDK')
        tool = sdk / 'bin/judas_sdk_script_check'
        cache = root / 'cache'
        env = dict(os.environ, XDG_CACHE_HOME=str(cache), JUDAS_TYPESCRIPT=str(root / 'missing.js'))
        env.pop('JUDAS_ENGINE_ROOT', None)

        def check(diagnostic=None):
            result = subprocess.run([tool, project], cwd=root, env=env, timeout=120,
                                    stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
            if diagnostic:
                if result.returncode != 1 or diagnostic not in result.stdout:
                    raise RuntimeError(result.stdout)
            elif result.returncode or '0 compile/link failures' not in result.stdout:
                raise RuntimeError(result.stdout)
            return result.stdout

        print(check().strip())
        objects = list(cache.rglob('*.so'))
        stamps = {p: p.stat().st_mtime_ns for p in objects}
        if not stamps or any(sdk.rglob('*.so')):
            raise RuntimeError('Expected compiled modules only in the user cache')
        check()
        if stamps != {p: p.stat().st_mtime_ns for p in cache.rglob('*.so')}:
            raise RuntimeError('Warm run rebuilt the modules')
        header = sdk / 'share/judas/compiler/src/scripting/compiled/Values.h'
        header.write_text(header.read_text() + '\n// stale ABI\n')
        check('Native Play compiler or ABI changed')
        print('PASS relocated compiler, bundled parser, warm cache and stale ABI refusal')


if __name__ == '__main__':
    prove(Path(sys.argv[1]).resolve(), sys.argv[2])
