"""Run the documentation's own public API discovery example in both players."""
from pathlib import Path
import json
import shutil
import subprocess
import sys
from tempfile import TemporaryDirectory, mkdtemp
from compiled_matrix import REPO, HERE
from player_trace import require, run_trace
from prove_authored import make_fixture

PROBE = """import Surface from './motor.js';
import {console, Entity, profiler} from 'judas';

class Score {
    static units = 'm';
    total = 3;
    twice = () => this.total * 2;
}
class Meter extends Score {
    initial = this.twice();
    constructor() { super(); this.total += 1; }
}
export default class {
    state = {calls:0};
    start() {
        const test = new Surface();
        test.start();
        const meter = new Meter();
        const errors = [];
        try { new Entity('0').transform; }
        catch (e) { errors.push(e instanceof ReferenceError && e instanceof Error, e.name); }
        try { profiler.counter("bad", NaN); }
        catch (e) { errors.push(e instanceof TypeError && !(e instanceof RangeError), e.name); }
        try { JSON.parse('{'); }
        catch (e) { errors.push(e instanceof SyntaxError, e.name); }
        try { throw "plain"; }
        catch (e) { errors.push(e); }
        const fields = [Meter.units, meter.initial, meter.twice(), ++this.state.calls];
        console.log('SURFACE ' + JSON.stringify({names:test.state.surface,errors,fields}));
    }
}
"""


def run(build, launcher, scratch, evidence):
    with TemporaryDirectory(dir=scratch, prefix="public-api-") as tmp:
        work = Path(tmp)
        project = make_fixture(work / "project")
        shutil.copyfile(REPO / "docs/judasjs/examples/surface.js", project.parent / "Assets/motor.js")
        (project.parent / "Assets/player.js").write_text(PROBE)
        previous = None
        observations = []
        for mode in ("native", "mixed"):
            root = Path(mkdtemp(prefix="surface-"+mode+"-", dir=evidence))
            print(root, flush=True)
            stage = work / mode
            stage.mkdir()
            shutil.copy2(launcher, stage / "PlayVulkan.sh")
            cmd = [build / "judas_export", "--"+mode, project, stage / "Impact"]
            with (root / "build.log").open("w") as out:
                subprocess.run(cmd, check=True, timeout=1200, stdout=out, stderr=subprocess.STDOUT)
                if mode == "native":
                    subprocess.run([sys.executable, HERE / "audit_link.py", "--desktop", build, stage / "Impact/judas"],
                                   check=True, timeout=120, stdout=out, stderr=subprocess.STDOUT)
            run_trace(stage / "PlayVulkan.sh", root, previous, "api", 13, 36,
                      "RELOAD_SCENE 15\nWAIT_SERVICES scene 30000 15\n")
            samples = [json.loads(line.split("SURFACE ", 1)[1]) for line in (root / "api.log").read_text().splitlines()
                       if line.startswith("JS: SURFACE ")]
            require(len(samples) == 2 and samples[0] == samples[1], f"{mode} API changed across reload")
            observations.append(samples[0])
            previous = root
        native, mixed = observations
        for field in ("errors", "fields"):
            require(native[field] == mixed[field], f"{field} {native[field]} vs {mixed[field]}")
        require(native["errors"] == [True, "ReferenceError", True, "TypeError", True, "SyntaxError", "plain"],
                "unexpected error types")
        require(native["fields"] == ["m", 6, 8, 1], "incorrect static, inherited or instance fields")
        left, right = map(lambda v: set(v["names"]), observations)
        require(left == right, f"missing {sorted(right - left)[:20]}, extra {sorted(left - right)[:20]}")
        require(left and native == mixed, "public names differ in order or content")
        print(f"PASS {len(left)} reflected names, typed exceptions, class fields and reload")


if __name__ == "__main__":
    run(*(Path(p).resolve() for p in sys.argv[1:]))
