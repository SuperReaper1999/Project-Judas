"""Run spatial and planar scripts via the packaged launcher, with isolated storage."""
import argparse
import math
from pathlib import Path
import tempfile

from player_trace import require, run_trace

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("launcher", type=Path)
parser.add_argument("output", type=Path)
parser.add_argument("--reference", type=Path, help="Compare a source export with native evidence")
parser.add_argument("--platforms", action="store_true", help="Run the staged Workshop and Audio Lab cases")
args = parser.parse_args()
launcher = args.launcher.resolve(strict=True)
root = Path(tempfile.mkdtemp(prefix="physics-", dir=args.output.resolve()))
print(root, flush=True)
tests = Path(__file__).resolve().parent
projects = tests.parents[1]
scripts = [tests / "queries.js", projects / "beacon_grove/Assets/patrol.js"]
if args.platforms:
    scripts.extend([tests / "planar.js", tests / "rotation.js", projects / "sprite_animation_workshop/Assets/platform.js",
                    projects / "audio_lab/Assets/scripts/math.js"])
for script in scripts:
    if script.read_bytes() != (launcher.parent / "Impact/Assets" / script.name).read_bytes():
        raise RuntimeError(f"changed source {script.name}")


def run(name, entity, count, commands):
    return run_trace(launcher, root, args.reference, name, entity, count, commands)


spatial = run("spatial", 4600, 30, f"SCREENSHOT 20 {root}/yard.png\n")
if args.reference:
    require((root / "yard.png").read_bytes() == (args.reference / "yard.png").read_bytes(), "image mismatch")
expected = [(9,.45,8.5), (-9,1,1), (2,1,1), (1,1,1), (0,-9.81,0), (1,1,0)]
require([row[7:10] for row in spatial[:6]] == expected, f"unexpected query results {spatial[:6]}")
print("PASS nearest ray and sphere, normals, filters, overlap, gravity", flush=True)
def replay(name, entity):
    patrol = run(name, entity, 181, f"""ACTION jump 1 0 1
WAIT_SERVICES scene 30000 0
EXPECT_SCENE Scenes/Patrol.judas 1
SAVE_SLOT test-{name} 70
WAIT_SERVICES save 30000 70
""")
    restored = run("restore" if name == "patrol" else name + "-restore", entity, 111,
                   f"""LOAD_SLOT test-{name} 0
WAIT_SERVICES save 30000 0
EXPECT_SCENE Scenes/Patrol.judas 1
""")
    require(restored == patrol[70:], f"{name} restore diverged")
    return patrol


if args.platforms:
    rotation = run("rotation", 4604, 180, "")
    for tick, row in enumerate(rotation, 1):
        direction = (math.cos(tick / 30), math.sin(tick / 30), 0)
        require(math.dist(row[7:10], direction) < 2e-6, f"incorrect rotated vector at tick {tick}")
    print("PASS Audio Lab axis and rotate, boolean default and numeric override", flush=True)
    slide = replay("slide", 200)
    spin = replay("spin", 201)
    # The platform moves on its local X axis and spins around local Z.
    # Derive the basis from the original authored quaternion.
    w, x, y, z = .95079637, .08280194, .16560388, .2484058
    right = (1-2*(y*y+z*z), 2*(x*y+w*z), 2*(x*z-w*y))
    up = (2*(x*y-w*z), 1-2*(x*x+z*z), 2*(y*z+w*x))
    capsule = run("capsule", 1, 24, """ACTION jump 1 0 1
WAIT_SERVICES scene 30000 0
EXPECT_SCENE Scenes/Patrol.judas 1
""")
    nx, nz = 2*(x*z+w*y), 1-2*(x*x+y*y)
    for row in capsule[1:]:
        require(math.dist(row[7:10], (6*nz, 0, -6*nx)) < 1e-5, f"unexpected capsule velocity {row}")
    print("PASS planar capsule and box snapshots, vertex and normal reads")
    angle = 0
    for tick in range(1, 181):
        angle += .14 * math.cos(.6*tick/60) / 60
        speed = 1.2 * math.cos(.7*tick/60)
        expected_up = [u*math.cos(angle) - r*math.sin(angle) for u, r in zip(up, right)]
        require(math.dist(slide[tick][7:10], [r*speed for r in right]) < 5e-6, f"slide speed {tick}")
        require(math.dist(slide[tick][3:6], up) < 5e-6, f"unexpected slide rotation {tick}")
        require(math.dist(spin[tick][3:6], expected_up) < 2e-5, f"spin orientation {tick}")
        require(math.dist(spin[tick][:3], spin[0][:3]) < 2e-6, f"unexpected spin translation {tick}")
    print("PASS tilted slide and spin, scene transition and two fresh-process restores")
else:
    patrol = replay("patrol", 673)
    for tick, row in enumerate(patrol[1:], 1):
        require(abs(row[7] - 1.5 * math.cos(tick/60)) < 2e-6, f"incorrect patrol speed at tick {tick}")
    require(patrol[90][0] > 1.4 and patrol[-1][0] < .25, "patrol did not turn")
    print("PASS scene transition, 180 patrol ticks, fresh process restore and 110 further ticks")
