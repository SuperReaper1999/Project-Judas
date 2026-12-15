"""Compare unchanged 2D controllers through the exported Vulkan launchers."""
from pathlib import Path
import sys
import tempfile

from player_trace import require, run_trace
from stage_controllers import controllers, projects

output, native, source = sys.argv[1:]
reference = None
for player in (native, source):
    launcher = Path(player).resolve(strict=True)
    root = Path(tempfile.mkdtemp(prefix="controllers-", dir=output))
    print(root, flush=True)
    for name, source in controllers.items():
        package = launcher.parent / "Impact"
        require((projects/source).read_bytes() == (package/"Assets"/(name+".js")).read_bytes(), source)
        scene = Path("Scenes") / (name+".judas")
        require((Path(output)/"game"/scene).read_bytes() == (package/scene).read_bytes(), str(scene))
        action = "platformer" if name == "moving" else name
        change = "" if name == "main" else f"ACTION {action} 1 0 1\nWAIT_SERVICES scene 30000 1\n"
        trace = run_trace(launcher, root, reference, name, 1, 150, change + f"""EXPECT_SCENE {scene} 2
AXIS move_x 1 45 70
AXIS move_x -1 90 120
AXIS move_y 1 45 70
ACTION jump 1 55 56
SCREENSHOT 65 {root}/{name}-right.png
SCREENSHOT 110 {root}/{name}-left.png
""")
        require(trace[52][7] > 2 and trace[105][7] < -2, name+" did not reverse")
        if name == "topdown":
            require(abs(trace[52][8]-2**1.5) < 1e-4 and abs(trace[149][8]) < 1e-4, "diagonal movement")
        else:
            require(trace[58][8] > 5 and abs(trace[149][8]) < .2, name+" jump or landing")
        if name == "rotated":
            require(abs(trace[52][9]) > 1, "expected movement along tilted plane")
        if name == "moving":
            require(1 < trace[40][7] < 1.2 and trace[52][7] > 4.8, "missing support velocity")
        print(name, "150 frames passed", flush=True)
        if reference:
            for side in ("right","left"):
                image = name+"-"+side+".png"
                require((root/image).read_bytes() == (reference/image).read_bytes(), image+" differs")
    reference = root
