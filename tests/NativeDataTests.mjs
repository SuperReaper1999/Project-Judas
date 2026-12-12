// node tests/NativeDataTests.mjs BUILD [CARNAGE_SCRIPT_DIRECTORY]
// Treat game data as input. Never evaluate or modify the supplied modules.
import assert from 'node:assert/strict';
import {execFileSync} from 'node:child_process';
import fs from 'node:fs';
import path from 'node:path';
import {fileURLToPath} from 'node:url';

const root = fileURLToPath(new URL('../', import.meta.url));
const tmp = fs.mkdtempSync(path.join(path.resolve(process.argv[2]), 'data-test-'));
const entry = path.join(tmp, 'entry.js');
const cpp = path.join(tmp, 'compiled.cpp');
const binary = path.join(tmp, 'check');
const fixtures = [
    ['yard', 'yard', [{id: 8050, name: 'Deck', p: [0, -.24, 12], parents: [], mass: 2100}]],
    ['fleet', 'fleet', [{name: 'Challenger', wheels: ['4','5','6','7'], label: 'Quote " · 💜'}]],
    ['layout', 'vehicles', [{name: 'Tow vehicle', brakes: {400: 721.035}}]]
];
function emit() {
    execFileSync(process.execPath, [path.join(root,'scripts/compile_judasjs.mjs'), entry, cpp],
        {stdio: 'pipe'});
}

try {
    const expected = fixtures.map(([file, name, example]) => {
        const source = process.argv[3] ?
            fs.readFileSync(path.join(process.argv[3], file + '.js'), 'utf8') :
            'export const ' + name + '=' + JSON.stringify(example) + ';';
        fs.writeFileSync(path.join(tmp, file + '.js'), source);
        const prefix = 'export const ' + name + '=';
        assert.ok(source.startsWith(prefix));
        return JSON.parse(source.slice(prefix.length).trim().replace(/;$/, ''));
    });
    const source = `// @judas-standalone
import {yard} from './yard.js';
import {fleet} from './fleet.js';
import {vehicles} from './layout.js';
export default class {
    constructor({entity}) {
        this.body = entity;
        this.state = {id: 0, mass: 0, wheels: 0, brakes: 0};
    }
    fixedUpdate(dt) {
        let part = yard.find(r => r.name === 'Deck' && r.p[0] === 0 && r.p[2] === 12);
        let car = fleet.findIndex(r => r.name === 'Challenger');
        this.state.id = part.id;
        this.state.mass = part.mass;
        this.state.wheels = fleet[car].wheels.length;
        this.state.brakes = vehicles[vehicles.length - 1].brakes['400'];
        this.body.velocity = {x: yard[this.body.transform.position.x].id, y: 0, z: 0};
    }
}`;
    fs.writeFileSync(entry, source);
    emit();
    // Traverse every emitted key and value, including records the sample
    // controller never reads. The driver's input is compiler output only.
    const driver = path.join(tmp, 'driver.cpp');
    fs.writeFileSync(driver, `#include "compiled.cpp"
#include <cassert>
using namespace JudasFixed;
void hex(std::string_view text) {
    for (unsigned char byte : text) std::printf("%02x", byte);
}
void dump(const DataNode* table, unsigned index = 0) {
    const auto &n = table[index];
    std::printf("%d ", int(n.kind));
    hex(n.key);
    std::printf(" %.17g ", n.value);
    hex(n.text);
    std::printf(" %u\\n", n.count);
    for (unsigned i = 0; i < n.count; ++i) dump(table, n.first + i);
}
struct Target : Body {
    double x = 0;
    unsigned writes = 0;
    void setVelocity(float v, float, float) override { ++writes; x = v; }
};
int main() {
    dump(literal0Nodes);
    dump(literal1Nodes);
    dump(literal2Nodes);
    Target target;
    Instance instance(*compiled, 1);
    Motion m{};
    for (unsigned i = 0; i < literal0.length(); ++i) {
        m.position.x = i;
        assert(instance.tick(.01,0,0,0,&target,&m));
        assert(target.x == literal0.at(i).field("id").number());
    }
    const auto before = instance.snapshot();
    for (double invalid : {-1., 0.5, literal0.length()}) {
        m.position.x = invalid;
        assert(!instance.tick(.01,0,0,0,&target,&m));
        assert(instance.snapshot() == before && instance.count() == literal0.length());
    }
    assert(target.writes == literal0.length());
    unsigned budget = 0;
    try { literal0.findIndex(budget, [](DataRef){return true;}); assert(false); }
    catch(const Retry &) {}
    for (auto v : instance.fixedSnapshot()) std::printf("%.17g\\n", v);
}`);
    execFileSync(process.env.CXX || 'c++', ['-std=c++17','-O1','-I'+path.join(root,'src'),
        driver,'-o',binary]);
    const output = execFileSync(binary, {encoding:'utf8', maxBuffer: 16 * 1024 * 1024}).trim().split('\n');
    let cursor = 0;
    function compare(x, name = '') {
        const [type, key, value, text, count] = output[cursor++].split(' ');
        assert.equal(key, Buffer.from(name).toString('hex'));
        const kind = x === null ? 3 : Array.isArray(x) ? 4 :
            ({number:0,string:1,boolean:2,object:5})[typeof x];
        assert.equal(Number(type), kind);
        if (kind === 0 || kind === 2) assert.equal(Number(value), Number(x));
        if (kind === 1) assert.equal(text, Buffer.from(x).toString('hex'));
        if (kind >= 4) {
            assert.equal(Number(count), Object.keys(x).length);
            for (const [field, child] of Object.entries(x)) compare(child, kind === 4 ? '' : field);
        }
    }
    expected.forEach(data => compare(data));
    const [yard, fleet, vehicles] = expected;
    const part = yard.find(r => r.name === 'Deck' && r.p[0] === 0 && r.p[2] === 12);
    assert.deepEqual(output.slice(cursor).map(Number), [part.id,part.mass,
        fleet[fleet.findIndex(r => r.name === 'Challenger')].wheels.length, vehicles.at(-1).brakes['400']]);
    console.log('PASS', cursor, 'data nodes, rows', expected.map(a => a.length), 'search, indexing and rollback');
    for (const invalid of ['[1,,3]', '[dynamic()]', '{x: 1, x: 2}', '{...dynamic}', '{__proto__: null}']) {
        fs.writeFileSync(path.join(tmp, 'yard.js'), 'export const yard=' + invalid + ';');
        assert.throws(emit, /yard\.js:1:\d+: native-only:/);
    }
} finally {
    fs.rmSync(tmp, {recursive:true, force:true});
}
