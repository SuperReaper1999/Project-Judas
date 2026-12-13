"""Independent authorship checks. A temporary project borrows only the Lab's scene and asset IDs."""
from pathlib import Path
from tempfile import TemporaryDirectory, mkdtemp
import hashlib
import json
import os
import shutil
import subprocess
import sys
from player_trace import require, run_trace

SOURCE = Path(__file__).resolve().parents[2] / "browser_player_lab"

MODULE = """export let count = 0;
export function add(value) { count += value; }
export default class Counter {
    constructor(value) { this.value = value; }
    get twice() { return this.value * 2; }
    set twice(n) { this.value = n / 2; }
    update(step = 1) { this.value += step; }
}
"""

CONTROLLER = """import Counter, {add, count} from './motor.js';
import {console} from 'judas';
class Child extends Counter {
    constructor(n) { super(n); this.label = '🟢'; }
    update(step) { super.update(step); add(this.twice); }
}
export default class {
    constructor({entity}) { this.entity = entity; this.state = {tick:0}; }
    start() {
        const child = new Child(1);
        child.twice = 8;
        child.update(3);
        const points = Array.from({length:4}, (_,i)=>({i,x:i*2}));
        const scores = new Map(points.map(({i,x})=>[i,x]));
        const chosen = [...scores.values()].filter(x=>x>0).sort((a,b)=>b-a);
        const counters = [];
        for (let i=0;i<3;++i) counters.push(()=>i);
        const labels = [];
        for (const p of points) labels.push(()=>p.x);
        const data = new Float64Array([1.25, 2, 3, 4]);
        const alias = new Float64Array(data.buffer, data.BYTES_PER_ELEMENT, 2);
        alias.set(data.subarray(0, 2));
        const snapshot = data.slice();
        alias.fill(9);
        const ids = new BigUint64Array([0n, BigInt("18446744073709551615")]);
        const clamped = new Uint8ClampedArray([-1,0.5,1.5,256]);
        let token = 0;
        try { throw new Error("example"); }
        catch (e) { if (e.message === "example") token = 7; }
        finally { token += 2; }
        const text = 'é🟢ß';
        const pattern = /[a-z]+-(\\d+)/g;
        const replaced = 'aa-12 bb-34'.replace(pattern, (_, n) => 'x' + n);
        const cursor = points.entries();
        const head = cursor.next().value[1].x;
        const rest = [...cursor].map(([n, p]) => n + p.x);
        const marker = {user:"untrusted text\\\" } #include <none> //", label:child.label};
        console.log('AUTHOR '+JSON.stringify({count,token,chosen,marker,
            text:[text.length, [...text].length, text.codePointAt(1), text.slice(1,3), text.toUpperCase()],
            replaced, head, rest, data:[...data], snapshot:[...snapshot], clamped:[...clamped],
            id:String(ids[1]), view:ArrayBuffer.isView(alias), timer:performance.now() >= 0,
            values:counters.map(f=>f()), labels:labels.map(f=>f()),
            total:chosen.reduce((v,x)=>v+x,0), optional:points[8]?.x ?? -1}));
    }
    fixedUpdate() {
        const tick = ++this.state.tick;
        if (tick === 2) {
            this.callbacks = [];
            this.update = function() {
                this.callbacks.push('own');
                delete this.update;
                const proto = Object.getPrototypeOf(this);
                Object.defineProperty(proto,'update',{configurable:true,get(){
                    this.callbacks.push('get');
                    delete proto.update;
                    return () => this.callbacks.push('inherited');
                }});
            };
        }
        if (tick === 6) console.log('DYNAMIC '+this.callbacks.join(','));
        if (tick === 4) {
            add(1);
            console.log('TICK '+count);
        }
    }
}
"""


def make_fixture(path):
    shutil.copytree(SOURCE, path, ignore=shutil.ignore_patterns("Saves", ".cache"))
    (path / "Assets/motor.js").write_text(MODULE)
    (path / "Assets/player.js").write_text(CONTROLLER)
    return path / "Browser_Player_Lab.judasproj"


def authored(exporter, launcher, scratch, evidence):
    with TemporaryDirectory(dir=scratch, prefix="authorship-") as d:
        work = Path(d)
        project = make_fixture(work / "game with spaces")
        views = []
        for mode in ("native", "mixed"):
            stage = work / mode
            stage.mkdir()
            shutil.copy2(launcher, stage / "PlayVulkan.sh")
            cmd = [exporter] + (["--mixed"] if mode == "mixed" else []) + [project, stage / "Impact"]
            subprocess.run(cmd, check=True, timeout=1200)
            root = Path(mkdtemp(prefix="authored-"+mode+"-", dir=evidence))
            print(root, flush=True)
            run_trace(stage / "PlayVulkan.sh", root, views[0][0] if views else None,
                      "result", 13, 36, "RELOAD_SCENE 15\nWAIT_SERVICES scene 30000 15\n")
            lines = (root / "result.log").read_text().splitlines()
            authors = [json.loads(line.split("AUTHOR ", 1)[1]) for line in lines if line.startswith("JS: AUTHOR ")]
            require(len(authors) == 2 and authors[0] == authors[1] and lines.count("JS: TICK 15") == 2,
                    "module or instance lifecycle differs across reload")
            require(lines.count("JS: DYNAMIC own,get,inherited") == 2,
                    "added, replaced or deleted callbacks differed across reload")
            views.append((root, authors))
        require(views[0][1] == views[1][1], f"author observations {views[0][1][0]} vs {views[1][1][0]}")
        result = views[0][1][0]
        require(result["values"] == [0, 1, 2] and result["labels"] == [0, 2, 4, 6] and result["count"] == 14 and
                result["chosen"] == [6, 4, 2] and result["token"] == 9 and result["total"] == 12 and
                result["optional"] == -1, "incorrect authored output")
        require(result["data"] == [1.25, 9, 9, 4] and result["snapshot"] == [1.25, 1.25, 2, 4] and
                result["clamped"] == [0, 0, 2, 255] and result["view"] and result["timer"] and
                result["id"] == "18446744073709551615", "typed array views, integer data or timing differs")
        require(result["text"] == [4, 3, 128994, "🟢", "É🟢SS"] and result["replaced"] == "x12 x34" and
                result["head"] == 0 and result["rest"] == [3, 6, 9], "text or iterator operations differ")
        package = work / "native/Impact"
        before = hashlib.sha256((package / "judas").read_bytes()).digest()
        for old, new, issue in [
            ("    start() {", "    async start() {", "asynchronous"),
            ("const child = new Child(1);", "globalThis.__judas('bad');", "private engine global"),
            ("const child = new Child(1);", "eval('1');", "unknown binding eval"),
            ("console.log('TICK '+count);", "console.nonexistent(count);", "unknown engine member"),
            ("child.twice = 8;", "child = new Child(3);", "assignment to constant"),
        ]:
            require(old in CONTROLLER, "missing negative mutation")
            (project.parent / "Assets/player.js").write_text(CONTROLLER.replace(old, new))
            attempt = subprocess.run([exporter, "--native", project, package], capture_output=True, text=True, timeout=180)
            require(attempt.returncode and "player.js:" in attempt.stderr and issue in attempt.stderr, attempt.stderr)
            require(before == hashlib.sha256((package / "judas").read_bytes()).digest(), "failed export replaced player")
        # Change only the disposable export. The native player must reject
        # a stale helper even when all opt-in runtime guards are absent.
        with (package / "Assets/motor.js").open("a") as helper:
            helper.write("\n// Edited after linking\n")
        root = views[0][0]
        route = root / "stale.txt"
        route.write_text("FRAMES 2\nFRAME_SECONDS 0.016666667\n")
        env = dict(os.environ, XDG_DATA_HOME=str(root / "user"), JUDAS_TEST_SCRIPT=str(route))
        for key in ("JUDAS_NATIVE_ONLY", "JUDAS_FORBID_QUICKJS", "JUDAS_DISABLE_FIXED", "JUDAS_ENGINE_ROOT"):
            env.pop(key, None)
        stale = subprocess.run([work / "native/PlayVulkan.sh"], cwd=work / "native", timeout=90, env=env,
                               capture_output=True, text=True)
        report = stale.stderr + stale.stdout
        (root / "stale.log").write_text(report)
        require(stale.returncode != 0 and "native-only: script changed since export Assets/motor.js" in report,
                "stale package did not fail at its mismatched script")
    print("PASS independent authoring, two lifecycle sequences, diagnostics, package preservation and stale rejection")


if __name__ == "__main__":
    authored(*[Path(s).resolve() for s in sys.argv[1:]])
