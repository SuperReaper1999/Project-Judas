"""Compare Developer Lab's unchanged deliberate fault across exported players."""
from pathlib import Path
import os
import subprocess
import sys
from tempfile import mkdtemp
from compiled_matrix import digest
from player_trace import require

def run(parent, launcher, native):
    root = Path(mkdtemp(prefix="native-" if native else "mixed-", dir=parent))
    print(root, flush=True)
    route = root / "route.txt"
    route.write_text(f"""FRAMES 100
FRAME_SECONDS 0.016666667
ENTITY 30
ACTION repair_test 1 24 25
EXPECT_SCRIPT_FAULT 24 66 30 1 update "Calibration gain must be positive"
ACTION pause 1 38 39
EXPECT_PAUSED 1 42
ACTION pause 1 49 50
EXPECT_PAUSED 0 53
RELOAD_SCENE 65
SCREENSHOT 20 {root}/before.png
SCREENSHOT 34 {root}/fault.png
SCREENSHOT 42 {root}/pause.png
SCREENSHOT 90 {root}/after.png
""")
    env = dict(os.environ, JUDAS_TEST_SCRIPT=str(route), JUDAS_WINDOW_SIZE="1280x720",
               XDG_DATA_HOME=str(root/"data"), JUDAS_METADATA_TRACE="1")
    for key in ("JUDAS_FORBID_QUICKJS","JUDAS_NATIVE_ONLY","JUDAS_DISABLE_FIXED"):
        env.pop(key,None)
    if native:
        env.update(JUDAS_FORBID_QUICKJS="1",JUDAS_NATIVE_ONLY="1")
    else:
        env.update(JUDAS_DISABLE_FIXED="1")
    if "JUDAS_TRACE_BINDINGS" in env:
        (root/"fault.sha256").write_text(digest(launcher.parent/"Impact/judas")+"\n")
    trace = "fault.trace" if "JUDAS_TRACE_BINDINGS" in env else "trace"
    with (root/"out").open("w") as out, (root/trace).open("w") as err:
        subprocess.run([launcher], cwd=launcher.parent, env=env, stdout=out, stderr=err,
                       timeout=90, check=True)
    log = (root/"out").read_text()
    rows = [line for line in log.splitlines() if line.split(",")[0].isdigit()]
    require(len(rows) == 100 and log.count("JS: Worker started") == 2, "missing frames or Worker starts")
    require("JSON-contexts=" in log and ("JSON-contexts=0" in log) == native, "wrong metadata runtime")
    x = [float(row.split(",")[2]) for row in rows]
    require(x[20] > x[5] and len(set(x[26:65])) == 1 and x[90] > x[70], "motion across fault or reset")
    require(log.count("JS: Worker retired") == 1, "wrong Worker retirement count")
    shots = {name: (root / (name+".png")).read_bytes() for name in ("before","fault","pause","after")}
    require(len(set(shots.values())) == 4, "missing distinct screenshots")
    return rows, shots

if __name__ == "__main__":
    evidence, strict, *reference = [Path(p).resolve() for p in sys.argv[1:]]
    rows, shots = run(evidence,strict,True)
    if reference:
        other, expected = run(evidence,reference[0],False)
        for i,(a,b) in enumerate(zip(rows,other)):
            require(a == b, (i,a,b))
        for name, image in shots.items():
            require(image == expected[name], name + " screenshot differs")
        print("PASS 100 matching frames and four matching screenshots including fault, pause, resume and reload")
