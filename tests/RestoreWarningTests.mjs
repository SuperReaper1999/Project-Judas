// Exercise the linked source graph that supplies Check, Play and Export.
import assert from 'node:assert/strict';
import {compilePlay} from '../scripts/native_objects.mjs';

function check(source, support = '') {
    const assets = [{id: '1'.repeat(32), path: 'Assets/main.js', source}];
    if (support) assets.push({id: '2'.repeat(32), path: 'Assets/support.js', source: support});
    const warnings = [];
    const compiled = compilePlay(assets, false, warnings);
    assert.deepEqual(compiled, compilePlay(assets), 'checking must not change emitted code');
    return warnings;
}

const handles = [
    "import {entity as find} from 'judas';",
    'export default class Indicator {',
    '  start() { this.bind(); }',
    '  bind() { this.home = {left:find(2).transform}; }',
    '  fixedUpdate() { this.draw(); }',
    '  draw() { return this.home.left; }',
    '}'
].join('\n');
assert.match(check(handles)[0], /^Assets\/main\.js:4:12: warning \[restore\].*this\.home used by draw\(\).*restore\(\)/);
assert.deepEqual(check(handles.replace('fixedUpdate()', 'restore() { this.bind(); } fixedUpdate()')), []);
assert.equal(check(handles.replace('fixedUpdate()', 'restore() {} fixedUpdate()')).length, 1);

const hub = "import {entity as find} from 'judas'; export const refs = {slots:[]," +
    'bind(ids) { this.slots[0] = find(ids[0]); }, step() { return this.slots[0].valid; }};';
const controller = "import {refs as links} from './support.js'; export default class {" +
    'start(){ links.bind([1]); } fixedUpdate(){ links.step(); }}';
assert.match(check(controller, hub)[0], /links\.bind\(\)/);
assert.deepEqual(check(controller.replace('fixedUpdate', 'restore(){ links.bind([1]); } fixedUpdate'), hub), []);
assert.deepEqual(check(controller, 'export function refs() {}'), []); // ordinary Function.bind

const observer = "import {signals as bus} from 'judas'; export default class {" +
    "start(){ bus.subscribe('score'); } onSignal(){} }";
assert.match(check(observer)[0], /signals\.subscribe/);
assert.deepEqual(check(observer.replace('onSignal', "restore(){ bus.subscribe('score','fixed'); } onSignal")), []);
assert.equal(check(observer.replace('onSignal', "restore(){ bus.subscribe('score','ui'); } onSignal")).length, 1);
assert.match(check("import * as J from 'judas'; export default class { start(){J.ui.load('a','b');} onUI(){} }")[0], /ui\.load/);
assert.match(check('class Clock { start(){this.t=0;} update(dt){this.t+=dt;} } export default Clock;')[0], /this\.t/);
assert.match(check('export default class { start(){this.queue=[];} onUI(){for(const e of this.queue) e();} }')[0], /this\.queue/);

const base = "import {ui} from 'judas'; export class Base { start(){this.setup();} setup(){this.hud=ui.get('hud');} " +
    'restore(){this.setup();} }';
const derived = "import {Base} from './support.js'; export default class extends Base { " +
    'uiUpdate() { this.hud.modal = true; } }';
assert.deepEqual(check(derived, base), []);
assert.deepEqual(check(derived.replace('uiUpdate', 'restore(){super.restore();} uiUpdate'), base), []);
assert.match(check(derived.replace('uiUpdate', 'restore(){} uiUpdate'), base)[0], /^Assets\/support\.js:.*this\.hud/);
assert.deepEqual(check("import {ui} from 'judas'; export default class {start(){this.doc=ui.get('menu');}" +
    'restore(){this.start();} onUI(){this.doc.modal=true;} }'), []);
assert.deepEqual(check('export default class { constructor(){this.nodes=[];} ' +
    'start(){this.state={cash:5}; this.nodes=[1]; this.newGameOnly=true;} ' +
    'fixedUpdate(){this.state.cash++; return this.nodes.length;} }'), []);
assert.deepEqual(check("import {signals} from 'judas'; export default class { static start(){signals.subscribe('x');} " +
    "start(){const later=()=>signals.subscribe('y'); this.optional=null;} }"), []);
assert.deepEqual(check('export default class {start(){this.ref={};} update(){' +
    'this.ref?.draw(); if(this.ref && this.ref.valid) this.ref.draw(); ' +
    'if(!this.ref || !this.ref.valid) return; const n=1; this.ref.draw(n);}}'), []);
assert.deepEqual(check('export default class { start(){this.init();} init(){this.ref={};} ' +
    'fixedUpdate(){if(!this.ref)this.init(); this.ref.draw();} }'), []);
for (const op of ['??=', '||=']) {
    for (const call of ['restore', 'update']) {
        const setup = 'this.ref ' + op + ' {};';
        assert.deepEqual(check('export default class { start(){this.ref={};}' +
            (call === 'restore' ? 'restore(){' + setup + '}' : '') +
            'update(){' + (call === 'update' ? setup : '') + ' return this.ref.x;}}'), []);
    }
}
assert.match(check('export default class {start(){this.cache={};} update(){this.cache={};}' +
    'fixedUpdate(){this.cache.x++;}}')[0], /this\.cache/);
assert.deepEqual(check('export default class { start(){this.init();} restore(){this.init();} ' +
    'init(){if(!this.ref){this.ref={}; this.init();}} update(){this.ref.x++;}}'), []);
const repeated = Array.from({length: 240}, (_, i) => ({
    id: i.toString(16).padStart(32, '0'), path: 'Assets/lab' + i + '.js', source: handles,
}));
const bounded = [];
compilePlay(repeated, false, bounded);
assert.ok(bounded.length > 1 && bounded.length < repeated.length);
assert.ok(Buffer.byteLength(bounded.join('\n')) < 33 * 1024);
assert.match(bounded.at(-1), /Further save warnings omitted/);
const failed = [];
assert.throws(() => compilePlay([...repeated.slice(0, 1),
    {id: 'f'.repeat(32), path: 'Assets/oops.js', source: 'export const bad = missing;'}],
    false, failed), /missing/);
assert.deepEqual(failed, [], 'compiler errors take priority over incomplete advice');
console.log('PASS full-world restore advice, inherited/shared setup, guards, signal phases and unchanged code');
