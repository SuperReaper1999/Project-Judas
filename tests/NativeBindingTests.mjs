import assert from 'node:assert/strict';
import fs from 'node:fs';
import {generate} from '../scripts/native_bindings.mjs';

const read = file => fs.readFileSync(file,'utf8');
const api = JSON.parse(read('docs/judasjs/api-inventory.json'));
const types = read('docs/judas.d.ts');
const registry = read('src/scripting/modules/PhysicsBodies.cpp');
for (const [file,source] of generate(api,types,registry)) assert.equal(read(file),source);
for (const changed of [
    types.replace('readonly mass: number;', 'mass: number;'),
    types.replace('readonly sleeping:boolean;', 'readonly sleeping:string;'),
    types.replace('angularVelocity: Vec3;', 'readonly angularVelocity: Vec3;')
]) {
    assert.notEqual(changed,types);
    assert.throws(() => generate(api,changed,registry), /Native binding drift/);
}
assert.throws(() => generate(api,types,registry.replaceAll('"setAngularVelocity"', '"removed"')),
    /Entity.angularVelocity/);
assert.throws(() => generate(api,types.replace('oneWay:boolean;normal:Vec3','oneWay:number;normal:Vec3'),registry),
    /Body2DInfo.oneWay/);
assert.throws(() => generate(api,types.replace('body2D:Body2DInfo|null','body2D:Body2DInfo'),registry),
    /Entity.body2D/);
const missing = structuredClone(api);
missing.symbols = missing.symbols.filter(s => s.symbol !== 'Entity.centerOfMass');
assert.throws(() => generate(missing,types,registry), /Entity.centerOfMass/);
console.log('PASS generated bindings, type, mutability, registration and missing symbol checks');
