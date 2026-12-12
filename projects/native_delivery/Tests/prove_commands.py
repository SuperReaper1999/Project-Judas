"""Compare generated body commands on the same exported scene and scripts."""
from pathlib import Path
import sys
import tempfile

from player_trace import require, run_trace

output, native, mixed, *names = sys.argv[1:]
game = Path(output) / "game"
reference = None
require(bool(names), "no command fixtures")
for player in (native, mixed):
    launcher = Path(player).resolve(strict=True)
    root = Path(tempfile.mkdtemp(prefix="commands-", dir=output))
    print(root, flush=True)
    for asset in ["Scenes/Delivery.judas", *(f"Assets/{name}.js" for name in names)]:
        require((game / asset).read_bytes() == (launcher.parent / "Impact" / asset).read_bytes(),
                f"changed export {asset}")
    for i, name in enumerate(names):
        trace = run_trace(launcher, root, reference, name, 4003+i, 36, "")
        # Gravity alone cannot tilt the box or change its horizontal speed.
        require(any(max(abs(row[field]) for row in trace) > 0.001 for field in (3, 7)),
                f"{name} had no effect")
        if reference:
            print(f"PASS {name} matched all {len(trace)} frames")
    reference = root
