"""Opt-in. Run through workspace_storage.py run -- python3 -B tests/desktop_editor_commands.py BUILD NEW_OUTPUT."""
from pathlib import Path
import os
import shutil
import subprocess
import sys


def check(build, out, api, size, route):
    directory = out / (api + '-' + size + '-' + route)
    directory.mkdir(parents=True)
    fixtures = Path(__file__).resolve().parents[1]
    project = directory / 'workshop'
    terrain = route in ('landscape-brush', 'shift-flatten', 'water-history', 'neighbour', 'world-inspector')
    shutil.copytree(fixtures / 'projects' / ('terrain_v2_workshop' if terrain else 'browser_player_lab'), project)
    path = project / ('terrain_v2_workshop.judasproj' if terrain else 'Browser_Player_Lab.judasproj')
    scene = project / 'Scenes' / ('highlands.judas' if terrain else 'main.judas')
    if route == 'material':
        material = fixtures / 'projects/renderer_v2_lab/Assets/materials/finish_03.judasmat'
        for source in (material, Path(str(material) + '.judasmeta')):
            shutil.copy2(source, project / 'Assets' / source.name)
    if route == 'gravity':
        scene.write_text(scene.read_text().replace('  motor.enabled true',
            '  gravity-selection.mode "uniform"\n  gravity-selection.source 0\n'
            '  gravity-selection.acceleration 1 2 3\n  motor.enabled true'))
    before = path.read_bytes(), scene.read_bytes()
    env = {k: v for k, v in os.environ.items() if not k.startswith('JUDAS_')}
    env.update(JUDAS_GRAPHICS=api, SDL_AUDIODRIVER='dummy',
               JUDAS_EDITOR_AUTOTEST=str(directory / 'commands'), JUDAS_EDITOR_AUTOTEST_COMMANDS=route,
               XDG_CONFIG_HOME=str(directory / 'config'), XDG_DATA_HOME=str(directory / 'data'),
               XDG_STATE_HOME=str(directory / 'state'), XDG_CACHE_HOME=str(directory / 'cache'))
    if size == '1920x1080':
        env['JUDAS_EDITOR_AUTOTEST_1080'] = '1'
    if route.startswith('layouts'):
        env['JUDAS_EDITOR_AUTOTEST_COMMANDS'] = 'layouts'
        if route == 'layouts-large':
            env['JUDAS_EDITOR_AUTOTEST_LARGE'] = '1'
    log = directory / 'editor.log'
    with log.open('w') as handle:
        subprocess.run([build / 'judas_editor', path], env=env, stdout=handle, stderr=subprocess.STDOUT,
                       timeout=90, check=True)
    text = log.read_text()
    assert '[drawable] ' + size in text, log
    assert ('renderer=Vulkan' in text) == (api == 'vulkan'), log
    if route.startswith('layouts'):
        assert 'layout switch preserved undo: PASS' in text and 'FAIL' not in text, log
        env['JUDAS_EDITOR_AUTOTEST_COMMANDS'] = 'restart'
        log = directory / 'restart.log'
        with log.open('w') as handle:
            subprocess.run([build / 'judas_editor', path], env=env, stdout=handle, stderr=subprocess.STDOUT,
                           timeout=90, check=True)
        text = log.read_text()
        assert 'without authoring changes: PASS' in text and 'FAIL' not in text, log
        assert before == (path.read_bytes(), scene.read_bytes()), log
        print(directory.name, 'PASS', flush=True)
        return
    if route == 'gravity':
        for result in ('gravity palette creates uniform box','world down preset','zero preset',
                       'undo one gravity override','gravity redo and save'):
            assert result+': PASS' in text and 'FAIL' not in text, log
        assert b'gravity-selection.acceleration 0 0 0' in scene.read_bytes()
        print(directory.name,'PASS',flush=True)
        return
    if route == 'material':
        for check in ('choosing a material starts read only', 'assign directly on box',
                      'one undo restores empty bindings', 'material redo and save'):
            assert check + ': PASS' in text and 'FAIL' not in text, log
        assert text.count('box has no phantom material slot: PASS') == 2, log
        assert b'645922cf48b76adb741eeb1d889d5885' in scene.read_bytes()
        assert (project / 'Assets' / material.name).read_bytes() == material.read_bytes()
        print(directory.name, 'PASS', flush=True)
        return
    if route == 'find-settings':
        for check in ('search cannot attach a collider', 'explicit add attaches one body',
                      'search opens the existing body', 'undo returns to light', 'search and focus added no history'):
            assert check + ': PASS' in text and 'FAIL' not in text, log
        assert before == (path.read_bytes(), scene.read_bytes())
        print(directory.name, 'PASS', flush=True)
        return
    if route == 'player-settings':
        assert "finding jump speed preserves the player's values: PASS" in text, log
        assert 'Escape cancels only the field: PASS' in text and 'second Escape returns to all properties: PASS' in text, log
        assert 'player redo and save: PASS' in text and 'FAIL' not in text, log
        assert b'7.5' in scene.read_bytes() and scene.read_bytes() != before[1], log
        print(directory.name, 'PASS', flush=True)
        return
    if route == 'hierarchy':
        for check in ('starter retains the existing single root', 'first real child selected',
                      'two children under the same character', 'folding a filtered branch keeps selection',
                      'pointer picked authored light in matching branch', "only the child's light switched off",
                      'child edit undoes independently', 'both children and edited light saved'):
            assert check + ': PASS' in text and 'FAIL' not in text, log
        import re
        objects = {name: (key, block) for key, name, block in
                   re.findall(r'^object (\d+) "([^"]+)"(.*?)^end$', scene.read_text(), re.S | re.M)}
        root = objects['Third-person player'][0]
        for part in ('Spot light', 'Render camera'):
            assert f'  parent {root}\n' in objects[part][1]
        assert '  light.enabled false' in objects['Spot light'][1]
        print(directory.name, 'PASS', flush=True)
        return
    if route == 'selection':
        for check in ('picked first step', 'three steps selected without edits', 'cancel offset without mutation',
                      'offset retained step spacing', 'single undo for selection', 'save offset selection'):
            assert check + ': PASS' in text and 'FAIL' not in text, log
        content = scene.read_text()
        for i, y in enumerate((.36, .58, .80)):
            block = content.split(f'object {5+i} "Jump steps"', 1)[1].split('\nend', 1)[0]
            x, height, z = map(float, block.split('  position ', 1)[1].splitlines()[0].split())
            assert (x, z) == (3 + i, -3) and abs(height-y) < 1e-5, (x, height, z)
        print(directory.name, 'PASS', flush=True)
        return
    if route == 'properties':
        for field in ('Enabled##light', 'Enabled', 'Loop', 'Render component visible'):
            assert field + ': PASS' in text, log
        for outcome in ('undo only selected property', 'redo selected property', 'undo creation returns to clean scene'):
            assert text.count(outcome + ': PASS') == 4, log
        assert 'FAIL' not in text and before == (path.read_bytes(), scene.read_bytes()), log
        print(directory.name, 'PASS', flush=True)
        return
    if route == 'neighbour':
        for outcome in ('neighbour selected at the shared edge without taking input',
                        'one undo removes the new tile', 'redo restores the second tile',
                        'occupied side refused without a new edit',
                        'rename the selected landscape from its title',
                        'one undo restores the full title only',
                        'paired road target without grading', 'paired river target without cutting'):
            assert outcome + ': PASS' in text and 'FAIL' not in text, log
        assert scene.read_text().count('terrain.asset ') == 2 and before[0] == path.read_bytes()
        assert len(list((project / 'Authoring').glob('*.judasterrain2'))) == 2
        # A third, outboard tile must neither block the chosen seam nor
        # become an implicit target. Share its immutable source deliberately.
        if size == '1920x1080':
            saved = scene.read_text()
            neighbour = saved[saved.index('object 100 "Landscape '):]
            start = '  position -48 0 0' if api == 'opengl' else '  position 0 0 -48'
            assert neighbour.count(start) == 1 and neighbour.count('terrain.asset ') == 1
            third = neighbour.replace('object 100 ', 'object 101 ').replace(start, start.replace('-48', '-96'))
            scene.write_text(saved.replace('next-id 101', 'next-id 102') + '\n' + third)
        env['JUDAS_EDITOR_AUTOTEST_COMMANDS'] = 'neighbour-reopen'
        log = directory / 'reopen.log'
        with log.open('w') as handle:
            subprocess.run([build / 'judas_editor', path], env=env, stdout=handle, stderr=subprocess.STDOUT,
                           timeout=90, check=True)
        text = log.read_text()
        for outcome in ('reopened both saved tiles', 'Play after reopening tiles', 'Stop retains both tiles',
                        'one placement previews a tee without grading', 'one undo removes both junction handles',
                        'paired tee applied with collider', 'crossroads replaces the tee', 'undo restores tee and Inspector',
                        'redo restores crossroads and Inspector', 'discard closes draft and keeps applied roads',
                        'two undos restore both original landscapes'):
            assert outcome + ': PASS' in text and 'FAIL' not in text, log
        print(directory.name, 'PASS', flush=True)
        return
    if route == 'world-inspector':
        assert 'bank warning before applying pond: PASS' in text and 'corrected pond clears edge warning: PASS' in text, log
        assert 'removed road keeps edited points: PASS' in text and 'road recovery changes only the draft: PASS' in text, log
        assert 'redo and save both: PASS' in text and 'FAIL' not in text, log
        assert scene.read_bytes() != before[1], log
        print(directory.name, 'PASS', flush=True)
        return
    if route == 'water-history':
        for check_name in ('close cancellation keeps the pond', 'discard waits for explicit Play', 'cancel retains pond', 'review keeps selection mode', 'Play offers draft review'):
            assert check_name + ': PASS' in text, log
        assert 'water redo guards Play: PASS' in text and 'FAIL' not in text, log
        assert before == (path.read_bytes(), scene.read_bytes()), log
        print(directory.name, 'PASS', flush=True)
        return
    if terrain:
        if route == 'shift-flatten':
            for check_name in ('Shift flattens uneven ground', 'next normal stroke raises actual samples',
                               'direct Flatten without Shift', 'three strokes three transactions',
                               'Shift right drag looks in place', 'free look releases without sculpting'):
                assert check_name + ': PASS' in text, log
        assert 'Before closing: PASS' in text and 'landscape discard must exit' not in text, log
        assert "stroke retains initial variant: PASS" in text, log
        assert 'terrain redo independent from scene history: PASS' in text, log
        assert 'Escape returns Scene picking: PASS' in text and 'FAIL' not in text, log
        assert before == (path.read_bytes(), scene.read_bytes()), log
        print(directory.name, 'PASS', flush=True)
        return
    if route == 'draft-history':
        assert 'close review restores the hidden Inspector without drawing: PASS' in text, log
        assert 'second cancel keeps scene and road: PASS' in text and text.count('Unsaved scene: PASS') == 2, log
        assert 'hidden draft guards save: PASS' in text and 'FAIL' not in text, log
        assert before == (path.read_bytes(), scene.read_bytes()), log
        print(directory.name, 'PASS', flush=True)
        return
    assert text.count('[commands]') == 5 and 'Undo scene: PASS' in text and 'FAIL' not in text, log
    assert 'requested_kind=third-person-player requested_parent=0' in text, log
    if route == 'palette':
        assert 'Edit menu opens palette and material tools without losing Redo: PASS' in text, log
    assert before == (path.read_bytes(), scene.read_bytes()), log
    assert (project / 'Assets/Scripts/Player.js').is_file(), log
    print(directory.name, 'PASS', flush=True)


if __name__ == '__main__':
    build, out = [Path(value).resolve() for value in sys.argv[1:]]
    out.mkdir()
    for api in ('opengl', 'vulkan'):
        for size in ('1280x720', '1920x1080'):
            for route in ('menu', 'palette', 'gravity', 'properties', 'selection', 'hierarchy', 'find-settings', 'material', 'player-settings', 'draft-history', 'landscape-brush', 'shift-flatten', 'water-history', 'neighbour', 'world-inspector', 'layouts', 'layouts-large'):
                check(build, out, api, size, route)
