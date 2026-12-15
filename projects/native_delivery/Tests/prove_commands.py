"""Compare generated body commands on the same exported scene and scripts."""
import math
from pathlib import Path
import sys
import tempfile

from player_trace import require, run_trace

output, native, source, *names = sys.argv[1:]
game = Path(output) / "game"
reference = None
require(bool(names), "no command fixtures")
for player in (native, source):
    launcher = Path(player).resolve(strict=True)
    root = Path(tempfile.mkdtemp(prefix="commands-", dir=output))
    print(root, flush=True)
    for asset in ["Scenes/Delivery.judas", *(p.relative_to(game) for p in (game / "Assets").glob("*.js"))]:
        require((game / asset).read_bytes() == (launcher.parent / "Impact" / asset).read_bytes(),
                f"changed export {asset}")
    for i, name in enumerate(names):
        trace = run_trace(launcher, root, reference, name, 4003+i, 36, "")
        # Gravity alone cannot tilt the box or change its horizontal speed.
        require(any(max(abs(row[field]) for row in trace) > 0.001 for field in (3, 7)),
                f"{name} had no effect")
        if name == "flow":
            require(3 < trace[5][7] < 4 and 150 < trace[16][7] < 180 and abs(trace[30][7]+5.9) < 1e-5,
                    "unexpected branch, iteration or imported data result")
            require(abs(trace[5][8] - 3*math.sin(1)) < 1e-5 and abs(trace[16][8] + 5*math.sin(1)) < 1e-5,
                    "unexpected local assignment or shared calibration result")
        if reference:
            print(f"PASS {name} matched all {len(trace)} frames")
    reference = root
