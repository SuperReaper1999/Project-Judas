"""Run exported workshop projects. Each route uses a fresh process."""
import argparse
import json
import math
import os
from pathlib import Path
import subprocess

from PIL import Image


def require(condition, message):
    if not condition:
        raise RuntimeError(message)


def vec(value):
    return [value[k] for k in "xyz"]


def distance(a, b):
    return math.dist(vec(a), vec(b))


def stroke(sample, lane):
    return math.hypot(*vec(sample[lane]["seams"][0]["plasticTranslation"]))


def run(args, name, frames, commands, captures):
    base = args.output
    width, height = args.height*16//9, args.height
    route = base/(name+".route")
    route.write_text("\n".join([
        f"FRAMES {frames}", "FRAME_SECONDS 0.016666667", "ENTITY 3", "LOG_EVERY 10",
        f"EXPECT_VIEWPORT {width} {height} 3", *commands,
        *(f"SCREENSHOT {t} {base}/{name}-{t}.png" for t in captures), ""]))
    env = dict(os.environ, JUDAS_TEST_SCRIPT=str(route), JUDAS_GRAPHICS=args.api,
               JUDAS_WINDOW_SIZE=f"{width}x{height}", XDG_DATA_HOME=str(base/"data"),
               XDG_CONFIG_HOME=str(base/"config"), XDG_CACHE_HOME=str(base/"cache"),
               XDG_STATE_HOME=str(base/"state"))
    player = args.unlimited if name == "held" else args.player
    path = base/(name+".log")
    with path.open("w") as log:
        subprocess.run([player], cwd=base, env=env, stdout=log, stderr=subprocess.STDOUT,
                       timeout=180, check=True)
    text = path.read_text()
    backend = "created OpenGL" if args.api == "opengl" else "created Vulkan device"
    require(backend in text and "Scene: Workshop Drop" in text, "incorrect backend or project")
    samples, events = [], []
    for line in text.splitlines():
        if "JS: Drop sample " in line:
            samples.append(json.loads(line.split("JS: Drop sample ", 1)[1]))
        if "JS: Slip event " in line:
            events.extend(json.loads(line.split("JS: Slip event ", 1)[1]))
    require(samples, "missing telemetry")
    require(len(samples) == frames, "missing fixed tick")
    for t in captures:
        with Image.open(base/f"{name}-{t}.png") as image:
            require(image.size == (width,height), "wrong image size")
            thumb = image.convert("RGB").resize((320,180))
            # Check the three visible lanes and the yellow slip independently
            # of the physics observations. Include the slip's shadowed side.
            colors = thumb.getcolors(320*180)
            for test in (lambda r,g,b: r>110 and r>1.7*g and g>b,
                         lambda r,g,b: g>80 and b>80 and r<.45*g,
                         lambda r,g,b: b>140 and b>1.5*g):
                require(sum(n for n,c in colors if test(*c))>2000, "missing lane")
            ys = [y for y in range(180) for x in range(205,320)
                  for r,g,b in [thumb.getpixel((x,y))] if r>45 and .60*r<g<.90*r and b<.25*g]
            require(len(ys)>35, "missing slip")
            expected_low = name=="cold" or (name=="drop" and t==72)
            require((sum(ys)/len(ys)>125) == expected_low, "unexpected slip location")
    return samples, events


def check_samples(args, samples, name):
    poses = []
    for s in samples:
        mount = s["mount"]
        require(not s["error"] and s["mountCount"] == 1 and mount["group"] == "top"
                and mount["part"] == "part-1" and mount["enabled"] and
                mount["torqueLimit"] == mount["tearWork"] == 0, "unexpected slip setup")
        for lane in ("control", "crate"):
            f = s[lane]
            a, b = f["parts"]
            joint, = f["seams"]
            require(not f["error"] and f["revision"] == 1 and
                    [a["key"], b["key"]] == ["part-0", "part-1"] and
                    a["component"] == b["component"] == 0 and not a["removed"] and not b["removed"]
                    and joint["connected"] and not joint["broken"], "lost protected connection")
            require(stroke(s, lane) <= .04501 and
                    math.hypot(*vec(joint["plasticRotation"])) <= .15001, "plastic limit exceeded")
            # At startup the logical owner may precede publication of the bodies.
            if s["bench"]["tick"] == 1 and "position" not in a and "position" not in b:
                require(not s["bench"][lane] and stroke(s,lane)==0, "invalid startup")
                continue
            require(.33 < distance(a["position"], b["position"]) < .425, "unbounded centre spacing")
        if s["bench"]["tick"] == 1 and "position" not in s["crate"]["parts"][0]:
            continue
        values = []
        for part in s["crate"]["parts"]:
            values.extend(vec(part["position"]))
            values.extend(part["rotation"][k] for k in "wxyz")
        poses.append(" ".join(map(str, values)))
    trace = "\n".join(poses)+"\n"
    (args.output/(name+".poses")).write_text(trace)
    mapped = subprocess.run([args.tool, "verify", args.assets], input=trace, text=True,
                            capture_output=True)
    require(mapped.returncode == 0, mapped.stderr)
    print(name, mapped.stdout.strip())


def main(args):
    args.output.mkdir()
    for player in (args.player, args.unlimited):
        for asset in ("crate.judasdeform", "tag.judasdeform", "control.judasdeform", "sleeve.obj"):
            require((player.parent/"Assets"/asset).read_bytes() == (args.assets/asset).read_bytes(),
                    f"packaged {asset} differs from authoring input")
    drop, events = run(args, "drop", 77, ["CONTROL key:K 1 48 49", "WAIT_SERVICES save 30000 48"],
                       [4, 19, 72])
    cold, replay = run(args, "cold", 33, ["CONTROL key:L 1 5 6", "WAIT_SERVICES save 30000 5"], [29])
    held, held_events = run(args, "held", 77, [], [72])
    for name, samples in (("drop",drop), ("held",held), ("cold",cold)):
        if name == "cold":
            # Never interpolate across a world replacement.
            check_samples(args, samples[:6], "cold-start")
            check_samples(args, samples[6:], "cold-restored")
        else:
            check_samples(args, samples, name)
    for samples in (drop, held):
        first, last = samples[0], samples[-1]
        require(first["bench"]["tick"] == 1, "unexpected startup tick")
        require(all(b["bench"]["tick"] == a["bench"]["tick"]+1
                    for a,b in zip(samples,samples[1:])), "missing fixed observation")
        require(first["rigid"]["y"] > .65 and abs(last["rigid"]["y"]-.4) < .02 and
                not first["bench"]["rigid"] and last["bench"]["rigid"], "rigid contact missing")
        for lane in ("control", "crate"):
            contact = next(i for i,s in enumerate(samples) if s["bench"][lane])
            speed = -samples[contact-1][lane]["parts"][0]["velocity"]["y"]
            require(2 < speed < 3, "unexpected approach speed")
            require(contact > 0 and all(stroke(s,lane)<1e-5 for s in samples[:contact]),
                    "early deformation")
            require(.001 < stroke(last,lane) and last[lane]["seams"][0]["plasticWork"] > 0,
                    "no retained deformation")
            a, b = last[lane]["parts"]
            require(abs(a["position"]["y"]-.2)<.02 and distance(a["position"],b["position"]) < .399,
                    "invalid support or shortening")
            print(lane, "contact tick", contact+1, "approach m/s", speed, "stroke", stroke(last,lane),
                  "spacing", distance(a["position"],b["position"]))
    require(events == [{"group":"top", "cause":"force"}] and not replay and not held_events,
            "unexpected slip release callbacks")
    i = next(i for i,s in enumerate(drop) if s["mount"]["released"])
    require(i > 0 and drop[i]["bench"]["crate"] and not drop[i-1]["bench"]["crate"] and
            all(s["mount"]["forceLimit"] == 3 for s in drop) and
            all(s["mount"]["peakForce"] <= 3 and s["contacts"] == 0 for s in drop[:i]) and
            all(s["mount"]["active"] for s in drop[:i]) and
            all(s["mount"]["released"] for s in drop[i:]) and
            drop[i]["mount"]["peakForce"] > drop[i]["mount"]["forceLimit"] == 3,
            "release did not follow clip overload")
    require(all(s["mount"]["active"] and s["mount"]["forceLimit"] == 0 for s in held)
            and abs(held[i]["mount"]["peakForce"]-drop[i]["mount"]["peakForce"])<1e-4, "unlimited control failed")
    require(held[-1]["low"]["y"]>.3 and drop[-1]["high"]["y"]<.2 and
            any(s["contacts"]>0 for s in drop[i:]), "missing independent slip contact")
    print("release tick", i+1, "N", drop[i]["mount"]["peakForce"])
    reference = {s["bench"]["tick"]:s for s in drop}
    restored = cold[6:]
    require([s["bench"]["tick"] for s in restored] == list(range(50,77)), "cold restore missing")
    # Diagnostic counters describe the previous solve and are not serialized.
    print("load boundary contacts",restored[0]["contacts"],"reference",reference[50]["contacts"])
    require(restored[0]["contacts"] in (0,reference[50]["contacts"]), "stale contact counter")
    errors = []
    for right in restored:
        left = reference[right["bench"]["tick"]]
        require(left["bench"] == right["bench"] and right["mount"]["released"]
                and right["mount"]["forceLimit"] == 3, "restore mismatch")
        if right is not restored[0]:
            require(left["contacts"] == right["contacts"], "different post-load contacts")
        errors.extend(distance(left[k],right[k]) for k in ("low","high","rigid"))
        for lane in ("crate", "control"):
            j, k = left[lane]["seams"][0], right[lane]["seams"][0]
            require(distance(j["plasticTranslation"],k["plasticTranslation"])<1e-5 and
                    distance(j["plasticRotation"],k["plasticRotation"])<1e-5 and
                    abs(j["plasticWork"]-k["plasticWork"])<1e-5, "lost plastic set")
            for a,b in zip(left[lane]["parts"],right[lane]["parts"]):
                errors.append(distance(a["position"],b["position"]))
                require(distance(a["velocity"],b["velocity"])<1e-4 and
                        abs(abs(sum(a["rotation"][k]*b["rotation"][k] for k in "wxyz"))-1)<1e-5,
                        "restored section motion differs")
    require(max(errors)<.005, "cold continuation drift")
    print("PASS",args.api,args.height,"restored ticks",len(restored),"max position error",max(errors))


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for key in ("player","unlimited","tool","assets","output"):
        parser.add_argument(key,type=lambda x:Path(x).resolve())
    parser.add_argument("--api", choices=["opengl","vulkan"], required=True)
    parser.add_argument("--height", type=int, choices=[720,1080], required=True)
    main(parser.parse_args())
