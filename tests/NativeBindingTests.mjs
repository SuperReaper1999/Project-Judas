import {spawnSync} from 'node:child_process';
import path from 'node:path';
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

const library = read('src/scripting/library/Physics.h');
const commands = (await import('../scripts/native_body_access.mjs')).bodyCommands;
assert.deepEqual(commands.map(c => [c.name,c.target]), [
    ['applyForce','ApplyForce'], ['applyImpulse','ApplyLinearImpulse'], ['applyTorque','ApplyTorque']
]);
assert.throws(() => generate(api,types,registry.replace('ApplyForce(body, v)', 'ApplyForce(body, -v)')),
    /Review changed dynamic body/);
assert.throws(() => generate(api,types.replace('applyTorque(value: Vec3)', 'applyTorque(value: number)'),registry),
    /drift for torque/);
assert.throws(() => generate(api,types,registry,library.replace('call("impulse",', 'call("force",')),
    /drift for impulse/);
assert.throws(() => generate(api,types,registry.replace('                  "force",','                  "removed",')),
    /drift for force/);
console.log('PASS direct vector commands, dispatch, signature, wrapper and registration checks');

if (process.argv[2]) {
    const dir = fs.mkdtempSync(path.join(process.argv[2],'vector-bindings-'));
    const input = path.join(dir,'input.js'), output = path.join(dir,'output.cpp');
    try {
        for (const call of ['applyForce(1)', 'applyImpulse()', 'applyTorque(v,v)',
            'applyForceAtPoint(v,v)', 'applyForce(v); this.state.ticks += 1']) {
            fs.writeFileSync(input,`// @judas-standalone
export default class {
    constructor({entity}) {
        this.entity = entity;
        this.state = {ticks:0};
    }
    fixedUpdate(dt) {
        const v = {x:1,y:0,z:0};
        this.entity.${call};
    }
}
`);
            const result = spawnSync(process.execPath,['scripts/compile_judasjs.mjs',input,output],
                {encoding:'utf8'});
            assert.equal(result.status,1,call);
            assert.match(result.stderr,/input\.js:9:\d+: native-only:/,call);
        }
        const motion = read('projects/beacon_grove/Assets/motion.js');
        for (const [from,to,diagnostic] of [
            ["kind:'capsule'","kind:'box'",/expected cast2D capsule/],
            ['radius:body.radius','radius:1,radius:body.radius',/unique cast2D/],
            ['halfHeight},pose','halfHeight},up',/entity transform for cast2D/],
            ['pointVelocity(hit.point)','pointVelocity(1)',/pointVelocity/],
            ['flipX:x<0','flipY:x<0',/expected setSprite/]
        ]) {
            assert.ok(motion.includes(from));
            fs.writeFileSync(input,'// @judas-standalone\n'+motion.replace(from,to));
            const result = spawnSync(process.execPath,['scripts/compile_judasjs.mjs',input,output],{encoding:'utf8'});
            assert.equal(result.status,1);
            assert.match(result.stderr,diagnostic);
        }
    } finally {
        fs.rmSync(dir,{recursive:true});
    }
    console.log('PASS strict vector argument, point variant and non-final command diagnostics');
}
