"""Build a disposable project with the original 2D controls and real moving bodies."""
import argparse
from pathlib import Path
import shutil
import secrets

args = argparse.ArgumentParser(description=__doc__)
args.add_argument("destination", type=Path)
game = args.parse_args().destination.resolve()
delivery = Path(__file__).resolve().parents[1]
workshop = delivery.parent / "2d_traversal_workshop"
game.mkdir()  # Never replace another project.
for directory in ("Assets", "Scenes"):
    shutil.copytree(delivery / directory, game / directory)
for name in ("controls.js", "hud.judasui"):
    shutil.copyfile(workshop / "Assets" / name, game / "Assets" / name)
    sidecar = Path("Assets") / (name + ".judasmeta")
    meta = (workshop / sidecar).read_text().split('source "')[0]
    (game / sidecar).write_text(meta + f'source "Assets/{name}"\n')
settings = (delivery / "Delivery.judasproj").read_text().splitlines()
controls = next(line for line in next(workshop.glob("*.judasproj")).read_text().splitlines()
                if line.startswith("input-map "))
settings = [line for line in settings if not line.startswith(("input-map ", "save-identity "))]
(game / "Delivery.judasproj").write_text("\n".join(
    settings + [f'save-identity "{secrets.token_hex(32)}"', controls]) + "\n")
with (game / "Scenes/Delivery.judas").open("a") as scene:
    scene.write("""
object 4700 "Traversal controls"
  ui.asset "44e6ab66e42d1e294f8b98d858ffb156"
  ui.name "sprite_help"
  ui.enabled true
  scripts 1
  script.0.id 1
  script.0.asset "823616ac3fbf8597e420788b0a9dbff8"
  script.0.enabled true
  script.0.properties "{}"
  position 0 0 0
  rotation 1 0 0 0
  scale 1 1 1
end
""")
