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
    second = root / 'projects/browser_player_lab/Browser_Player_Lab.judasproj'
    documents = (scene, project, second, second.parent / 'Scenes/main.judas')
    baseline = [path.read_bytes() for path in documents]
    env = {k: v for k, v in os.environ.items() if not k.startswith('JUDAS_')}
    env.update(SDL_AUDIODRIVER='dummy', SDL_VIDEODRIVER='x11', JUDAS_EDITOR_AUTOTEST_PLAY_CYCLES='1',
               JUDAS_EDITOR_AUTOTEST_SECOND_PROJECT=str(second),
               XDG_CONFIG_HOME=str(out/'config'), XDG_DATA_HOME=str(out/'data'),
               XDG_STATE_HOME=str(out/'state'), XDG_CACHE_HOME=str(out/'cache'))
    kit = build/'share/judas/editor-plugin/v1'
    packaged = (build/'SDK_MANIFEST.json').is_file()
    include = kit/'include' if packaged else root/'src/editor'
    examples = kit/'examples' if packaged else root/'tools/editor-plugin'
    for name in ('Counter', 'Review', 'Drop', 'Twin', 'Fault'):
        fault = name == 'Fault'
        sample = 'Drop' if name == 'Twin' else name
        source = root/'tests/editor-plugin/Fault.cpp' if fault else examples/f'{sample}.c'
        if packaged:
            local = out/source.name
            local.write_bytes(source.read_bytes())
            source = local
        subprocess.run(['c++' if fault else 'cc', '-shared', '-fPIC', '-I', include,
                        source, '-o', out/(name.lower()+'.so')], check=True)

    def run(api, name, config, expected, mode='multi-invalid'):
        prefix = out / (api + '-' + name)
        variables = dict(env, JUDAS_GRAPHICS=api, JUDAS_EDITOR_AUTOTEST=str(prefix),
                         JUDAS_EDITOR_AUTOTEST_PLUGIN=mode, JUDAS_EDITOR_PLUGINS=config if isinstance(config, str) else json.dumps(config))
        log = prefix.with_suffix('.log')
        with log.open('w') as stream:
            subprocess.run([build/'judas_editor', project], env=variables, cwd=out,
                           stdout=stream, stderr=stream, timeout=90, check=True)
        text = log.read_text()
        assert expected in text and ': FAIL' not in text, text[-900:]
        if mode == 'multi':
            for label in ('edit and reload during job', 'undo after panel unload',
                          'independent job retirement', 'project switch retires job and clears selection history', 'set shutdown'):
                assert label + ': PASS' in text
        assert baseline == [path.read_bytes() for path in documents]
        print(api, name, 'passed', flush=True)

    counter = dict(id='counter', path=str(out/'counter.so'), version=2)
    review = dict(id='review', path=str(out/'review.so'), requires={'counter': 2})
    drop = dict(id='drop', path=str(out/'drop.so'))
    twin = dict(id='twin', path=str(out/'twin.so'))
    panels = [review, drop, counter, twin]
    if packaged:
        helper = [sys.executable, '-B', kit/'bundle.py']
        dirs = []
        for entry in panels:
            folder = out/entry['id']
            folder.mkdir()
            dirs.append(folder)
            library = folder/'plugin.so'
            Path(entry['path']).rename(library)
            entry['path'] = str(library)
            data = dict(entry, schema=1, version=entry.get("version", 1))
            del data['path']
            (folder/'plugin.json').write_text(json.dumps(data))
        panels = subprocess.check_output([*helper, *dirs], text=True)
        assert json.loads(panels)[0]['requires'] == {'counter': 2}
        bad = out/'bad'
        bad.mkdir()
        (bad/'plugin.so').touch()
        for value in ('{', '{"schema":2,"id":"a","version":1}',
                      '{"schema":1,"id":"x","id":"y","version":1}',
                      '{"schema":1,"id":"x","version":true}',
                      '{"schema":1,"id":"x","version":1,"path":"other.so"}'):
            (bad/'plugin.json').write_text(value)
            rejected = subprocess.run([*helper, bad], capture_output=True)
            assert rejected.returncode == 2 and not rejected.stdout
        print('bundle manifest controls passed', flush=True)
    for api in ('opengl', 'vulkan'):
        run(api, 'panels', panels, 'independent simulation completed: PASS', 'multi')
        run(api, 'fault', [review, drop, dict(counter, path=str(out/'fault.so'))],
            'provider failure isolated: PASS', 'multi-fault')
    (out/'alias.so').symlink_to(counter['path'])
    run('opengl', 'duplicate', [counter, dict(review, id='counter')], 'Duplicate plugin ID')
    run('opengl', 'alias', [counter, dict(review, path=str(out/'alias.so'))], 'Duplicate library')
    run('opengl', 'missing', [review], 'missing dependency: counter')
    run('opengl', 'version', [review, dict(counter, version=1)], 'requires counter version 2')
    run('opengl', 'cycle', [review, drop, dict(counter, requires={'review': 1})], 'Dependency cycle')


if __name__ == '__main__':
    main(*[Path(arg).resolve() for arg in sys.argv[1:]])
