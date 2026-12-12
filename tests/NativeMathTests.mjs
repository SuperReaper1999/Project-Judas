// node tests/NativeMathTests.mjs BUILD [THRESHOLD_MATH_JS CARNAGE_VEHICLE_DRIVER_JS]
import assert from 'node:assert/strict';
import {createHash} from 'node:crypto';
import {execFileSync} from 'node:child_process';
import fs from 'node:fs';
import path from 'node:path';
import {fileURLToPath} from 'node:url';

const root = fileURLToPath(new URL('../', import.meta.url));
const tmp = fs.mkdtempSync(path.join(path.resolve(process.argv[2]), 'math-test-'));
const full = !!process.argv[3];
function pinned(file, digest) {
    const bytes = fs.readFileSync(file);
    assert.equal(createHash('sha256').update(bytes).digest('hex'), digest,
        'Review game source before evaluating a changed module');
    return bytes.toString();
}
const load = text => import('data:text/javascript;base64,' + Buffer.from(text).toString('base64'));
try {
    const math = full ? pinned(process.argv[3], '051c43a56ec20dfc71ec0364c17ea27445d600f074475474e50afde073f38ab7') :
        fs.readFileSync(path.join(root,'projects/native_delivery/Assets/vectors.js'),'utf8');
    const vehicle = full ? pinned(process.argv[4], '22175d613ea8ad3c752bebeaecd7728ac4de7d85f7b7c51755f207e0407a726c')
        .split('\n').slice(5,30).join('\n') : '';
    const workshop = full ? pinned(path.join(path.dirname(process.argv[4]),'workshop.js'),
        '418ce841f849d6f8daaffbd40ca9b1128cef8e8e146f3d616032376cbfe1a89b')
        .split('\n').slice(4,11).join('\n') : '';
    const module = path.join(tmp,'math.js');
    const entry = path.join(tmp,'controller.js');
    const cpp = path.join(tmp,'generated.cpp');
    const source = `// @judas-standalone
import {V} from './math.js';
${vehicle}
export default class {
    constructor({entity}) {
        this.body = entity;
        this.state = {ticks: 0};
    }
    fixedUpdate(dt) {
        let a = V(dt, 2);
        this.body.velocity = {x: a.x, y: a.y, z: a.z};
    }
}`;
    const compile = () => execFileSync(process.execPath,
        [path.join(root,'scripts/compile_judasjs.mjs'),entry,cpp],{stdio:'pipe'});
    if (full) {
        // Test the exact workshop functions as local declarations in a second class.
        fs.writeFileSync(entry, source.replace(vehicle, workshop));
        fs.writeFileSync(module, math);
        compile();
        const runner = path.join(tmp, 'workshop.cpp');
        const executable = path.join(tmp, 'workshop');
        const reference = await load(workshop + '\nexport {rotate};');
        const q = {w:.5,x:-.5,y:.5,z:.5}, point = {x:3,y:-2,z:1};
        const expected = reference.rotate(q, point);
        fs.writeFileSync(runner, `#include "generated.cpp"
#include <cassert>
int main() {
    auto r = JudasFixed::localMath0_6({.5,-.5,.5,.5}, {3,-2,1});
    assert(r.x == ${expected.x} && r.y == ${expected.y} && r.z == ${expected.z} && r.w == ${expected.w});
}`);
        execFileSync(process.env.CXX || 'c++', ['-std=c++17','-I'+path.join(root,'src'),runner,'-o',executable]);
        execFileSync(executable);
        console.log('PASS Carnage workshop rotation');
    }
    fs.writeFileSync(entry, source);
    fs.writeFileSync(module, math);
    compile();
    const m = await load(math);
    const v = full ? await load(vehicle + '\nexport {add,mul,length,norm,cross,rotate,look};') : {};
    const exported = [...math.matchAll(/^export const (\w+)/gm)].map(match=>match[1]);
    const local = ['add','mul','length','norm','cross','rotate','look'];
    const exercised = new Set();
    const checks = [];
    function literal(a) {
        if (typeof a === 'number') return String(a);
        if ('scale' in a) return 'ScaledTransform{' + [a.position,a.rotation,a.scale].map(literal).join(',') + '}';
        if ('rotation' in a) return 'RigidTransform{' + literal(a.position) + ',' + literal(a.rotation) + '}';
        return ('w' in a ? 'Quaternion{' + a.w + ',' : 'Vector{') + [a.x,a.y,a.z].join(',') + '}';
    }
    function test(lib, name, ...args) {
        const id = lib === m ? (full ? 'math1_' : 'math0_') + exported.indexOf(name) : 'localMath0_' + local.indexOf(name);
        const call = typeof lib[name] === 'function';
        const result = call ? lib[name](...args) : lib[name];
        const expr = id + (call ? '(' + args.map(literal).join(',') + ')' : '');
        exercised.add(id);
        const assertions = typeof result === 'string' ? ['assert(actual == ' + JSON.stringify(result) + ');'] :
            typeof result === 'number' ? ['equal(actual,' + result + ');'] :
            Object.entries(result).map(([key,num])=>'equal(actual.'+key+','+num+');');
        checks.push('{const auto actual = ' + expr + '; ' + assertions.join(' ') + '}');
    }
    const a = m.V(2,-3,4), b = m.V(-1,5,2);
    test(m,'V'); test(m,'V',3,4); test(m,'add',a,b); test(m,'mul',a,-2);
    if (full) {
        test(m,'sub',a,b); test(m,'dot',a,b); test(m,'cross',a,b); test(m,'lerp',a,b,.3);
        test(m,'UP'); test(m,'reject',a,m.UP); test(m,'clamp',4,-1,2);
        test(m,'norm',m.V()); test(m,'norm',m.V(),b); test(m,'len',b);
        test(m,'fmt',m.V(.125,-.625,.875)); test(m,'fmt',m.V(1e22,-.003,1.005));
        test(m,'Q'); test(m,'qnorm',m.Q(0)); test(m,'qconj',m.Q(1,2,-3,4));
        test(v,'add',a,b); test(v,'mul',b,3); test(v,'length',a); test(v,'cross',a,b);
        test(v,'norm',m.V());
        for (const f of [a,b,m.UP,m.V(1),m.V(0,0,1),m.V(0,0,-1),m.V(-1)]) {
            test(m,'qlook',f); test(v,'look',f,m.UP);
        }
        for (const axis of [m.V(1),m.UP,m.V(0,0,1),a]) {
            for (const angle of [0,Math.PI/2,Math.PI,-1.2]) {
                const q = m.qaxis(axis,angle), t = {rotation:q,position:b};
                test(m,'qaxis',axis,angle); test(m,'qmul',q,m.qconj(q));
                test(m,'rotate',q,a); test(v,'rotate',q,a);
                test(m,'toWorld',t,a); test(m,'toLocal',t,m.toWorld(t,a));
                test(m,'qfromBasis', ...[m.V(1),m.UP,m.V(0,0,1)].map(p=>m.rotate(q,p)));
            }
        }
    } else test(m,'length',a);
    assert.equal(exercised.size, exported.length + (full ? local.length : 0));
    const driver = path.join(tmp,'test.cpp'), binary = path.join(tmp,'test');
    function runChecks(rows) {
        fs.writeFileSync(driver, `#include "generated.cpp"
#include <cassert>
using namespace JudasFixed;
void equal(double x,double y) { assert(std::abs(x-y) < 1e-12); }
int main() {
${rows.join('\n')}
}`);
        execFileSync(process.env.CXX || 'c++', ['-std=c++17','-O1','-I'+path.join(root,'src'),driver,'-o',binary]);
        execFileSync(binary);
    }
    runChecks(checks);
    const studio = fs.readFileSync(path.join(root,'projects/animation_studio/Assets/scripts/math.js'),'utf8');
    fs.writeFileSync(module,studio);
    fs.writeFileSync(entry,source.replace(vehicle, '').replace('{V}', '{vec}').replace('V(dt', 'vec(dt'));
    compile();
    const lib = await load(studio);
    const names = [...studio.matchAll(/^export const (\w+)/gm)].map(match=>match[1]);
    const comparisons = [];
    function compare(name, ...args) {
        const call = 'math0_' + names.indexOf(name) + '(' + args.map(literal).join(',') + ')';
        function visit(actual, expected) {
            if (typeof expected === 'number') return 'equal(' + actual + ',' + expected + ');';
            return Object.entries(expected).map(([key,item]) =>
                visit(actual + (Array.isArray(expected) ? '[' + key + ']' : '.' + key), item)).join(' ');
        }
        comparisons.push('{const auto actual = ' + call + '; ' + visit('actual',lib[name](...args)) + '}');
    }
    compare('arr',a);
    for (const angle of [0,1.2,4,-5]) {
        const rotation = lib.axis(lib.vec(0,1,0),angle);
        compare('qa',rotation);
        compare('transformPoint',{position:b,rotation,scale:lib.vec(-2,.25,3)},a);
        for (const t of [0,.25,.5,1])
            compare('mixPose',{position:a,rotation:lib.quat()},{position:b,rotation},t);
    }
    runChecks(comparisons);
    console.log('PASS', comparisons.length, 'Animation Studio comparisons');
    fs.writeFileSync(entry,source);
    for (const invalid of ['const loop = x => loop(x);', 'const hole = a => ({x:a.x,z:a.z});',
        'const bad = (x,y=x) => x+y;', 'const bad = x => {const a=[x+1];a.push(x);return a[0];};',
        'const bad = q => {q.x/=2;return q.x;};',
        'const bad = x => {const q={x,y:0,z:0},alias=q;q.x/=2;return alias.x;};',
        'const bad = x => [x,,x];',
        'const bad = x => Math.random(x);']) {
        fs.writeFileSync(module,math+'\n'+invalid);
        assert.throws(compile,/math\.js:\d+:\d+: native-only:/);
    }
    console.log('PASS', exercised.size, 'math bindings,', checks.length, 'comparisons and strict diagnostics');
} finally {
    fs.rmSync(tmp,{recursive:true,force:true});
}
