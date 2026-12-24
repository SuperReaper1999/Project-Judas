"""Opt-in via workspace_storage.py run -- python3 -B tests/desktop_export_confirmation.py BUILD NEW_OUTPUT opengl|vulkan."""
import os
from pathlib import Path
import shutil
import subprocess
import sys


def main(build, out, api):
    out.mkdir()
    project = out / 'game'
    shutil.copytree(Path(__file__).resolve().parents[1] / 'projects/browser_player_lab', project)
    # A genuine restore diagnostic precedes the successful exporter summary.
    script = project / 'Assets/player.js'
    script.write_text(script.read_text().replace('super.restore();', '').replace(' fixedUpdate(dt){', '''
 start(){super.start();this.transientStep={enabled:true};}
 fixedUpdate(dt){if(!this.transientStep.enabled)return;'''))
    scene = project / 'Scenes/main.judas'
    descriptor = project / 'Browser_Player_Lab.judasproj'
    before = (scene.read_bytes(), descriptor.read_bytes())
    env = {k: v for k, v in os.environ.items() if not k.startswith('JUDAS_')}
    env.update(SDL_AUDIODRIVER='dummy', JUDAS_GRAPHICS=api,
               XDG_CONFIG_HOME=str(out/'config'), XDG_CACHE_HOME=str(out/'cache'),
               XDG_DATA_HOME=str(out/'data'), JUDAS_EDITOR_AUTOTEST_POLISH='1',
               JUDAS_EDITOR_AUTOTEST_EXPORT_SAVED='1', JUDAS_EDITOR_AUTOTEST_SELECT='2')
    for case in ('saved', 'blocked', 'timeout'):
        destination = out / case
        if case == 'blocked':
            destination.write_text('keep')
        flags = {'JUDAS_EDITOR_AUTOTEST_EXPORT_NO_CHOICE': '1'} if case == 'timeout' else {}
        log = out / (case + '.log')
        with log.open('w') as stream:
            result = subprocess.run([build/'judas_editor', descriptor], timeout=180,
                                    env=dict(env, JUDAS_EDITOR_AUTOTEST=str(out/(case+'-view')),
                                             JUDAS_EDITOR_AUTOTEST_EXPORT=str(destination), **flags),
                                    stdout=stream, stderr=subprocess.STDOUT)
        text = log.read_text()
        assert before == (scene.read_bytes(), descriptor.read_bytes()), log
        if case == 'saved':
            assert result.returncode == 0 and ': FAIL' not in text, log
            report = text.split('[editor export choice] ')[1]
            assert 'warning [restore]' in report.split('\nExported ')[0] and '\nExported ' in report, log
            for check in ('explicit export choice produces the requested package: PASS',
                          'exported scene and project match the explicit saved-content choice: PASS',
                          'cancelled desktop close preserves authored state and editor session: PASS',
                          'authored scene after play/stop is IDENTICAL'):
                assert text.count(check) == 1, log
            assert (destination/'judas').is_file(), log
        else:
            assert result.returncode == 1 and 'play frame:' not in text, log
            if case == 'blocked':
                assert 'explicit export choice produces the requested package: FAIL' in text, log
                assert destination.read_text() == 'keep', log
            else:
                assert 'export confirmation timed out: FAIL' in text and not destination.exists(), log
        print(api, case, 'PASS', flush=True)


if __name__ == '__main__':
    main(Path(sys.argv[1]).resolve(), Path(sys.argv[2]).resolve(), sys.argv[3])
