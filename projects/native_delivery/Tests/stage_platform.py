"""Stage a Delivery export with the original Audio Lab maths and Workshop supports."""
from pathlib import Path
import argparse
import shutil
import subprocess
import sys

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("destination", type=Path)
game = parser.parse_args().destination.resolve()
tests = Path(__file__).resolve().parent
projects = tests.parents[1]
workshop = projects / "sprite_animation_workshop"
subprocess.run([sys.executable, tests / "stage_queries.py", game], check=True)
assets = game / "Assets"
for script in (workshop / "Assets/platform.js", projects / "audio_lab/Assets/scripts/math.js"):
    shutil.copyfile(script, assets / script.name)
    shutil.copyfile(str(script) + ".judasmeta", assets / (script.name + ".judasmeta"))
shutil.copyfile(tests / "rotation.js", assets / "rotation.js")
key = "a672f7fc8a33b2046319b13975976520"
(assets / "rotation.js.judasmeta").write_text(
    f'JudasAssetMeta 1\nid "{key}"\ntype script\nsource "Assets/rotation.js"\n')

# The supports share a tilted plane. Keep the original scripts, properties,
# transforms and colliders, leaving the workshop's artwork out of this test.
source = (workshop / "Scenes/rotated.judas").read_text()
patrol = game / "Scenes/Patrol.judas"
header = patrol.read_text().split("\nend\n", 1)[0]
probe = "bfda878bba5e453cbba195372c646969"
shutil.copyfile(tests / "planar.js", assets / "planar.js")
(assets / "planar.js.judasmeta").write_text(
    f'JudasAssetMeta 1\nid "{probe}"\ntype script\nsource "Assets/planar.js"\n')
with patrol.open("w") as out:
    out.write(header + "\nend\n")
    for entity in (200, 201, 1):
        body = source[source.index(f'object {entity} "'):].split("\nend\n", 1)[0]
        if entity == 1:
            # Keep the Workshop player collider, with an isolated observer slot.
            body = body[:body.index("  script.0.asset")] + (
                f'  script.0.asset "{probe}"\n  script.0.enabled true\n  script.0.properties "{{}}"\n'
            ) + body[body.index("  position "):]
        out.write("\n" + "\n".join(line for line in body.splitlines()
                                   if not line.startswith("  render")) + "\nend\n")

with (game / "Scenes/Delivery.judas").open("a") as scene:
    scene.write(f"""
object 4604 "Rotation observer"
  scripts 1
  script.0.id 1
  script.0.asset "{key}"
  script.0.enabled true
  script.0.properties "{{\\"rate\\":2}}"
  body dynamic box
  body.half-extents .1 .1 .1
  body.radius .5
  body.mass 1
  body.friction 0
  body.restitution 0
  body.initial-velocity 0 0 0
  body.managed false
  body.compound-count 0
  position 70 30 0
  rotation 1 0 0 0
  scale 1 1 1
end
""")
