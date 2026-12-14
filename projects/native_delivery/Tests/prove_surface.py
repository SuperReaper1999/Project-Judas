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
import {console, Entity, profiler, ui, UIDocument, signals, physics} from 'judas';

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
        const conversions = [];
        function capture(name, run) {
            try { conversions.push([name, run()]); }
            catch(e) { conversions.push([name, e.name]); }
        }
        const value = (label, result) => ({
            [Symbol.toPrimitive](hint) {
                conversions.push([label, hint]);
                return result;
            }
        });
        const counter = n => {profiler.counter('coerce', n); return true;};
        capture('counter', () => {
            profiler.counter('coerce', value('count', 3), value('mode', 'latest'));
            return true;
        });
        capture('boxed', () => counter(new Number(17)));
        capture('valueOf', () => counter({
            valueOf() { conversions.push('number first'); return {}; },
            toString() { conversions.push('number next'); return '4'; }
        }));
        capture('throws', () => counter({valueOf(){conversions.push('throw');throw 'bad';}}));
        capture('invalid', () => counter(value('object', {})));
        capture('symbol', () => counter(Symbol('counter')));
        capture('bigint', () => counter(1n));
        const name='browser_player', doc=ui.get(name);
        capture('document', () => ui.get(value('lookup', name)).handle === doc.handle);
        capture('fallback', () => ui.get({
            toString() { conversions.push('string first'); return {}; },
            valueOf() { conversions.push('string next'); return name; }
        }).handle === doc.handle);
        capture('nested', () => ui.get({
            toString() { counter(2); conversions.push('inside'); return name; }
        }).handle === doc.handle);
        capture('handle', () => new UIDocument(value('uint', doc.handle+4294967296)).visible === doc.visible);
        capture('entity', () => {
            const owner=new Entity('13');
            owner.id=value('id', '13');
            return owner.valid;
        });
        capture('embedded NUL', () => new Entity('13'+String.fromCharCode(0)+'7').valid);
        const position = {x:12,y:8,z:6};
        const query = pose => Array.isArray(physics.overlapShape({kind:'sphere',radius:1},pose).hits);
        capture('pose', () => query({position}));
        capture('pose ownKeys', () => query(new Proxy({position}, {
            ownKeys(){throw new RangeError('bad keys');}
        })));
        capture('pose descriptor', () => query(new Proxy({position}, {
            getOwnPropertyDescriptor(){throw new RangeError('bad descriptor');}
        })));
        capture('pose after failure', () => query(new Proxy({position}, {})));
        const emit = payload => signals.emit('yard.contact',payload).recipients;
        capture('contact', () => emit({point:position,v:position,closing:5,normalImpulse:200}));
        capture('dense', () => emit([1,2,3]));
        capture('sparse', () => emit([1,,3]));
        capture('symbol key', () => emit({[Symbol('private')]:1}));
        capture('accessor', () => emit({get point(){conversions.push('unexpected read');return 1;}}));
        capture('after failure', () => counter(4));
        const fields = [Meter.units, meter.initial, meter.twice(), ++this.state.calls];
        console.log('SURFACE ' + JSON.stringify({names:test.state.surface,errors,fields,conversions}));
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
        for field in ("errors", "fields", "conversions"):
            require(native[field] == mixed[field], f"{field} {native[field]} vs {mixed[field]}")
        require(native["errors"] == [True, "ReferenceError", True, "TypeError", True, "SyntaxError", "plain"],
                "unexpected error types")
        require(native["fields"] == ["m", 6, 8, 1], "incorrect static, inherited or instance fields")
        expected = [
            ["count", "number"], ["mode", "string"], ["counter", True], ["boxed", True],
            "number first", "number next", ["valueOf", True], "throw", ["throws", "TypeError"],
            ["object", "number"], ["invalid", "TypeError"], ["symbol", "TypeError"],
            ["bigint", "TypeError"], ["lookup", "string"], ["document", True],
            "string first", "string next", ["fallback", True], "inside", ["nested", True],
            ["uint", "number"], ["handle", True], ["id", "string"], ["entity", True],
            ["embedded NUL", False], ["pose", True], ["pose ownKeys", "TypeError"],
            ["pose descriptor", "TypeError"], ["pose after failure", True],
            ["contact", 0], ["dense", 0], ["sparse", "TypeError"],
            ["symbol key", "TypeError"], ["accessor", "TypeError"], ["after failure", True],
        ]
        require(native["conversions"] == expected, "binding conversion order, results or errors changed")
        left, right = map(lambda v: set(v["names"]), observations)
        require(left == right, f"missing {sorted(right - left)[:20]}, extra {sorted(left - right)[:20]}")
        require(left and native == mixed, "public names differ in order or content")
        print(f"PASS {len(left)} reflected names, typed exceptions, class fields, binding conversions and reload")


if __name__ == "__main__":
    run(*(Path(p).resolve() for p in sys.argv[1:]))
