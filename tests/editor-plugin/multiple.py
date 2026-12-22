"""Run through the workspace guard with a desktop build and fresh output directory."""
from pathlib import Path
import json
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
    for name in ('Counter', 'Review', 'Drop', 'Twin', 'Fault'):
        fault = name == 'Fault'
        sample = 'Drop' if name == 'Twin' else name
        source = 'tests/editor-plugin/Fault.cpp' if fault else f'tools/editor-plugin/{sample}.c'
        subprocess.run(['c++' if fault else 'cc', '-shared', '-fPIC', '-I', root/'src/editor',
                        root/source, '-o', out/(name.lower()+'.so')], check=True)

    def run(api, name, config, expected, mode='multi-invalid'):
        prefix = out / (api + '-' + name)
        variables = dict(env, JUDAS_GRAPHICS=api, JUDAS_EDITOR_AUTOTEST=str(prefix),
                         JUDAS_EDITOR_AUTOTEST_PLUGIN=mode, JUDAS_EDITOR_PLUGINS=json.dumps(config))
        log = prefix.with_suffix('.log')
        with log.open('w') as stream:
            subprocess.run([build/'judas_editor', project], env=variables, cwd=out,
                           stdout=stream, stderr=stream, timeout=90, check=True)
        text = log.read_text()
        assert expected in text and ': FAIL' not in text, text[-900:]
        if mode == 'multi':
            for label in ('edit and reload during job', 'undo after panel unload',
                          'independent job retirement', 'set shutdown'):
                assert label + ': PASS' in text
        assert baseline == (scene.read_bytes(), project.read_bytes())
        print(api, name, 'passed', flush=True)

    counter = dict(id='counter', path=str(out/'counter.so'), version=2)
    review = dict(id='review', path=str(out/'review.so'), requires={'counter': 2})
    drop = dict(id='drop', path=str(out/'drop.so'))
    twin = dict(id='twin', path=str(out/'twin.so'))
    for api in ('opengl', 'vulkan'):
        run(api, 'panels', [review, drop, counter, twin], 'independent simulation completed: PASS', 'multi')
        run(api, 'fault', [review, drop, dict(counter, path=str(out/'fault.so'))],
            'provider failure isolated: PASS', 'multi-fault')
    (out/'alias.so').symlink_to(out/'counter.so')
    run('opengl', 'duplicate', [counter, dict(review, id='counter')], 'Duplicate plugin ID')
    run('opengl', 'alias', [counter, dict(review, path=str(out/'alias.so'))], 'Duplicate library')
    run('opengl', 'missing', [review], 'missing dependency: counter')
    run('opengl', 'version', [review, dict(counter, version=1)], 'requires counter version 2')
    run('opengl', 'cycle', [review, drop, dict(counter, requires={'review': 1})], 'Dependency cycle')


if __name__ == '__main__':
    main(*[Path(arg).resolve() for arg in sys.argv[1:]])
