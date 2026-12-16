"""Compare API discovery and gameplay behaviour in exported native and source host players."""
from pathlib import Path
import json
import shutil
import subprocess
import sys
from tempfile import TemporaryDirectory, mkdtemp
from compiled_matrix import REPO, HERE
from player_trace import stage_player, require, run_trace, same
from prove_authored import make_fixture

PROBE = """import Surface from './motor.js';
import {console, Entity, profiler, ui, UIDocument, signals, physics, input, saves, world, permissions, gps} from 'judas';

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
    constructor({entity}) { this.owner = entity; }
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
        const gameplay = [];
        function probe(label, run) {
            try { gameplay.push([label, run()]); }
            catch (e) { gameplay.push([label, e.name]); }
        }
        const owner = this.owner;
        probe('input idle', () => [input.pressed('save_game'),input.held('save_game'),input.released('save_game')]);
        probe('input bad name', () => input.axis(Symbol('axis')));
        probe('input recovery', () => input.axis('move_x'));
        probe('hierarchy', () => [world.entity(owner.id).valid, owner.children.map(c => c.id)]);
        probe('dead transform', () => new Entity('0').transform);
        probe('position', () => Number.isFinite(owner.transform.position.x));
        const motor = owner.character;
        probe('velocity outside fixed', () => { motor.velocity = {x:1,y:0,z:0}; return false; });
        probe('velocity read', () => Number.isFinite(motor.velocity.x));
        const corner = doc.get('corner-0');
        probe('visibility', () => {
            const old = corner.visible;
            try { corner.visible = !old; return corner.visible !== old; }
            finally { corner.visible = old; }
        });
        probe('text round trip', () => {
            const help = doc.get('help'), old = help.text;
            try { help.text = 'Score 💜 42'; return help.text; }
            finally { help.text = old; }
        });
        probe('layout trap', () => {
            const marker = new RangeError('layout keys');
            try { corner.setLayout(new Proxy({}, {ownKeys(){throw marker;}})); }
            catch(e) { return e === marker; }
            return false;
        });
        probe('layout recovery', () => corner.layout.size.x);
        const filter = {ignored:[owner],includeSensors:false};
        const ray = length => physics.raycast(position,{x:0,y:1,z:0},length,filter);
        probe('bad ray', () => ray(NaN));
        probe('ray recovery', () => ray(1) === null);
        const box = radius => physics.cast2D({kind:'box',halfExtents:{x:radius,y:.24}},
            owner.transform,{x:1,y:0,z:0},.1,filter);
        probe('bad box', () => box(-1));
        probe('box recovery', () => box(.24) === null);
        probe('invalid slot', () => saves.load('../outside'));
        probe('save policy', () => [saves.mode, saves.progressVersion]);
        probe('wrong save mode', () => saves.save('player', {progress:{cash:4}}));
        probe('slot recovery', () => [saves.busy,saves.exists('player'),saves.list().length]);
        probe('unknown permission', () => permissions.request('backgroundLocation'));
        probe('desktop permission', () => [permissions.status('location').precision,permissions.request('location').state]);
        probe('desktop gps', () => [gps.start().state,gps.read().state,gps.stop().state]);
        probe('bad gps option', () => gps.start({estimates:'false'}));
        probe('desktop gps estimate', () => [gps.start({estimates:true}).state,!!gps.read().estimate]);
        const fields = [Meter.units, meter.initial, meter.twice(), ++this.state.calls];
        this.result = {names:test.state.surface,errors,fields,conversions,gameplay};
    }
    uiUpdate() {
        const key = 'move_forward';
        const edge = [input.pressed(key),input.held(key),input.released(key),input.axis('move_y')];
        if (edge.some(Boolean)) console.log('INPUT ' + JSON.stringify(edge));
    }
    fixedUpdate() {
        if (!this.result) return;
        const motor = this.owner.character, rows = this.result.gameplay;
        if (!this.sent) {
            this.sent = true;
            try { motor.velocity = {x:NaN,y:0,z:1}; rows.push(['bad velocity',false]); }
            catch(e) { rows.push(['bad velocity',e.name]); }
            motor.velocity = {x:2,y:0,z:-3};
            return;
        }
        const v = motor.velocity;
        rows.push(['next fixed velocity',[v.x,v.z]]);
        motor.velocity = {x:0,y:0,z:0};
        console.log('SURFACE ' + JSON.stringify(this.result));
        this.result = null;
    }
}
"""


def check_names(names, inventory):
    expected = [s["symbol"] for s in inventory["symbols"]]
    require(len(set(expected)) == len(expected) and expected, "invalid public inventory")
    missing = sorted(set(expected) - set(names))
    extra = sorted(set(names) - set(expected))
    require(not missing and not extra and len(names) == len(expected),
            f"public names differ from inventory: missing {missing[:20]}, extra {extra[:20]}, "
            f"{len(names)} names, expected {len(expected)}")


def run(build, launcher, scratch, evidence):
    with TemporaryDirectory(dir=scratch, prefix="public-api-") as tmp:
        work = Path(tmp)
        project = make_fixture(work / "project")
        shutil.copyfile(REPO / "docs/judasjs/examples/surface.js", project.parent / "Assets/motor.js")
        (project.parent / "Assets/player.js").write_text(PROBE)
        previous = None
        observations = []
        for mode in ("native", "source"):
            root = Path(mkdtemp(prefix="surface-"+mode+"-", dir=evidence))
            print(root, flush=True)
            stage = work / mode
            stage.mkdir()
            shutil.copy2(launcher, stage / "PlayVulkan.sh")
            with (root / "build.log").open("w") as out:
                stage_player(build, mode, project, stage / "Impact", out)
            run_trace(stage / "PlayVulkan.sh", root, previous, "api", 13, 36,
                      "ACTION move_forward 1 5 7\nACTION move_forward 1 25 27\n"
                      "RELOAD_SCENE 15\nWAIT_SERVICES scene 30000 15\n")
            samples = [json.loads(line.split("SURFACE ", 1)[1]) for line in (root / "api.log").read_text().splitlines()
                       if line.startswith("JS: SURFACE ")]
            require(len(samples) == 2 and same(samples[0], samples[1]), f"{mode} API changed across reload")
            edges = [json.loads(line.split("INPUT ", 1)[1]) for line in (root / "api.log").read_text().splitlines()
                     if line.startswith("JS: INPUT ")]
            require(same(edges, [[True, True, False, 1], [False, True, False, 1], [False, False, True, 0]] * 2),
                    f"{mode} unexpected input across reload: {edges}")
            observations.append(samples[0])
            previous = root
        native, source = observations
        for field in ("errors", "fields", "conversions", "gameplay"):
            require(same(native[field], source[field]), f"{field} {native[field]} vs {source[field]}")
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
        require(same(native["conversions"], expected), "binding conversion order, results or errors changed")
        gameplay = [
            ["input idle", [False, False, False]], ["input bad name", 0], ["input recovery", 0],
            ["hierarchy", [True, []]], ["dead transform", "ReferenceError"], ["position", True],
            ["velocity outside fixed", "TypeError"], ["velocity read", True], ["visibility", True],
            ["text round trip", "Score 💜 42"], ["layout trap", True], ["layout recovery", 24],
            ["bad ray", "TypeError"], ["ray recovery", True], ["bad box", "TypeError"],
            ["box recovery", True], ["invalid slot", "TypeError"], ["save policy", ["world", 1]],
            ["wrong save mode", "TypeError"], ["slot recovery", [False, False, 0]],
            ["unknown permission", "TypeError"], ["desktop permission", ["none", "unavailable"]],
            ["desktop gps", ["unavailable", "unavailable", "unavailable"]],
            ["bad gps option", "TypeError"], ["desktop gps estimate", ["unavailable", False]],
            ["bad velocity", "TypeError"], ["next fixed velocity", [2, -3]],
        ]
        require(same(native["gameplay"], gameplay), f"unexpected gameplay results: {native['gameplay']}")
        left, right = map(lambda v: set(v["names"]), observations)
        require(left == right, f"missing {sorted(right - left)[:20]}, extra {sorted(left - right)[:20]}")
        require(left and same(native, source), "public observations differ in order, type or content")
        # Both players could omit the same documented name.
        check_names(native["names"], json.loads((REPO / "docs/judasjs/api-inventory.json").read_text()))
        (evidence / "reflected.json").write_text(json.dumps(native["names"], indent=2)+"\n")
        print(f"PASS {len(left)} reflected names, {len(gameplay)} gameplay probes, input edges, conversions and reload")


if __name__ == "__main__":
    run(*(Path(p).resolve() for p in sys.argv[1:]))
