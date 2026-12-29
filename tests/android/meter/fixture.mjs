import assert from 'node:assert/strict';
import {readFileSync} from 'node:fs';
import {compileExamples} from '../../../scripts/native_objects.mjs';

const path = 'tests/android/meter/Meter.js';
const source = readFileSync(path, 'utf8');
const world = readFileSync('src/scripting/library/World.h', 'utf8');
const calls = [], label = {};
let grant = 'notRequested', value = {state:'ready', rms:0.25};
function call(op, key) {
    calls.push([op, key]);
    if (op.startsWith('permission')) assert.equal(key, 'microphone');
    switch (op) {
        case 'permissionStatus': return {state:grant};
        case 'permissionRequest': return {state:'pending'};
        case 'micOffer': return {state:'confirming'};
        case 'micRead': return value;
        case 'micStop': return {state:'stopped'};
        default: assert.fail(op);
    }
}
const wrappers = world.slice(world.indexOf('export const permissions'), world.indexOf('export const gps'));
const Meter = Function('call', 'ui', wrappers.replaceAll('export ', '') +
    source.slice(source.indexOf('export default')).replace('export default', 'return'))(
        call, {get:()=>({get:()=>label})});
const game = new Meter();
const click = element => game.onUI({type:'click', document:'meter', element});
game.start();
game.uiUpdate();
assert.deepEqual(calls, []);
click('measure');
grant = 'granted';
game.uiUpdate();
assert.equal(calls.length, 2);
click('measure');
assert.equal(label.text, 'confirming');
click('measure');
game.uiUpdate();
assert.equal(label.text, '||||||||||..........');
click('stop');
game.uiUpdate();
assert.equal(label.text, 'stopped');
click('measure');
value = {state:'expired'};
game.uiUpdate();
assert.equal(label.text, 'expired');
click('measure');
game.destroy();
assert.deepEqual(calls.map(c=>c[0]), ['permissionStatus','permissionRequest','permissionStatus',
    'micOffer','micRead','micStop','permissionStatus','micOffer','micRead','permissionStatus','micOffer','micStop']);
console.log('PASS synthetic game HUD, explicit actions, wrappers, timeout and teardown');
const cpp = compileExamples([path]).source;
assert.ok(cpp.includes('Meter'));
console.log('PASS native fixture emission', cpp.length);
