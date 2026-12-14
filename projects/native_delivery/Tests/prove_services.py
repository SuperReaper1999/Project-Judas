"""Exercise engine services in temporary copies of real authored projects."""
from pathlib import Path
from tempfile import TemporaryDirectory
import json
import math
import os
import shutil
import socket
import subprocess
import sys
import time

from compiled_matrix import REPO, HERE, digest
from player_trace import require, run_trace, same

CASES = {
    "balance": ("lab.js", 10, 22, ""),
    "loopback": ("game.js", 1, 135, ""),
    "renderer_v2_lab": ("lab.js", 1, 26, "ACTION split 1 4 5\nACTION split 1 16 17\n"),
    "components": ("components.js", 2, 15, ""),
    "hair_fur_lab": ("showcase.js", 3, 32, ""),
    "pool": ("player.js", 64, 28, "AXIS move_y 1 7 22\n"),
    "basin": ("player.js", 64, 28, "AXIS move_y 1 7 22\n"),
    "payloads": ("contact.js", 4005, 12, ""),
    "connected_workshop": ("game.js", 100, 25, "AXIS move_x 1 4 14\n"),
    "streaming": ("player.js", 100, 28, """WAIT_SERVICES save 30000 0
WAIT_SERVICES stream 30000 1
WAIT_SERVICES stream 30000 10
WAIT_SERVICES stream 30000 16
"""),
    "rig": ("lab.js", 10, 33, ""),
    "ragdoll": ("ragdoll.js", 10, 65, ""),
    "motion": ("player.js", 13, 40, """ACTION move_forward 1 8 32
HAPTICS both 5
TILT 0.25 -0.5 1 1 6
TOUCH_DOWN 15 0.125 0.25 0.5 7
TOUCH_DOWN 33 0.875 0.75 1 8
TOUCH_MOVE 15 0.25 0.375 0.75 13
TOUCH_UP 33 0.875 0.75 15
TILT_CLEAR 16
TOUCH_UP 15 0.25 0.375 20
HAPTICS off 21
"""),
    "preferences": ("menu.js", None, None, ""),
    "physics_stress_lab": ("lab.js", 5127, 128, ""),
    "menu_workshop": ("menu.js", 11, 25, "ACTION ui_right 1 4 8\n"),
    "tilemap_workshop": ("workshop.js", 1, 118, """ACTION top_view 1 35 36
WAIT_SERVICES scene 30000 35
AXIS move_y 1 40 65
ACTION save_game 1 70 71
WAIT_SERVICES save 30000 70
ACTION side_view 1 94 95
WAIT_SERVICES scene 30000 94
"""),
    "vehicle_v2_workshop": ("workshop.js", 100, 200, """AXIS vehicle_throttle 1 18 104
AXIS vehicle_steer 0.2 45 82
ACTION vehicle_brake 1 105 127
ACTION select_2 1 137 138
AXIS vehicle_throttle 1 144 197
"""),
    "particle_v2_lab": ("lab.js", 100, 128, """ACTION burst 1 8 9
ACTION emission 1 66 67
ACTION emission 1 91 92
"""),
    "materials": ("materials.js", 2, 15, "SAVE_SLOT test-mat 11\nWAIT_SERVICES save 30000 11\n"),
    "ai_workshop": ("game.js", 301, 365, """ACTION autopilot 1 5 6
ACTION hurt_guard 1 32 33
ACTION raise_hunger 1 45 46
SAVE_SLOT test-brains 149
WAIT_SERVICES save 30000 149
"""),
    "native_delivery": ("contact.js", 4005, 260, ""),
    "audio_lab": ("lab.js", 10, 60, "ACTION doppler 1 6 7\nACTION door 1 10 11\n"),
    "animation_studio": ("lab.js", 10, 285, """ACTION forward 1 12 115
ACTION strike 1 130 131
ACTION interact 1 197 198
"""),
    "terrain_v2_workshop": ("explorer.js", 64, 54, "AXIS move_y 1 10 18\n"),
    "terrain_v2_planet_workshop": ("explorer.js", 64, 80, "ACTION origin_shift 1 29 30\n"),
}


def add_example(game, folder, name):
    shutil.copyfile(REPO / "docs/judasjs/examples" / (name+".js"), folder / "example.js")
    (folder / "example.js.judasmeta").write_text(
        'JudasAssetMeta 1\nid "49d57dfebd73838334750e7a452afc4f"\ntype script\n'
        f'source "{folder.relative_to(game)}/example.js"\n')


def add_balance_rig(game):
    """Two three-joint chains on the studio's existing animated performer."""
    scene = game / "Scenes/studio.judas"
    data = json.loads(scene.read_text())
    actor, = (o["fields"] for o in data["data"]["objects"] if o["id"] == 10)
    actor.update({"ragdoll.enabled":True, "ragdoll.play-on-start":False,
                  "ragdoll.self-collision":True, "ragdoll.bones":7})
    bones = [("Pivot","",[0,0,0],[.14,.1,.1])]
    chains = []
    for side in "AB":
        bones.extend([("Thigh"+side,"Pivot",[0,-.16,0],[.055,.15,.055]),
                      ("Shin"+side,"Thigh"+side,[0,-.16,0],[.05,.15,.05]),
                      ("Sole"+side,"Shin"+side,[0,0,0],[.06,.04,.105])])
        chains.append(dict(upper="Thigh"+side, lower="Shin"+side, foot="Sole"+side,
                           halfExtents=bones[-1][3], contactOffset=[0,-.04,0],
                           patches=[dict(offset=[0,-.04,0],normal=[0,-1,0],radius=.05)]))
    # A motor may share its actor with a rig only through explicit handoff.
    actor["ragdoll.balance"] = json.dumps(dict(chains=chains))
    for i, (joint,parent,offset,extent) in enumerate(bones):
        fields = {"joint":joint, "parent":parent, "shape":0, "half-extents":extent,
                  "offset":offset, "orientation":[1,0,0,0], "radius":.05, "mass":4 if not i else 1,
                  "friction":.8, "restitution":0, "layer":0, "mask":18446744073709551615,
                  "suppress-parent":True, "auto-anchors":True, "constraint":1, "enabled":True,
                  "anchor-a":[0,0,0], "anchor-b":[0,0,0], "frame-a":[1,0,0,0], "frame-b":[1,0,0,0],
                  "limits":True, "lower":-1.2, "upper":1.2}
        actor.update({f"ragdoll.bone.{i}.{k}":v for k,v in fields.items()})
    scene.write_text(json.dumps(data)+"\n")


def stage(work, name, script, build):
    game = work / "game"
    if name in ("materials", "components"):
        subprocess.run([build / "judas_mechanical_damage_script_tests", "--stage-export", game,
                        HERE / "services" / script], check=True, timeout=30)
        return next(game.glob("*.judasproj"))
    if name == "ragdoll":
        fixture = REPO / "tests/fixtures/animation"
        folder = game / "Assets"
        shutil.copytree(fixture / "Assets", folder)
        (game / "Scenes").mkdir()
        project = game / "Delivery.judasproj"
        shutil.copyfile(REPO / "projects/native_delivery/Delivery.judasproj", project)
        add_example(game, folder, name)
        shutil.copyfile(HERE / "services/ragdoll.js", folder / script)
        (folder / "ragdoll.js.judasmeta").write_text(
            'JudasAssetMeta 1\nid "6823f1a6b23f4ac8a5af266f424e4ea6"\ntype script\nsource "Assets/ragdoll.js"\n')
        scene = (fixture / "ragdoll.judas").read_text()
        owner = 'object 10 "Wave bar"'
        require(scene.count(owner) == 1, "missing ragdoll owner")
        (game / "Scenes/Delivery.judas").write_text(scene.replace(owner, owner+"""
  scripts 1
  script.0.id 1
  script.0.asset "6823f1a6b23f4ac8a5af266f424e4ea6"
  script.0.enabled true
  script.0.properties "{}" """))
        return project
    source = {"preferences":"menu_workshop", "motion":"browser_player_lab", "rig":"animation_studio",
              "loopback":"connected_workshop", "balance":"animation_studio",
              "payloads":"native_delivery", "pool":"basic_water_lab", "basin":"water_v2_workshop"}.get(name, name)
    project = (REPO / "docs/judasjs/examples/developer_workflows" if name == "streaming"
               else REPO / "projects" / source)
    shutil.copytree(project, game, ignore=shutil.ignore_patterns("Saves", ".cache", "Tests"))
    folder = game / "Assets/scripts"
    if source in ("native_delivery", "ai_workshop", "tilemap_workshop", "menu_workshop", "browser_player_lab"):
        folder = game / "Assets"
    if name == "vehicle_v2_workshop":
        folder = game / "Assets/Scripts"
    if name == "rig":
        add_example(game, folder, "multi-target-ik")
    if name == "balance":
        add_balance_rig(game)
    if name == "menu_workshop":
        text = REPO / "tests/fixtures/text"
        for directory in ("localization", "fonts"):
            shutil.copytree(text / "Assets" / directory, game / "Assets" / directory)
        settings, = (line for line in (text / "text.judasproj").read_text().splitlines()
                     if line.startswith("localization "))
        with next(game.glob("*.judasproj")).open("a") as project_file:
            project_file.write("\n"+settings+"\n")
    for key, scene, additions in (("native_delivery", "Delivery", "sensor"),
                                  ("basin", "pool", "basin"),
                                  ("terrain_v2_workshop", "highlands", "navigation")):
        if name == key:
            path = game / "Scenes" / (scene + ".judas")
            with path.open("a") as out:
                if name == "terrain_v2_workshop":
                    # A second copy of the actual heightfield gives the agent
                    # a genuine disconnected destination, reachable only by link.
                    source = path.read_text()
                    start = source.index("\nobject 1 ")
                    island = source[start:source.index("\nend\n", start)+5]
                    require(island.count("\n position 0 0 0\n")==1 and "nav.surface.enabled" in island,
                            "expected one navigation terrain at the origin")
                    out.write(island.replace("\nobject 1 ", "\nobject 70 ", 1)
                                    .replace("\n position 0 0 0\n", "\n position 64 0 0\n"))
                out.write((HERE / "services" / (additions + ".scene")).read_text())
    # Keep the game's module and relative imports intact. The scene's script ID
    # now points to a subclass that calls the real controller and records results.
    (folder / script).rename(folder / "subject.js")
    (folder / "subject.js.judasmeta").write_text(
        'JudasAssetMeta 1\nid "6823f1a6b23f4ac8a5af266f424e4ea6"\ntype script\n'
        f'source "{folder.relative_to(game)}/subject.js"\n')
    shutil.copyfile(HERE / "services" / (name + ".js"), folder / script)
    return next(game.glob("*.judasproj"))


def verify(name, rows):
    """Check positive outcomes independently of agreement between the players."""
    if name == "audio_lab":
        record, = rows
        require(record["invalid"] == ["TypeError"] * 6, "audio validation changed")
        require(record["routing"] == [True, True, .5] + [True] * 7, "group or emitter state")
        require(record["playback"] == [True] * 12, "audio playback rejected")
        require(not record["doppler"] and record["door"], "audio controls missed")
    elif name == "preferences":
        first, saved, loaded, reset, defaults, again, changed, back = rows
        require(same(first, defaults) and same(saved, again), "next launch did not restore defaults")
        require(first["desktop"] and first["persistent"] and not first["reload"] and loaded["reload"],
                "missing standalone preferences")
        require(loaded["game"]["check"] == saved["check"] == reset["check"] == {"name":"Save 🐧", "n":13},
                "preference write, detached copy or reset changed the live game")
        require(loaded["cap"] == saved["cap"] == 72, "video settings did not persist")
        require(all(r["errors"] == ["TypeError"] * 6 for r in (first, loaded, defaults)) and
                same(saved["accepted"], [True]*4) and same(reset["accepted"], [True]) and
                all(r["preset"] == "medium" and not r["error"] for r in (saved, reset, again)),
                "failed display validation, preference save/reset or quality change")
        require(same(loaded["game"]["bindings"], [True, None, "right"]), "nested preferences changed")
        for state in (saved,reset,again):
            require(same(state["displays"], [True,[1024,576,True,False],True,True,False,True,
                                            [960,540,True,False],True]) and
                    same(state["confirmed"], [960,540,False,""]), "window preview, revert or confirmation")
        require({changed["original"],changed["other"]} == {"vulkan","opengl"} and
                changed["active"] == changed["other"] and back["active"] == changed["original"] and
                all(r["transition"] == "completed" and not r["error"] and same(r["accepted"], [True]*i)
                    for i,r in enumerate((changed,back),1)), "live standalone backend switch or return")
    elif name == "motion":
        motor, poses, touches, drag, release = rows
        require(same(motor["seen"], ["ReferenceError","RangeError","TypeError","RangeError","TypeError",
                                     "TypeError",True,"TypeError"]), "motion validation")
        require(all(motor[k] is True for k in ("read","readback","write","unchanged","padding","untouched"))
                and motor["velocity"] == 3, "batched velocity atomicity, duplicate IDs or array offsets")
        require(same(poses, dict(order=["detach","get"],errors=["TypeError","TypeError"],
                                 atomic=True,ok=True,y=[7,6])), "pose mutation order or detachment handling")
        require(same(touches, dict(tilt=dict(x=.5,y=.25,z=1), distinct=True, first=.125, other=.875,
                                   rumble=[True,True])) and
                same(drag, dict(held=True,contacts=1,x=.25,y=.375,pressure=.75,tilt=None)) and
                same(release, dict(contacts=0,phone=False)), "synthetic touch, tilt or rumble")
    elif name == "connected_workshop":
        require(same(rows, [
            dict(errors=["TypeError"]*4, accepted=True),
            dict(mode="host", port=True, errors=["TypeError"]*2, peers=["host"], cargo=14, input={},
                 id="200", owner="", state=dict(delivered=False, progress=[1, 2, 3])),
            dict(retired=True, stale=True, valid=True, owner="host"),
            dict(mode="offline", stale=True, physical=True, records=0),
        ]), "host, replicated state, registration lifetime or shutdown")
    elif name == "loopback":
        require(same(rows, [
            dict(accepted=True),
            dict(errors=["TypeError"]*2,interest=True,sent=True,mode="client",status="connected"),
            dict(errors=["TypeError"]*3,count=14,state={"ack":[.75,-.5]},owner="host",stale=True,mode="offline"),
        ]), "client join, intent, read-only replica, acknowledgement or shutdown")
    elif name == "balance":
        require(same(rows, [
            dict(errors=["TypeError"]*2, before=False, request=True, debug=True, pending="stand"),
            dict(active=True, task="stand", status="executing", pending=None, diagnostic="", mass=10),
            dict(cancelled=True, debug=False, status="cancelled", active=True, cleared=True),
        ]), "physical handoff, balance actuation or cancellation")
    elif name == "payloads":
        submitted, delivered = rows
        require(same(submitted, dict(calls=[], invalid=["TypeError"]*21, valid=[1]*9, pending=0)),
                "signal validation invoked a hook, accepted invalid data or delivered inline")
        plain = dict(hidden=12, n=7)
        values = [None, False, 2, 3, dict(a=plain,b=plain), 1, 1023, 16382, dict(recovered=True)]
        require(same(delivered["received"], [[2,str(i),v] for i,v in enumerate(values,1)]),
                "signal data, size, order or delivery tick")
    elif name == "hair_fur_lab":
        wind = dict(x=4, y=0, z=0)
        require(same(rows, [
            dict(errors=["TypeError"]*4, same=True, valid=True, current=dict(x=6, y=0, z=1.5),
                 accepted=True, strike=True, outside=True),
            dict(disabled=True, enabled=True, wind=wind, rain=.5, sequence="1", position=dict(x=1,y=0,z=2),
                 sample=wind),
        ]), "weather validation, quality isolation, transition or strike")
    elif name == "pool":
        require(same(rows, [
            dict(errors=["TypeError"]*3, edited=True, absent=True, refused=False, original=1000),
            dict(flow=dict(x=1,y=0,z=-2), density=980, opacity=.5, reset=True, after=1000),
        ]), "water configuration validation, detached read or restore")
    elif name == "components":
        require(same(rows, [
            dict(errors=["TypeError"]*2, paused=[False,False], setup=[True]*5+[False]+[True]*3, distance=1, miss=None),
            dict(rev=1, loads=[True,True,True,False], stale=False, remove=True),
            dict(rev=2, parts=[False,True], again=False, gone=False, survives=True),
            dict(reset=True, valid=True, enabled=True),
        ]), "material loads, sheet picking, reset, removal or surviving part changed")
    elif name == "basin":
        require(same(rows, [
            dict(tick=tick, active=True, accepted=accepted, suspended=idle, pausedCost=[0]*3 if idle else None)
            for tick,accepted,idle in [(3,[True,True],False), (7,True,True), (8,None,False),
                                       (14,[True,True],True), (21,None,False)]
        ]), "idle water suspension, explicit wake or occupied pool exception")
    elif name == "renderer_v2_lab":
        material, players, merged = rows
        require(same(material, dict(errors=["TypeError"]*2, unchanged=True, hidden=True, visible=True,
                                    changes=[True]*3+[.25]+[True]*5)), "material edit or visibility")
        require(players["mapped"] and players["errors"] == ["TypeError"] and len(players["screens"]) == 2,
                "split-screen input map or validation")
        for i, screen in enumerate(players["screens"]):
            point, ray = screen["point"], screen["ray"]
            require(screen["viewport"] == dict(x=i*.5, y=0, width=.5, height=1) and point["inside"] and
                    not point["behind"] and math.isclose(point["x"], .25+i*.5, abs_tol=1e-5) and
                    math.isclose(point["y"], .5, abs_tol=1e-5), "view-local to window projection")
            for key, target in zip("xyz", (0,1,0)):
                pos = ray["origin"][key]+ray["direction"][key]*point["distance"]
                require(math.isclose(pos, target, abs_tol=1e-3), "local centre ray missed its subject")
        require(merged["left"] == 0 and merged["stale"] and merged["pointer"] and not merged["captured"] and
                same(merged["captures"], [False, True, "TypeError", True]) and
                all(math.isclose(merged["view"][part][key], merged["ray"][part][key], abs_tol=1e-4)
                    for part in ("origin","direction") for key in "xyz"), "player teardown or main view ray")
    elif name == "rig":
        pose, removed, full, single, end = rows
        require(same(pose["changes"], [True]*4) and pose["limb"] and pose["layer"] and
                pose["layers"] == ["arm"] and pose["parts"] > 0 and pose["hand"]["x"] < 0 and
                same(removed["removed"], [True]*3), "rig edits or cleanup")
        require(all(r["ready"] and r["configured"] and not r["diagnostic"] for r in rows[2:])
                and full["enabled"] and single["changed"] and end["cleared"] and not end["enabled"] and
                not end["targets"], "IK configuration or clearing")
        require([t[0] for t in full["targets"]] == ["left-palm","left-sole","right-palm","right-sole"] and
                [t[0] for t in single["targets"]] == ["one-contact"] and
                all(status == "reached" and 0 <= error < .001 for _,status,error in full["targets"]+single["targets"]),
                "IK target replacement or convergence")
    elif name == "streaming":
        request, initial, release, gone, restored = rows
        require(same(request, dict(errors=["TypeError"], interest=True, activate=True)) and
                initial["active"] == 1 and initial["key"] == "region:yard:10" and initial["original"] == "root" and
                initial["pin"] and same(initial["transfer"], [True,"yard",True,"root"]), "region activation or transfer")
        require(same(release["release"], [True,True,False,None,True]) and gone["gone"] and gone["absent"] and
                gone["unloaded"] == "unloaded", "region did not unload or references still resolve")
        require(initial["owner"] == restored["owner"] == "yard" and restored["valid"] and
                initial["state"] == restored["active"] == "active" and initial["pushes"] == restored["pushes"] == 1,
                "streamed script registration or state did not survive re-entry")
    elif name == "ragdoll":
        entry, left, partial, passive = rows
        require(entry["entered"] and entry["active"] and entry["tip"] and entry["velocity"]["x"] > .1 and
                left["left"] and left["stale"] and not left["active"], "ragdoll transition or stale body")
        require(left["errors"] == ["TypeError"]*3 and same(left["balance"], [True,True,"idle"]) and
                left["events"] and left["configured"] and left["request"], "balance validation or physical setup")
        require(same(partial, dict(mode="partial",diagnostic="",handoff=True)) and
                same(passive, dict(mode="passive",active=True)), "physical mode handoff")
    elif name == "menu_workshop":
        menu, result = rows
        require(menu["errors"] == ["TypeError", "RangeError", "TypeError", "TypeError", "TypeError", "RangeError"]
                and menu["calls"] == 1 and menu["value"] == 72, "input validation or scope recovery")
        require(same(menu["edits"], [True]*6) and same(menu["lighting"], [True, 1.5, True, True]) and
                result["enabled"] and result["range"] == [.25,14] and result["size"] == [256,320],
                "camera or appearance edit did not persist")
        require(menu["engine"][0] == 1 and menu["engine"][2] == "Linux" and not menu["mods"] and
                same(menu["time"], [False, True, True]) and same(menu["settings"], [True, True]),
                "capture mode, build or clock identity")
        require(menu["bindings"][0] > 0 and menu["bindings"][1] and
                menu["locale"] == ["en", "ltr", "125.25", "[parity.missing]"], "input map or locale")
        require(result["health"] == 80 and result["items"] == 5, "inventory item did not change health")
        require(same(result["cleanup"], [True]*3) and
                same(result["locale"], [True,"FORTSETZEN","de","FORTSETZEN",True,"RESUME"]) and
                same(result["devices"], ["TypeError","TypeError","void",False,"void"]),
                "UI lifetime, catalogue reload or unavailable phone input")
    elif name == "physics_stress_lab":
        initial, motion, joint, end, asleep, awake = rows
        require(initial["errors"] == ["TypeError"] * 4 and same(initial["tags"], [False, True, True, True, False])
                and same(initial["gravity"], [True, "2", True, -4, True]), "body or gravity controls")
        require(same(initial["state"], [True, True, 0] + [True]*5) and not initial["sleeping"] and
                initial["mass"] == 2 and math.isclose(initial["inertia"], .12, abs_tol=1e-6) and
                initial["query"] == [[initial["id"]],initial["id"],[initial["id"]]], "collider, query or inertia")
        require(same(motion["motion"], [True,"kinematic",True,"target"]) and
                motion["speed"] == 1 and motion["spin"] > .1, "impulse or motion transition")
        require(same(joint["next"], [9,True,True,"dynamic"]) and
                same(joint["link"], [True,True,True,False,"ReferenceError"]) and
                end["removed"], "joint or body lifetime")
        require(same(asleep, dict(asleep=True, found=True)) and same(awake, dict(awake=True, speed=1)),
                "sleeping body should remain queryable and wake under impulse")
    elif name == "tilemap_workshop":
        entry, tiles, village, star, back, final = rows
        require(same(tiles["edits"], ["TypeError", True, True]), "tile edit validation, place or erase")
        require(same(tiles["cancellation"], [True,True,True,"queued","TypeError",True,"cancelled",
                                            False,False,False]), "busy save, cancellation or repeat request")
        visits = [entry, village, back]
        paths = ["Scenes/main.judas", "Scenes/village.judas"]
        require([r["scene"] for r in visits] == paths + paths[:1] and
                all(r["registered"] == paths and r["visit"] == r["copy"] == i
                    for i, r in enumerate(visits, 1)), "scene transition or detached session copy")
        require(all(r["key"] == "entity:1" and r["ids"] == ["1", None] and r["kind"] == "capsule"
                    for r in visits), "stable entity references")
        require([r["stars"] for r in visits] == [0, 0, 1] and
                same(star, dict(star=False, stars=1, slot=True, result="completed", cancel=False)) and
                same(final, dict(missing=True, leaked=False, stars=1, faults=0)),
                "collection, save completion or session cleanup")
    elif name == "vehicle_v2_workshop":
        initial, parked, moving, braking, truck = rows
        require(initial["errors"] == ["TypeError"] * 3 and all(initial[k] is True for k in
                ("unchanged", "disabled", "enabled", "valid", "configured", "edited", "restored")),
                "wheel or powertrain validation and recovery")
        require([r["id"] for r in rows[1:]] == ["100"] * 3 + ["200"] and
                all(r["supported"] == len(r["wheels"]) and r["converged"] for r in rows[1:]) and
                all(r["wheels"] == ["101", "103", "105", "107"] for r in rows[1:4]) and
                truck["wheels"] == ["201", "203", "205", "207", "209", "211"], "wheel order or support")
        require(moving["speed"] > 3 and braking["speed"] < moving["speed"] / 2 and
                truck["speed"] > 2, "throttle, brake or selection failed")
    elif name == "particle_v2_lab":
        start, active, paused, end = rows
        require(start["accepted"] and start["errors"] == ["TypeError", "TypeError"] and
                start["emitters"] == ["10", "11", "12", "13"] and
                start["receivers"] == ["100", "201", "300", "301"], "emitter or receiver setup")
        require([r["paused"] for r in rows[1:]] == [False, True, False] and
                0 < active["count"] <= paused["count"] < end["count"], "no particle pause or deposition")
        require(0 < active["cells"] < end["cells"] and 0 < end["friction"] < active["friction"] < .75 and
                math.isclose(end["weight"], end["count"] * .2, rel_tol=1e-6), "contact material or impact weight")
    elif name == "materials":
        require(same([[r["event"], r["tick"], r["id"], r["data"]] for r in rows], [
            ["setup", 1, "3", ["TypeError", "TypeError"]],
            ["connected", 2, "3", [False, True, True, 2500]],
            ["failure", 2, "3", {"attachments":[{"group":"patch", "cause":"force"}]}],
            ["request", 4, "5", ["interface-0", 1, False, True]],
            ["cut", 4, "5", {"revision":2, "interfaces":[{"key":"interface-0", "cause":"explicit"}]}],
            ["again", 6, "5", False],
            ["result", 8, "3", [True, False, False, 2500]],
            ["result", 8, "5", [2, "explicit", [0, 1]]],
        ]), "wrong material or fracture event sequence")
    elif name == "ai_workshop":
        senses, start, hurt, hide, end = rows
        require(senses["claims"] == [True, False, False, True, True, True] and
                senses["errors"] == ["TypeError", "TypeError"], "reservation ownership or validation")
        require(senses["targets"] == ["301", "220", "302", "221"] and
                senses["cached"] == [False, True], "sense order or cache")
        require([r["step"] for r in rows[1:]] == [12, 90, 180, 360], "AI observation sequence")
        require([r["results"]["guard"]["action"] for r in rows[1:]] ==
                ["patrol", "hide", "hide", "recover"], "AI guard response")
        require(start["damage"] == 0 and hurt["damage"] == 1 and end["shelters"] == end["meals"] == 1,
                "AI decisions did not change the world")
    elif name == "animation_studio":
        controls, walk, strike, interact, end = rows
        require(controls["errors"] == ["TypeError", "TypeError", "RangeError"], "animation validation")
        require(controls["playback"] == [True] * 6 + [.125, True], "play, pause, seek or resume")
        require(controls["motion"]["z"] == -.5 and walk["sample"]["z"] < 0, "missing root motion")
        require([r["clip"] for r in rows[1:]] == ["Walk", "Strike", "Interact", "Idle"], "clip sequence")
        require(walk["footsteps"] and strike["strikes"] == 1 and end["interactions"] == 1,
                "missing animation marker or interaction")
        require(end["targetZ"] < walk["targetZ"] - 1, "marker did not move the target")
    elif name == "terrain_v2_workshop":
        created, path, agent, link, traversal, edits, published = rows
        require(same(created,dict(errors=["TypeError"]*4,created=[True,True])) and
                same(edits,dict(edits=[True,False,True,False])) and
                same(published["published"], [[True,False,2,81,0,""],[True,False,2,81,1,""]]),
                "terrain creation, edit backpressure or resulting chunks")
        require(path["errors"] == ["TypeError"] * 3 and path["ready"] and path["configured"],
                "navigation validation or initialization")
        require(not path["diagnostics"] and 0 in path["profiles"] and 0 in path["areas"], "navigation setup")
        require(path["excluded"] and path["surface"] == "1" and path["status"] == "complete" and
                abs(path["distance"] - 2) < .01 and path["hit"] == path["corners"][-1], "path/filter mismatch")
        require(agent["moving"] and agent["status"] == "complete" and agent["steering"]["x"] > 1.9,
                "agent did not acquire its route")
        require(agent["changes"] == [True, False, True, False, True, .75, True, True, True, False, True, True],
                "stop, clear, obstacle or link edits")
        require(same(link, dict(destination="70", disconnected=True, changed=True, requested=True)),
                "independent destination and link setup")
        require(same(traversal, dict(route="complete", handoff="67", arrived="70",
                                     completions=[True,False], onLink=False)), "navigation link handoff or repeat")
    elif name == "native_delivery":
        stop, bounce = rows
        require([stop["id"], bounce["id"]] == ["4003", "4005"], "parcel order")
        require(all(r["unique"] and r["skipped"] == 1 for r in rows), "subscription generation")
        require(stop["messages"] == [["fixed", "4005", 2]] and
                bounce["messages"] == [*stop["messages"], ["ui", "4005", 3]] and
                bounce["sent"] == [1, True, False, 2, 1], "signal payload isolation or delivery")
        require(stop["events"] == [["enter", 231, "4003", "2", 1200]] +
                [["stay", t, "4003", "2", 0] for t in range(232, 252)], "resting contact sequence")
        require(bounce["events"] ==
                [["sensor enter", 48, "4005", "4601", None]] +
                [["sensor stay", t, "4005", "4601", None] for t in range(49, 63)] +
                [["sensor exit", 63, "4005", "4601", None], ["enter", 156, "4005", "2", 2160],
                 ["exit", 157, "4005", "2", 2160]], "rebound or sensor phase sequence")
        require(bounce["hits"] == [["2", 27, 1], None, ["2", 26.5, 1], ["2", 26.5, 1], ["4601", 5.5, 1]],
                "batched ray, sphere or capsule hit order")
    elif name == "terrain_v2_planet_workshop":
        start, shift, end, renewed = rows
        require(end["cleared"] and not end["after"] and not end["reacquired"] and
                renewed["renewed"] and renewed["colliders"] > 0, "planet clearance or collision rebuild")
        require(start["errors"] == ["TypeError", "TypeError"] and end["ready"] and not end["error"],
                "planet validation or collision readiness")
        require(start["revision"] + 1 == shift["revision"] == end["revision"] and
                start["origin"] != shift["origin"] == end["origin"], "origin change did not publish once")
        for key in "xyz":
            require(math.isclose(shift["local"][key], shift["position"][key], abs_tol=1e-4) and
                    math.isclose(shift["absolute"][key], start["anchor"][key], abs_tol=1e-4),
                    "local anchor moved in absolute space")
        require(start["sample"] == end["sample"], "planet sampling changed after origin shift")
    else:
        raise ValueError(name)


def observations(path):
    return [json.loads(line.removeprefix("JS: SERVICE ")) for line in path.read_text().splitlines()
            if line.startswith("JS: SERVICE ")]


def loopback(entry, root, other, port, entity, count):
    # Same package for both ends. The client is the deterministic launcher
    # route under comparison. The host serves real wall-clock traffic, so its
    # asynchronous frame count must not be mistaken for paired client events.
    binary = entry.parent / "Impact/judas"
    env = dict(os.environ, XDG_DATA_HOME=str(root / "host-user"), XDG_CONFIG_HOME=str(root / "host-config"),
               JUDAS_GRAPHICS="vulkan", JUDAS_WINDOW_SIZE="640x360")
    for key in ("JUDAS_TEST_SCRIPT", "JUDAS_NATIVE_ONLY", "JUDAS_FORBID_QUICKJS", "JUDAS_DISABLE_FIXED"):
        env.pop(key, None)
    if other:
        env["JUDAS_DISABLE_FIXED"] = "1"
    else:
        env.update(JUDAS_NATIVE_ONLY="1", JUDAS_FORBID_QUICKJS="1")
    log = root / "host.log"
    with log.open("w") as out, (root / "host.stderr").open("w") as err:
        server = subprocess.Popen(["stdbuf", "-oL", binary, "--host", str(port)], cwd=binary.parent,
                                  env=env, stdout=out, stderr=err)
        try:
            deadline = time.monotonic()+30
            while "JS: LOOPBACK ready" not in log.read_text():
                require(server.poll() is None and time.monotonic()<deadline, f"host startup failed in {log}")
                time.sleep(.05)
            # Wall-clock packet timing cannot be synchronized by a fixed
            # number of simulation frames. Wait on actual publication.
            run_trace(entry, root, other, "service", entity, count,
                      'WAIT_SERVICES network 10000 0\nWAIT_REPLICA 200 "{\\"ack\\":[0.75,-0.5]}" 10000 48\n')
            require(server.wait(timeout=12)==0 and "JS: LOOPBACK received" in log.read_text(),
                    "host missed client intent or failed to stop")
        finally:
            if server.poll() is None:
                server.terminate()
                try:
                    server.wait(timeout=5)
                except subprocess.TimeoutExpired:
                    server.kill()
                    server.wait()
    require("script asset=" not in (root / "host.stderr").read_text(), "host script fault")
    return observations(root / "service.log")


def preferences(entry, root, mode):
    env = dict(os.environ, XDG_DATA_HOME=str(root / "user"), XDG_CONFIG_HOME=str(root / "config"))
    for key in ("JUDAS_TEST_SCRIPT", "JUDAS_NATIVE_ONLY", "JUDAS_FORBID_QUICKJS", "JUDAS_DISABLE_FIXED",
                "JUDAS_WINDOW_SIZE", "JUDAS_GRAPHICS"):
        env.pop(key, None)
    if mode == "native":
        env.update(JUDAS_NATIVE_ONLY="1", JUDAS_FORBID_QUICKJS="1")
    else:
        env["JUDAS_DISABLE_FIXED"] = "1"
    rows = []
    binary = entry.parent / "Impact/judas"
    player = digest(binary)
    for route in ("write", "read", "reset", "unlocked"):
        command = entry if route != "unlocked" else binary
        if route == "unlocked":
            env.update(XDG_DATA_HOME=str(root / "unlocked-user"), XDG_CONFIG_HOME=str(root / "unlocked-config"))
        log = root / (route+".log")
        (root / (route+".sha256")).write_text(player+"\n")
        with log.open("w") as out, (root / (route+".trace")).open("w") as err:
            subprocess.run([command], cwd=command.parent, env=env, stdout=out, stderr=err, timeout=60, check=True)
        require("PREFERENCE FAILURE" not in log.read_text(), f"preference script failed in {log}")
        pair = observations(log)
        require(len(pair) == 2, f"missing preferences in {log}")
        rows.extend(pair)
    return rows


def run(build, launcher, scratch, evidence, name):
    script, entity, count, commands = CASES[name]
    evidence.mkdir()
    with TemporaryDirectory(dir=scratch) as tmp:
        work = Path(tmp)
        project = stage(work, name, script, build)
        if name == "loopback":
            with socket.socket() as sock:
                sock.bind(("127.0.0.1",0))
                port = sock.getsockname()[1]
            client = project.parent / "Assets/scripts" / script
            client.write_text(client.read_text().replace("PORT_FROM_TEST", str(port)))
        reference = None
        for mode in ("native", "mixed"):
            root = evidence / mode
            root.mkdir()
            stage_dir = work / mode
            stage_dir.mkdir()
            entry = stage_dir / "PlayVulkan.sh"
            shutil.copy2(launcher, entry)
            package = stage_dir / "Impact"
            with (root / "build.log").open("w") as out:
                subprocess.run([build / "judas_export", "--"+mode, project, package],
                               stdout=out, stderr=subprocess.STDOUT, check=True, timeout=1200)
                if mode == "native":
                    subprocess.run([sys.executable, HERE / "audit_link.py", "--desktop", build, package / "judas"],
                                   stdout=out, stderr=subprocess.STDOUT, check=True, timeout=120)
            other = evidence / "native" if reference is not None else None
            if name == "preferences":
                rows = preferences(entry, root, mode)
            elif name == "loopback":
                rows = loopback(entry, root, other, port, entity, count)
            else:
                run_trace(entry, root, other, "service", entity, count, commands)
                rows = observations(root / "service.log")
            if name == "native_delivery":
                menu = (HERE / "menu.txt").read_text().splitlines(keepends=True)
                run_trace(entry, root, other, "menu", 4003, 80, "".join(menu[3:]))
            if name == "motion":
                log = (root / "service.log").read_text()
                require(log.count("[TestHarness] RUMBLE phone 0.500000 0.250000 100 default") == 1 and
                        log.count("[TestHarness] RUMBLE gamepad 0.125000 0.750000 50 test-pad") == 1,
                        "synthetic haptic routing or strength changed")
            if name == "materials":
                require(len(list((root / "user").rglob("test-mat.save"))) == 1, "missing material save")
                run_trace(entry, root, other, "restore", entity, 8,
                          "LOAD_SLOT test-mat 0\nWAIT_SERVICES save 30000 0\n")
                resumed = observations(root / "restore.log")
                # One application frame runs before the requested load.
                expected = [rows[0]] + [dict(r, event="restore", tick=12) for r in rows[-2:]]
                require(same(resumed, expected), f"lost material state or duplicate callback: {resumed}")
            if name == "ai_workshop":
                require(len(list((root / "user").rglob("test-brains.save"))) == 1, "missing agent save")
                run_trace(entry, root, other, "restore", entity, 216,
                          "LOAD_SLOT test-brains 0\nWAIT_SERVICES save 30000 0\n")
                resumed = observations(root / "restore.log")
                require(same(resumed, rows[-2:]), f"AI decisions changed after load: {resumed}")
            print(mode, rows, flush=True)
            for trace in root.glob("*.trace"):
                require("script asset=" not in trace.read_text(), f"{mode} script fault in {trace}")
            if reference is not None:
                require(json.dumps(rows) == json.dumps(reference), "service results differ")
                verify(name, rows)
            reference = rows
        print("PASS", name, count or "live", "and", len(reference), "paired observations")


if __name__ == "__main__":
    run(*(Path(p).resolve() for p in sys.argv[1:5]), sys.argv[5])
