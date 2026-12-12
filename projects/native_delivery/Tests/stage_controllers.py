"""Exercise four original controller assets on Workshop geometry in an isolated export."""
from pathlib import Path
import re
import secrets
import shutil
import sys

projects = Path(__file__).resolve().parents[2]
controllers = {
    "main": "sprite_animation_workshop/Assets/player-motion.js",
    "rotated": "2d_traversal_workshop/Assets/platform-player.js",
    "topdown": "tilemap_workshop/Assets/game.js",
    "moving": "beacon_grove/Assets/motion.js",
}


def stage(game):
    base = projects / "sprite_animation_workshop"
    game.mkdir()
    assets = game / "Assets"
    shutil.copytree(base / "Assets", assets, ignore=shutil.ignore_patterns("*.js", "*.js.judasmeta"))
    scenes = game / "Scenes"
    scenes.mkdir()
    settings = next(base.glob("*.judasproj")).read_text()
    (game / "Delivery.judasproj").write_text(re.sub('save-identity ".*"', f'save-identity "{secrets.token_hex(32)}"', settings))

    def register(name, source, key):
        (assets / name).write_bytes(source)
        (assets / (name + ".judasmeta")).write_text(
            f'JudasAssetMeta 1\nid "{key}"\ntype script\nsource "Assets/{name}"\n')

    register("platform.js", (base / "Assets/platform.js").read_bytes(), "0a237a2934fa3be2e6959e53e529f15b")
    register("selector.js", b"""import {input,scenes} from 'judas';
export default class {
    constructor(){ this.state = {tick:0}; }
    uiUpdate() {
        if(input.pressed('rotated')) scenes.load('Scenes/rotated.judas');
        if(input.pressed('topdown')) scenes.load('Scenes/topdown.judas');
        if(input.pressed('platformer')) scenes.load('Scenes/moving.judas');
    }
}
""", "b8e68895e093a44ee375775dd5761b26")
    for name, path in controllers.items():
        key = secrets.token_hex(16)
        register(name+".js", (projects/path).read_bytes(), key)
        template = "main" if name == "moving" else name
        scene = (base/"Scenes"/(template+".judas")).read_text()
        assert scene.count("1b862c5b6897726904d9213811c80552") == 1
        scene = scene.replace("1b862c5b6897726904d9213811c80552", key)
        if name == "moving":
            scene = scene.replace("  position 0 2 0\n", "  position 11 2 0\n", 1)
        (scenes/(name+".judas")).write_text(scene)


if __name__ == "__main__":
    stage(Path(sys.argv[1]))
