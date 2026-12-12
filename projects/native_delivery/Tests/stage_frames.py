"""Isolate a single moving parcel to test all three clocks."""
import argparse
from pathlib import Path
import secrets
import shutil

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("destination", type=Path)
game = parser.parse_args().destination.resolve()
tests = Path(__file__).resolve().parent
base = tests.parent
game.mkdir()
(game / "Assets").mkdir()
(game / "Scenes").mkdir()
project = (base / "Delivery.judasproj").read_text().splitlines()
settings = [line for line in project if not line.startswith("save-identity ")]
(game / "Delivery.judasproj").write_text("\n".join(settings + [f'save-identity "{secrets.token_hex(32)}"']) + "\n")
shutil.copyfile(tests / "frames.js", game / "Assets/frames.js")
key = "de1041537d3e486cba2e8d7facaa56bf"
(game / "Assets/frames.js.judasmeta").write_text(
    f'JudasAssetMeta 1\nid "{key}"\ntype script\nsource "Assets/frames.js"\n')
spin = "faa563ae56b04203a4e9a28179348672"
shutil.copyfile(tests / "spin.js", game / "Assets/spin.js")
(game / "Assets/spin.js.judasmeta").write_text(
    f'JudasAssetMeta 1\nid "{spin}"\ntype script\nsource "Assets/spin.js"\n')
source = (base / "Scenes/Delivery.judas").read_text()
header = source.split("\nend\n", 1)[0]
parcel = source[source.index('object 4003 "'):].split("  scripts ", 1)[0]
(game / "Scenes/Delivery.judas").write_text(header + "\nend\n\n" + parcel + f"""  scripts 2
  script.0.id 1
  script.0.asset "{key}"
  script.0.enabled true
  script.0.properties "{{}}"
  script.1.id 2
  script.1.asset "{spin}"
  script.1.enabled true
  script.1.properties "{{}}"
  position 0 0 0
  rotation 1 0 0 0
  scale 1 1 1
end
""")
