"""Run through the workspace guard with a desktop build and fresh output directory."""
from pathlib import Path
import os
import subprocess
import sys

root = Path(__file__).resolve().parents[2]


def main(build, out):
    out.mkdir()
    project = root / 'projects/native_delivery/Delivery.judasproj'
    scene = project.parent / 'Scenes/Delivery.judas'
    baseline = scene.read_bytes(), project.read_bytes()
    env = {k: v for k, v in os.environ.items() if not k.startswith('JUDAS_')}
    env.update(SDL_AUDIODRIVER='dummy', SDL_VIDEODRIVER='x11', JUDAS_EDITOR_AUTOTEST_PLAY_CYCLES='1',
               XDG_CONFIG_HOME=str(out/'config'), XDG_DATA_HOME=str(out/'data'),
               XDG_STATE_HOME=str(out/'state'), XDG_CACHE_HOME=str(out/'cache'))
    for source, name in [('tools/editor-plugin/Drop.c', 'drop'), ('tests/editor-plugin/BadDrop.c', 'bad')]:
        subprocess.run(['cc', '-fPIC', '-shared', '-std=c11', '-I', root/'src/editor',
                        root/source, '-o', out/(name + '.so')], check=True)
    results = []
    cases = [('drop', 'supported drop result'), ('repeat', 'supported drop result'),
             ('drop-cancel', 'drop cancelled'), ('drop-unload', 'unload retires drop'),
             ('drop-reset', 'project replacement retires drop'), ('drop-shutdown', 'quit while drop active'),
             ('drop-invalid', 'invalid drop rejected')]
    for api in ('opengl', 'vulkan'):
        for name, label in cases:
            prefix = out / (api + '-' + name)
            invalid = name == 'drop-invalid'
            variables = dict(env, JUDAS_GRAPHICS=api, JUDAS_EDITOR_AUTOTEST=str(prefix),
                             JUDAS_EDITOR_AUTOTEST_PLUGIN='drop-hidden' if name == 'repeat' else name,
                             JUDAS_EDITOR_PLUGIN=str(out/('bad.so' if invalid else 'drop.so')))
            log = prefix.with_suffix('.log')
            with log.open('w') as stream:
                subprocess.run([build/'judas_editor', project], env=variables, cwd=out,
                               stdout=stream, stderr=stream, timeout=90, check=True)
            text = log.read_text()
            assert label + ': PASS' in text and ': FAIL' not in text, text[-900:]
            assert 'drop preserved authored document: PASS' in text
            if invalid:
                assert 'all invalid requests rejected' in text
            else:
                assert 'selection changed during simulation: PASS' in text
            if name == 'repeat':
                assert 'simulation advanced with panel hidden: PASS' in text
            if name in ('drop', 'repeat'):
                results.append(next(line for line in text.splitlines() if line.startswith('[drop] steps=')))
                assert prefix.with_suffix('.result.png').exists()
            assert baseline == (scene.read_bytes(), project.read_bytes())
            print(api, name, 'passed', flush=True)
    assert len(results) == 4 and len(set(results)) == 1, results
    print(results[0])


if __name__ == '__main__':
    main(*[Path(arg).resolve() for arg in sys.argv[1:]])
