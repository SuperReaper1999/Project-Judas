"""Guarded Linux editor proof. Generate one small scene from two Audio Lab clips."""
import os
from pathlib import Path
import shutil
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[2]
LAB = ROOT / 'projects/audio_lab'


def prepare(root):
    audio = root / 'Assets/audio'
    audio.mkdir(parents=True)
    (root / 'Scenes').mkdir()
    for name in ('pulse.wav', 'tone.wav', 'hall.judasreverb'):
        for suffix in ('', '.judasmeta'):
            shutil.copyfile(LAB / 'Assets/audio' / (name + suffix), audio / (name + suffix))
    # Use the stock emitter and its mixer group policy, without the lab controller.
    scene = (LAB / 'Scenes/listening.judas').read_text()
    emitter = scene[scene.index('object 21 '):scene.index('object 22 ')]
    (root / 'Scenes/start.judas').write_text(scene.split('object 1 ')[0] + '''object 10 "Listener"
  position 0 0 0
  rotation 1 0 0 0
  scale 1 1 1
  audio-listener
  listener.enabled true
  listener.follow-view true
end

''' + emitter)
    groups = next(s for s in (LAB / 'audio_lab.judasproj').read_text().splitlines()
                  if s.startswith('audio-groups '))
    project = root / 'proof.judasproj'
    project.write_text(f'''JudasProject 1
name "Sound assignment"
{groups}
startup-scene "Scenes/start.judas"
assets-dir "Assets"
scenes-dir "Scenes"
saves-dir "Saves"
''')
    return project


def main(build, out):
    out.mkdir()
    root = out / 'fixture'
    project = prepare(root)
    env = dict(os.environ, SDL_VIDEODRIVER='x11', SDL_AUDIODRIVER='dummy',
               XDG_DATA_HOME=str(out/'data'), XDG_CONFIG_HOME=str(out/'config'),
               XDG_CACHE_HOME=str(out/'cache'), XDG_STATE_HOME=str(out/'state'))
    for key in list(env):
        if key.startswith('JUDAS_'):
            del env[key]

    def run(name, args, **extra):
        with (out / (name + '.log')).open('w') as log:
            subprocess.run(args, env=dict(env, **extra), cwd=out, stdout=log, stderr=log,
                           check=True, timeout=180)
        return (out / (name + '.log')).read_text()

    bad = root / 'Assets/audio/corrupt.wav'
    meta = bad.with_suffix('.wav.judasmeta')
    bad.write_bytes(b'invalid audio')
    meta.write_text('JudasAssetMeta 1\nid "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa"\ntype audio\nsource ""\n')
    for mode, source in [('audio', 'tools/editor-plugin/Audio.c'),
                         ('audio-reject', 'tests/editor-plugin/RejectAudio.c')]:
        plugin = out / (mode + '.so')
        kit = build/'share/judas/editor-plugin/v1'
        include = ROOT/'src/editor'
        if (build/'SDK_MANIFEST.json').is_file():
            include = kit/'include'
            if mode == 'audio':
                source = kit/'examples/Audio.c'
        subprocess.run(['cc', '-std=c11', '-shared', '-fPIC', '-I', include,
                        ROOT/source, '-o', plugin], check=True)
        for api in ('opengl', 'vulkan'):
            name = api + '-' + mode
            log = run(name, [build/'judas_editor', project], JUDAS_GRAPHICS=api,
                      JUDAS_EDITOR_PLUGIN=str(plugin), JUDAS_EDITOR_AUTOTEST=str(out/name),
                      JUDAS_EDITOR_AUTOTEST_PLAY_CYCLES='1', JUDAS_EDITOR_AUTOTEST_PLUGIN=mode)
            assert ': FAIL' not in log, log[-900:]
            if mode == 'audio':
                assert 'preview is read only: PASS' in log and 'reopen without plugin: PASS' in log
            else:
                for key in ('invalid asset', 'unsupported object', 'corrupt audio', 'stale token'):
                    assert 'control: ' + key in log, key
                assert 'invalid clip requests leave emitter and history unchanged: PASS' in log
            print(name, 'passed', flush=True)
        plugin.unlink()
    bad.unlink()
    meta.unlink()
    authored = (out/'opengl-audio.saved.judas').read_bytes()
    assert authored == (out/'vulkan-audio.saved.judas').read_bytes()
    assert b'audio.asset "60606060606060606060606060606004"' in authored
    (root/'Scenes/start.judas').write_bytes(authored)
    run('export', [build/'judas_export', '--native', project, out/'cooked'])
    package = out/'relocated'
    (out/'cooked').rename(package)
    assert b'judas_editor_plugin' not in (package/'judas').read_bytes()
    for api in ('opengl', 'vulkan'):
        script = out / (api + '.txt')
        script.write_text(f'FRAMES 32\nFRAME_SECONDS 0.016666667\nENTITY 21\nSCREENSHOT 28 {out}/{api}.png\n')
        log = run(api, [package/'judas'], JUDAS_TEST_SCRIPT=str(script), JUDAS_GRAPHICS=api)
        assert (out/(api + '.png')).is_file() and '\n31,' in log, log[-600:]
        print(api, 'relocated playback passed')


if __name__ == '__main__':
    main(*[Path(arg).resolve() for arg in sys.argv[1:]])
