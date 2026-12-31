"""Create a blank scene with WASD, reset and a blank text asset. No game logic."""
import json
from pathlib import Path
import shutil
import subprocess
import sys


def create(sdk, root):
    assets = root/'Assets'
    scene = root/'Scenes/main.judas'
    root.mkdir()
    assets.mkdir()
    scene.parent.mkdir()
    subprocess.run([sdk/'judas_scene_author', '--create', 'scene', scene], check=True)
    document = json.loads(scene.read_text())
    assert document['data']['objects'] == []
    # The empty starter faces the light towards the -Z side of the board,
    # shared by the initial editor view and the game camera.
    document['data']['settings']['sun-direction'] = [-.4, .7, -.35]
    scene.write_text(json.dumps(document, indent=2) + '\n')
    for name in ('DejaVuSans.ttf', 'DejaVuSans.ttf.judasmeta', 'DejaVuSans-LICENSE.txt'):
        shutil.copyfile(sdk/'assets/fonts'/name, assets/name)
    shutil.copyfile(Path(__file__).with_name('status.judasui'), assets/'status.judasui')
    (assets/'status.judasui.judasmeta').write_text('JudasAssetMeta 1\nid "c44021ca841840b2a61973cb8d5d2748"\ntype ui\nsource ""\n')
    controls = ('1 3 "move_x" 1 2 "key:A" -1 0 "key:D" 1 0 '
                '"move_y" 1 2 "key:S" -1 0 "key:W" 1 0 "reset" 0 1 "key:R" 1 0')
    project = root/'Beacon.judasproj'
    project.write_text('JudasProject 1\nname "Beacon Starter"\nstartup-scene "Scenes/main.judas"\n'
                       'assets-dir "Assets"\nscenes-dir "Scenes"\nsaves-dir "Saves"\n'
                       'save-mode "off"\nexport-asset-policy "closure"\ninput-map '+json.dumps(controls)+'\n')
    return project


if __name__ == '__main__':
    print(create(*(Path(p).resolve() for p in sys.argv[1:])))
