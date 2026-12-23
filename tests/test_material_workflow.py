"""Live Linux GL/Vulkan regression for #38. Run with a fresh output directory and DISPLAY."""
import base64
import json
import os
from pathlib import Path
import struct
import subprocess
import sys

from PIL import Image, ImageDraw


def generate(root, skin):
    data = bytearray()
    views, accessors, meshes, nodes = [], [], [], []

    def attribute(rows, integer=False):
        width = len(rows[0])
        start = len(data)
        for row in rows:
            data.extend(struct.pack("<" + ("B" if integer else "f") * width, *row))
        views.append(dict(buffer=0, byteOffset=start, byteLength=len(data) - start))
        accessors.append(dict(bufferView=len(views) - 1, count=len(rows),
                              componentType=5121 if integer else 5126,
                              type=["", "SCALAR", "VEC2", "VEC3", "VEC4"][width],
                              min=list(map(min, zip(*rows))), max=list(map(max, zip(*rows)))))
        return len(accessors) - 1

    model = dict(asset={"version": "2.0"}, nodes=nodes, meshes=meshes, bufferViews=views,
                 accessors=accessors, scene=0)
    if skin:
        model["extensionsUsed"] = ["KHR_materials_unlit"]
        model["materials"] = [
            dict(name=key, extensions={"KHR_materials_unlit": {}},
                 pbrMetallicRoughness={"baseColorFactor": rgba})
            for key, rgba in [("B", [0, 0, 1, 1]), ("A", [1, 0, 0, 1])]]
        nodes.append(dict(name="Joint"))
        model["skins"] = [dict(joints=[0])]
        times = attribute([(0,), (.15,), (60,)])
        poses = attribute([(0, 0, 0), (0, .6, 0), (0, .6, 0)])
        model["animations"] = [dict(name="Lift", samplers=[dict(input=times, output=poses)],
                                    channels=[dict(sampler=0, target=dict(node=0, path="translation"))])]
    else:
        labels = Image.new("RGB", (128, 128), "blue")
        draw = ImageDraw.Draw(labels)
        draw.rectangle((0, 0, 127, 63), fill="red")
        draw.text((54, 20), "TOP", fill="white")
        draw.text((45, 90), "BOTTOM", fill="white")
        labels.save(root / "labels.png")
        ao = Image.new("RGB", labels.size, "white")
        for rect in [(0, 0, 63, 63), (64, 64, 127, 127)]:
            ImageDraw.Draw(ao).rectangle(rect, fill=(48, 48, 48))
        ao.save(root / "ao.png")
        model["images"] = [dict(uri="labels.png"), dict(uri="ao.png")]
        model["textures"] = [dict(source=i) for i in range(2)]
        model["materials"] = [dict(name="Board", occlusionTexture=dict(index=1),
                                   pbrMetallicRoughness=dict(metallicFactor=0, baseColorTexture=dict(index=0)))]
        if os.getenv("JUDAS_RELIEF_TEST"):
            import numpy as np
            y, x = np.indices((256, 256))
            relief = (127 + 127*np.cos(x*np.pi/32)*np.cos(y*np.pi/32)).astype("uint8")
            # Flat calibration patches at +/- .55 on a .98 half-width board.
            # Compare UV and AO there without conflating different relief normals.
            for u in (56, 200):
                for v in (56, 200):
                    relief[v-36:v+36, u-36:u+36] = 127
            Image.fromarray(relief).save(root / "height.png")
            model["images"].append(dict(uri="height.png"))
            model["textures"].append(dict(source=2))
            model["materials"][0]["extras"] = dict(judasHeight=dict(texture=2, mode="displacement", scale=.18))
    corners = [(-1, -1), (1, -1), (1, 1), (-1, -1), (1, 1), (-1, 1)]
    for i, center in enumerate([-.72, 0, .72] if skin else [0]):
        size = .31 if skin else .98
        attrs = dict(POSITION=attribute([(center + x * size, y * size, 0) for x, y in corners]),
                     NORMAL=attribute([(0, 0, 1)] * 6),
                     TEXCOORD_0=attribute([((x + 1) / 2, (1 - y) / 2) for x, y in corners]))
        node = dict(name=f"Piece{i}", mesh=i)
        if skin:
            node["skin"] = 0
            attrs["JOINTS_0"] = attribute([(0, 0, 0, 0)] * 6, True)
            attrs["WEIGHTS_0"] = attribute([(1, 0, 0, 0)] * 6)
        nodes.append(node)
        meshes.append(dict(primitives=[dict(attributes=attrs, material=i % 2)]))
    model["scenes"] = [dict(nodes=list(range(len(nodes))))]
    uri = "data:application/octet-stream;base64," + base64.b64encode(data).decode()
    model["buffers"] = [dict(uri=uri, byteLength=len(data))]
    (root / ("skin.gltf" if skin else "board.gltf")).write_text(json.dumps(model))


def verify(path):
    """Locate two yellow right-hand parts and use their spacing to recover the Game viewport."""
    import numpy as np

    pixels = np.array(Image.open(path).convert("RGB"))
    r, g, b = pixels.transpose(2, 0, 1)
    yellow = (r > 150) & (g > 150) & (b < 50)
    # The editor chrome may contain small yellow icons. Require solid square interiors.
    def runs(mask):
        edges = np.flatnonzero(np.diff(np.r_[False, mask, False]))
        return [(a, b) for a, b in edges.reshape(-1, 2) if b - a >= 10]

    candidates = []
    for top, bottom in runs(yellow.sum(axis=1) >= 10):
        for left, right in runs(yellow[top:bottom].mean(axis=0) > .85):
            if abs((bottom - top) - (right - left)) <= 3:
                candidates.append(((left + right) / 2, (top + bottom) / 2, right - left))
    assert len(candidates) == 2, (path, "expected two part-only yellow squares", candidates)
    (x, y, w), (x2, y2, w2) = candidates
    unit = w / .62
    assert abs(x - x2) <= 1 and abs(w - w2) <= 1
    # A failed animation leaves a 2.05-unit gap. Lift must reduce it to 1.45.
    assert abs((y2 - y) / unit - 1.45) < .12, (path, "Lift displacement", candidates)
    unit = (y2 - y) / 1.45

    def sample(dx, dy):
        u, v = round(x + dx * unit), round(y + dy * unit)
        return np.median(pixels[v-2:v+3, u-2:u+3], axis=(0, 1))

    boards = []
    for i, sequence in enumerate(("BRB", "GRG", "GRY")):
        center = (i - 2) * 2.4 - .72
        for row in (0, 1.45):
            for j, color in enumerate(sequence):
                rgb = sample(center + (j - 1) * .72, row)
                expected = {"R": [1, 0, 0], "G": [0, 1, 0], "B": [0, 0, 1], "Y": [1, 1, 0]}[color]
                assert np.array_equal(rgb > 150, expected), (path, i, row, j, color, rgb)
        boards.append(np.array([[sample(center + dx, -2.2 + dy) for dx in (-.55, .55)]
                                for dy in (-.55, .55)]))
    imported, derived, custom = boards
    assert np.max(abs(imported - derived)) < 8 and np.max(abs(imported - custom[::-1])) < 8, (path, boards)
    assert imported[0, :, 0].min() > 65 and imported[0, :, 2].max() < 30, (path, imported)
    assert imported[1, :, 2].min() > 65 and imported[1, :, 0].max() < 30, (path, imported)
    assert imported[0, 1, 0] - imported[0, 0, 0] > 35, (path, "upper AO", imported)
    assert imported[1, 0, 2] - imported[1, 1, 2] > 35, (path, "lower AO", imported)
    print("PASS", path, "UV and AO, B/A/B rest and Lift", candidates, imported.tolist())


def capture(build, root, run):
    run.mkdir()
    project, = root.glob("*.judasproj")
    prefix = run / "editor"
    env = dict(os.environ, JUDAS_GRAPHICS=os.getenv("JUDAS_GRAPHICS","opengl"), SDL_AUDIODRIVER="dummy",
               XDG_DATA_HOME=str(run / "data"), XDG_CONFIG_HOME=str(run / "config"),
               XDG_STATE_HOME=str(run / "state"))
    script = run / "frames.txt"
    script.write_text(f"FRAMES 32\nFRAME_SECONDS 0.033333333\nSCREENSHOT 30 {run}/runtime.png\n")
    with (run / "runtime.log").open("w") as log:
        subprocess.run([build / "judas", project], cwd=root, stdout=log, stderr=subprocess.STDOUT,
                       env=dict(env, JUDAS_TEST_SCRIPT=str(script)), timeout=120, check=True)
    for marker in ["0.capture", "0.resident", "0.play", "1.quit"]:
        Path(f"{prefix}.{marker}").touch()
    with (run / "editor.log").open("w") as log:
        subprocess.run([build / "judas_editor", project], cwd=root, stdout=log, stderr=subprocess.STDOUT,
                       env=dict(env, JUDAS_EDITOR_AUTOTEST=str(prefix), JUDAS_EDITOR_AUTOTEST_PLAY_CYCLES="1"),
                       timeout=180, check=True)
    output = (run / "editor.log").read_text()
    assert "cycle 0 started" in output and "finished 0" in output and "failed=0" in output
    if os.getenv("JUDAS_RELIEF_TEST"):
        for log in ("runtime.log", "editor.log"):
            assert "Relief GPU patches 2 -> 960 triangles" in (run / log).read_text(), log
    for name in ("runtime.png", "editor.0.png"):
        verify(run / name)


def relocated(build, root):
    """Opt-in standalone gate after reimport. Hide all authored inputs during playback."""
    run = root.parent / (root.name + "-standalone")
    run.mkdir()
    game = run / "relocated"
    project, = root.glob("*.judasproj")
    env = dict(os.environ, SDL_AUDIODRIVER="dummy", XDG_DATA_HOME=str(run / "data"),
               XDG_CONFIG_HOME=str(run / "config"), XDG_STATE_HOME=str(run / "state"))
    with (run / "export.log").open("w") as log:
        subprocess.run([build / "judas_export", "--native", project, run / "output"],
                       stdout=log, stderr=subprocess.STDOUT, env=env, timeout=240, check=True)
    (run / "output").rename(game)
    env.pop("JUDAS_ENGINE_ROOT", None)
    hidden = run / "source-hidden"
    root.rename(hidden)
    try:
        for api in ("opengl", "vulkan"):
            image = run / (api + ".png")
            script = run / (api + ".txt")
            script.write_text(f"FRAMES 32\nFRAME_SECONDS 0.033333333\nSCREENSHOT 30 {image}\n")
            with (run / (api + ".log")).open("w") as log:
                subprocess.run([game / "judas"], cwd=game, stdout=log, stderr=subprocess.STDOUT,
                               env=dict(env, JUDAS_GRAPHICS=api, JUDAS_TEST_SCRIPT=str(script)),
                               timeout=120, check=True)
            verify(image)
    finally:
        hidden.rename(root)


def main(build, root):
    root.mkdir(parents=True)
    generate(root, False)
    generate(root, True)
    subprocess.run([build / "judas_material_workflow_fixture", root], check=True)
    capture(build, root, root / "first")
    for recipe in sorted((root / "Imports").glob("*.judasimport")):
        source = root / json.loads(recipe.read_text())["source"]
        model = json.loads(source.read_text())
        if recipe.stem == "skin":
            model["materials"].reverse()
            for mesh in model["meshes"]:
                mesh["primitives"][0]["material"] ^= 1
        model["asset"]["generator"] = "changed source"
        source.write_text(json.dumps(model))
        result = subprocess.check_output([build / "judas_model_import_cli", "--recipe", recipe])
        assert not json.loads(result)["unchanged"]
    capture(build, root, root / "reopened")
    if os.getenv("JUDAS_TEST_MATERIAL_EXPORT"):
        relocated(build, root)


if __name__ == "__main__":
    main(*(Path(arg).resolve() for arg in sys.argv[1:]))
