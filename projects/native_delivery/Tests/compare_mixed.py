"""Export a QuickJS control using the same functions and compare gameplay rows."""
import argparse
import os
from pathlib import Path
import shutil
import subprocess
import tempfile

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("build", type=Path, help="Build containing a mixed judas and matching exporter")
parser.add_argument("evidence", type=Path, help="Native prove.py evidence directory")
parser.add_argument("launcher", type=Path, help="Carnage launcher that executes ./Impact/judas")
parser.add_argument("scratch", type=Path, help="Existing directory for the temporary reference export")
args = parser.parse_args()
root = args.evidence.resolve()
project = Path(__file__).resolve().parents[1]

def rows(path):
    return [line for line in path.read_text().splitlines() if line.split(",")[0].isdigit()]


with tempfile.TemporaryDirectory(dir=args.scratch.resolve()) as tmp:
    stage = Path(tmp)
    game = stage / "Game"
    shutil.copytree(project, game)
    subprocess.run([args.build / "judas_export", game / "Delivery.judasproj",
                    stage / "Impact", (args.build / "judas").resolve()], check=True)
    for source in (project / "Assets").glob("*.js"):
        if (stage / "Impact/Assets" / source.name).read_bytes() != source.read_bytes():
            raise RuntimeError(f"mixed export changed {source.name}")
    launcher = shutil.copy2(args.launcher, stage / "PlayVulkan.sh")
    for name, count in (("save", 86), ("load", 232), ("control", 285), ("input", 285), ("menu", 80), ("cadence", 20)):
        route = root / f"mixed-{name}.txt"
        route.write_text((root / f"{name}.txt").read_text().replace(
            f" {root}/{name}-", f" {root}/mixed-{name}-"))
        env = dict(os.environ, JUDAS_TEST_SCRIPT=str(route), JUDAS_WINDOW_SIZE="1280x720",
                   XDG_DATA_HOME=str(stage / "data"), JUDAS_DISABLE_FIXED="1")
        for key in ("JUDAS_NATIVE_ONLY", "JUDAS_FORBID_QUICKJS"):
            env.pop(key, None)
        log = root / f"mixed-{name}.log"
        with log.open("w") as out:
            subprocess.run([launcher], cwd=stage, env=env, stdout=out, stderr=subprocess.STDOUT,
                           timeout=120, check=True)
        expected, actual = rows(root / f"{name}.log"), rows(log)
        if len(expected) != count or len(actual) != count:
            raise RuntimeError(f"{name}: expected {count} frames, got {len(expected)}, {len(actual)}")
        for i, (a, b) in enumerate(zip(expected, actual)):
            if a != b:
                raise RuntimeError(f"{name} frame {i}: native {a} vs mixed {b}")
        for image in root.glob(f"{name}-*.png"):
            if image.read_bytes() != (root / ("mixed-" + image.name)).read_bytes():
                raise RuntimeError(f"image mismatch at {image.name}")
        print("PASS", name, count, "matching frames")
