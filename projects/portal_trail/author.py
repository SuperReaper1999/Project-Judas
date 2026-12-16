"""Make a local, editable Rift Patrol project from an existing WMP survey."""
import argparse
import hashlib
import json
import math
from pathlib import Path
import shutil
import subprocess
import tempfile

import cairo
import numpy as np

from bake_tile import bake, check, rgb

HERE = Path(__file__).resolve().parent
SEEDS = [("canopy", "Canopy Walk", .259, .230),
         ("loop", "East Loop", .682, .493),
         ("grove", "South Grove", .196, .765)]
DARK = "091523"
MINT = "71F3C6"
GOLD = "FFBE66"
WHITE = "F0F7FF"
MUTED = "A6BBD1"
PINK = "FF84BA"


def uid(name):
    return hashlib.sha256(("Rift Patrol / " + name).encode()).hexdigest()[:32]


def symbol(kind, file):
    # The same vector reticle forms the map target and the game badge.
    size = 256
    surface = cairo.ImageSurface(cairo.FORMAT_ARGB32, size, size)
    ctx = cairo.Context(surface)
    ctx.translate(128, 128)
    ctx.scale(2, 2)

    def circle(r, color, alpha=1, outline=0):
        ctx.set_source_rgba(*rgb(color), alpha)
        ctx.arc(0, 0, r, 0, math.tau)
        if outline:
            ctx.set_line_width(outline)
            ctx.stroke()
        else:
            ctx.fill()

    ctx.set_line_cap(cairo.LINE_CAP_ROUND)
    if kind == "drone":
        circle(59, "70CEFF", .19)
        circle(33, DARK)
        circle(27, WHITE)
        circle(17, "34A4FF")
    elif kind == "uncertainty":
        circle(62, PINK, .16)
        circle(62, PINK, .82, 2)
    elif kind == "phone":
        circle(38, DARK)
        circle(31, WHITE)
        circle(24, "EB247C")
        circle(8, WHITE)
    elif kind == "reticle":
        # The centre leaves the number or green check legible on arrival.
        circle(53, DARK, 1, 19)
        circle(53, WHITE, 1, 15)
        circle(53, "EB247C", 1, 10)
    else:
        color = MINT if kind == "closed" else WHITE if kind == "selected" else GOLD
        if kind == "badge":
            ctx.set_source_rgb(*rgb(DARK))
            ctx.paint()
        circle(61, color, .11)
        circle(48, DARK, .94)
        circle(42, color, 1, 3)
        if kind == "selected":
            circle(35, "147777")
        if kind in ("badge", "closed"):
            ctx.set_source_rgb(*rgb(color))
            ctx.set_line_width(7)
            ctx.move_to(-17, 0)
            ctx.line_to(-4, 13)
            ctx.line_to(19, -12)
            ctx.stroke()
        for _ in range(4):
            ctx.rotate(math.pi/2)
            ctx.set_source_rgb(*rgb(color))
            ctx.set_line_width(4)
            ctx.move_to(0, 49)
            ctx.line_to(0, 56)
            ctx.stroke()
    surface.write_to_png(str(file))


def document(sites, textures):
    nodes = [dict(id="root", kind="canvas", background=rgb(DARK)+[1])]

    def element(parent, name, kind, x, y, w, h, bg=None, **props):
        item = dict(parent=parent, id=name, kind=kind, offset=[x, y], size=[w, h], fit=False, **props)
        if bg:
            item["background"] = rgb(bg) + [1]
        nodes.append(item)

    def label(parent, name, x, y, w, h, text, size, color=WHITE, align=0):
        element(parent, name, "text", x, y, w, h, text=text, fontSize=size,
                textAlign=[align, .5], color=rgb(color)+[1])

    def button(name, x, y, w, text, fill, ink):
        element("controls", name, "button", x, y, w, 86, fill, text=text,
                fontSize=30, textAlign=[.5, .5], color=rgb(ink)+[1])

    element("root", "heading", "panel", 34, 31, 652, 115)
    label("heading", "kicker", 1, 0, 414, 31, "TOUCH   /   DRONE", 19, MINT)
    label("heading", "brand", -2, 28, 430, 75, "RIFT PATROL", 53)
    label("heading", "progress", 433, 0, 219, 31, "PORTALS SEALED", 18, MUTED, 1)
    label("heading", "total", 435, 30, 217, 66, "0 / 3", 46, MINT, 1)
    element("heading", "line", "panel", 0, 112, 652, 2, "284159")
    element("root", "map", "image", 34, 164, 652, 776, texture=textures["map"], clip=True)
    element("map", "northLabel", "panel", 16, 17, 106, 38, DARK)
    label("northLabel", "north", 2, 0, 102, 38, "NORTH", 17, WHITE, .5)
    element("map", "scale", "panel", 509, 703, 126, 55, DARK)
    label("scale", "scaleText", 0, 0, 126, 35, "100 m", 19, WHITE, .5)
    element("scale", "scaleLine", "panel", 16, 38, 94, 3, MINT)
    element("map", "uncertainty", "image", 0, 0, 1, 1, texture=textures["uncertainty"], visible=False)
    for i, site in enumerate(sites):
        name = site["id"]
        element("map", name, "button", 0, 0, 108, 108)
        element(name, name + "Icon", "image", 0, 0, 108, 108, texture=textures["open"])
        label(name, name + "Num", 0, 0, 108, 108, str(i+1), 30, WHITE, .5)
    element("map", "drone", "image", 0, 0, 62, 62, texture=textures["drone"])
    element("drone", "parked", "panel", -14, 53, 91, 32, DARK, visible=False)
    label("parked", "droneLabel", 0, 0, 91, 32, "DRONE", 17, "70CEFF", .5)
    element("map", "phone", "image", 0, 0, 56, 56, texture=textures["phone"], visible=False)
    element("phone", "pin", "panel", 61, -28, 74, 36, PINK)
    label("pin", "you", 0, 0, 74, 36, "YOU", 20, DARK, .5)
    element("root", "controls", "panel", 34, 971, 652, 410)
    label("controls", "title", 0, 0, 652, 52, "Choose a portal", 38)
    label("controls", "help", 1, 56, 652, 39, "Tap a numbered ring to send your drone.", 24, MUTED)
    button("seal", 0, 114, 652, "Seal portal", MINT, DARK)
    button("locate", 0, 214, 318, "Use GPS", "203750", WHITE)
    button("save", 334, 214, 318, "Save", "203750", WHITE)
    label("controls", "location", 0, 310, 500, 46, "Touch ready. GPS is optional.", 21, MUTED)
    label("controls", "badge", 490, 310, 162, 46, "New patrol", 20, MINT, 1)
    element("controls", "footLine", "panel", 0, 363, 652, 1, "284159")
    label("controls", "source", 0, 370, 652, 35, "Offline   /   © OpenStreetMap contributors   •   Overture   •   EA   •   OS   •   Microsoft",
          15, "849DB6", .5)
    return dict(kind="ui", reference=[720, 1400], elements=nodes)


def author(wmp, output, tool, touch_only):
    check(not output.exists() and not output.is_relative_to(wmp), "choose a fresh output outside WMP")
    output.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=output.parent) as tmp:
        game = Path(tmp) / "Patrol"
        assets = game / "Assets"
        assets.mkdir(parents=True)
        (game / "Scenes").mkdir()
        (game / "Saves").mkdir()
        geo, paths, receipt = bake(wmp, assets / "map.png")
        sites = []
        for name, title, u, v in SEEDS:
            target = [geo["min"]["x"] + u * (geo["max"]["x"] - geo["min"]["x"]),
                      -(geo["min"]["z"] + v * (geo["max"]["z"] - geo["min"]["z"]))]
            distances = np.linalg.norm(paths - target, axis=1)
            check(distances.min() < 5, "different WMP survey geometry near " + name)
            x, north = paths[distances.argmin()]
            sites.append(dict(id=name, name=title, x=float(x), z=-float(north)))
        textures = {"map": uid("map.png")}
        for kind in ["open", "selected", "closed", "drone", "phone", "reticle", "uncertainty", "badge"]:
            file = kind + ".png"
            symbol(kind, assets / file)
            textures[kind] = uid(file)
        for file in ["patrol.js", "survey.js"]:
            shutil.copyfile(HERE / file, assets / file)
        (assets / "tile.js").write_text("".join(f"export const {key} = {json.dumps(data)};\n"
                                                for key, data in [("geo", geo), ("sites", sites), ("textures", textures)]))
        ui = Path(tmp) / "ui.json"
        ui.write_text(json.dumps(document(sites, textures)))
        subprocess.run([tool, "--structured", ui, assets / "survey.judasui"], check=True)
        for file in sorted(assets.iterdir()):
            kind = {".judasui": "ui", ".png": "texture", ".js": "script"}[file.suffix]
            file.with_name(file.name + ".judasmeta").write_text(
                f'JudasAssetMeta 1\nid "{uid(file.name)}"\ntype {kind}\nsource "Assets/{file.name}"\n')
        receipt.update(sites=sites, source="Offline WMP survey. See MAP_SOURCES.md.")
        (game / "survey.json").write_text(json.dumps(receipt, indent=2) + "\n")
        shutil.copyfile(HERE / "MAP_SOURCES.md", game / "MAP_SOURCES.md")
        preload = " ".join('\\"' + code + '\\"' for code in textures.values())
        identity = hashlib.sha256(b"Rift Patrol / tile_0_0 / progress").hexdigest()
        permission = "" if touch_only else "preciseLocation"
        (game / "Rift_Patrol.judasproj").write_text(f'''JudasProject 1
name "Rift Patrol"
startup-scene "Scenes/Survey.judas"
assets-dir "Assets"
scenes-dir "Scenes"
saves-dir "Saves"
icon-asset "{textures['badge']}"
startup-ui-assets "{preload}"
basic-water "false"
water-swimming "false"
save-identity "{identity}"
save-mode "progress"
progress-version "1"
android-permissions "{permission}"
''')
        (game / "Scenes/Survey.judas").write_text(f'''JudasScene 3
settings
  name "Rift Patrol"
  world-origin 0 0 0
  sun-direction 0.35 0.85 0.4
  sun-color 0 0 0
  ambient 0 0 0
  background-color 0.035294 0.082353 0.137255
  fidelity-policy none
  next-id 2
end
object 1 "Patrol terminal"
  ui.asset "{uid('survey.judasui')}"
  ui.name "patrol"
  ui.enabled true
  scripts 1
  script.0.id 1
  script.0.asset "{uid('patrol.js')}"
  script.0.enabled true
  script.0.properties "{{}}"
  position 0 0 0
  rotation 1 0 0 0
  scale 1 1 1
end
''')
        game.rename(output)
    print("Created", output / "Rift_Patrol.judasproj")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--wmp", type=Path, required=True)
    parser.add_argument("--out", type=Path, required=True)
    parser.add_argument("--scene-author", type=Path, required=True)
    parser.add_argument("--touch-only", action="store_true")
    args = parser.parse_args()
    author(args.wmp.resolve(), args.out.resolve(), args.scene_author.resolve(), args.touch_only)
