"""Stage a test export. Reuse Beacon Grove's actual patrol and planar sensor."""
import argparse
from pathlib import Path
import shutil
import secrets

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("destination", type=Path)
game = parser.parse_args().destination.resolve()
delivery = Path(__file__).resolve().parents[1]
grove = delivery.parent / "beacon_grove"
game.mkdir()
for directory in ("Assets", "Scenes"):
    shutil.copytree(delivery / directory, game / directory)
classification = next(line for line in next(grove.glob("*.judasproj")).read_text().splitlines()
                      if line.startswith("classification "))
settings = (delivery / "Delivery.judasproj").read_text().splitlines()
settings = [line for line in settings if not line.startswith(("classification ", "save-identity "))]
(game / "Delivery.judasproj").write_text("\n".join(
    settings + [f'save-identity "{secrets.token_hex(32)}"', classification]) + "\n")
for source, key in ((grove / "Assets/patrol.js", "1d25c895d46120cedb2686b195562b27"),
                    (delivery / "Tests/queries.js", "df0ee41a5da343868d68226ffeba958a")):
    shutil.copyfile(source, game / "Assets" / source.name)
    (game / "Assets" / (source.name + ".judasmeta")).write_text(
        f'JudasAssetMeta 1\nid "{key}"\ntype script\nsource "Assets/{source.name}"\n')
grove_scene = (grove / "Scenes/main.judas").read_text()
patrol = grove_scene[grove_scene.index('object 673 "'):].split("\nend\n", 1)[0]
# Planar and spatial bodies need separate worlds. Keep the original
# planar sensor and script and omit the sprite and texture dependency.
header = (game / "Scenes/Delivery.judas").read_text().split("\nend\n", 1)[0]
sensor = "\n".join(line for line in patrol.splitlines() if not line.startswith("  render"))
(game / "Scenes/Patrol.judas").write_text(header.replace('"Delivery"', '"Patrol"') +
                                         "\nend\n\n" + sensor + "\nend\n")
with (game / "Scenes/Delivery.judas").open("a") as scene:
    scene.write("""
object 4600 "Query observer"
  scripts 1
  script.0.id 1
  script.0.asset "df0ee41a5da343868d68226ffeba958a"
  script.0.enabled true
  script.0.properties "{}"
  body dynamic box
  body.half-extents .1 .1 .1
  body.radius .5
  body.mass 1
  body.friction 0
  body.restitution 0
  body.initial-velocity 0 0 0
  body.managed false
  body.compound-count 0
  position 60 30 0
  rotation 1 0 0 0
  scale 1 1 1
end

object 4601 "Sensor"
  tags 8
  body static box
  body.sensor true
  body.half-extents 1 1 1
  body.radius .5
  body.mass 1
  body.friction 0
  body.restitution 0
  body.initial-velocity 0 0 0
  body.managed false
  body.compound-count 0
  position 60 30 -4
  rotation 1 0 0 0
  scale 1 1 1
end

object 4603 "Local gravity"
  position 60 30 -10
  rotation 1 0 0 0
  scale 1 1 1
  gravity uniform 9.81
  gravity.region sphere 2
end

object 4602 "Spatial target"
  body static box
  body.half-extents 1 1 1
  body.radius .5
  body.mass 1
  body.friction 0
  body.restitution 0
  body.initial-velocity 0 0 0
  body.managed false
  body.compound-count 0
  position 60 30 -10
  rotation 1 0 0 0
  scale 1 1 1
end
""")
