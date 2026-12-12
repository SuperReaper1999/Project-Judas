// Standalone ABI test. No engine library or QuickJS in this build.
import assert from 'node:assert/strict';
import {execFileSync} from 'node:child_process';
import fs from 'node:fs';
import path from 'node:path';
import {fileURLToPath} from 'node:url';

const root = fileURLToPath(new URL('../', import.meta.url));
const dir = fs.mkdtempSync(path.join(path.resolve(process.argv[2]), 'fixed-test-'));
const input = path.join(dir, 'fixture.js');
const cpp = path.join(dir, 'fixed.cpp');
const code = `// @judas-fixed body=42
function clock(body, state) {
    state[0] = state[0] + body[0];
    state[1] = body[1] / body[3];
    return 2;
}`;
function emit(source) {
    fs.writeFileSync(input, source);
    execFileSync(process.execPath, [path.join(root, 'scripts/compile_judasjs.mjs'), input, cpp, '--fixed-only']);
    return fs.readFileSync(cpp, 'utf8');
}
try {
    for (const bad of [code.replace('42','0'), code.replace('42','18446744073709551616'),
        code.replace('body, state','body'), code.replace('body[0]', 'external()'),
        code + '\n' + code.replace('clock','other')])
        assert.match(emit(bad), /No eligible/);
    const standalone = '// @judas-standalone\n' + code;
    assert.match(emit(standalone), /42ULL, advance, true/);
    for (const bad of [standalone + '\nconst hidden = 1;', standalone.replace('body[0]', 'external()')])
        assert.throws(() => emit(bad));
    const launch = standalone + '\nfunction start(p){p.velocity={z:-12.5,x:1,y:2};}';
    assert.match(emit(launch), /body.setVelocity\(1e\+0f, 2e\+0f, -1.25e\+1f\)/);
    for (const bad of ['other.velocity', 'p.force', 'p.velocity += 1; p.velocity'])
        assert.throws(() => emit(launch.replace('p.velocity', bad)));
    for (const bad of ['x:1,y:2', 'x:1,x:2,z:3', 'x:1e50,y:2,z:3', 'x:1,y:2,z:f()'])
        assert.throws(() => emit(launch.replace('z:-12.5,x:1,y:2', bad)));
    assert.match(emit(code), /42ULL, advance, false/);
    const driver = path.join(dir, 'driver.cpp');
    fs.writeFileSync(driver, `#include "scripting/NativeFixed.h"
#include <cassert>
int main(){
    using namespace JudasFixed;
    assert(compiled && compiled->body==42);
    Instance a(*compiled), b(*compiled);
    assert(a.tick(.5,6,0,3) && a.tick(.25,7,0,1));
    assert(a.snapshot()[0]==.75 && a.snapshot()[1]==7);
    assert(!a.tick(1,1,0,0) && a.snapshot()[0]==.75);
    assert(b.tick(.25,3,0,1) && b.snapshot()[0]==.25);
    Instance fresh(*compiled);
    assert(fresh.snapshot()[0]==0);
}`);
    const binary = path.join(dir, 'proof');
    execFileSync(process.env.CXX || 'c++', ['-std=c++17','-O2','-fno-fast-math',
        '-ffp-contract=off','-I'+path.join(root,'src'),cpp,driver,'-o',binary]);
    execFileSync(binary);
    const steering = launch + `
function fixedUpdate(body, dt) {
    let correction = body.transform.position.x * dt;
    body.velocity = {x: body.velocity.x - correction, y: body.velocity.y, z: body.velocity.z};
}`;
    for (const bad of ['body.force.x', 'other.velocity.x', 'body.velocity.w', 'body?.velocity.x'])
        assert.throws(() => emit(steering.replace('body.velocity.x', bad)),
            /fixture\.js:\d+:\d+: native-only: expected a body velocity/);
    for (const bad of ['body.velocity = {x:1,y:2,z:3}; body.velocity =', 'other.velocity ='])
        assert.throws(() => emit(steering.replace('body.velocity =', bad)), /native-only/);
    emit(steering);
    fs.writeFileSync(driver, `#include "scripting/NativeFixed.h"
#include <cassert>
struct TestBody : JudasFixed::Body {
    int writes = 0;
    void setVelocity(float x, float y, float z) override {
        assert(x == 1 && y == 2 && z == -12.5f);
        ++writes;
    }
};
int main() {
    using namespace JudasFixed;
    TestBody target;
    Instance fresh(*compiled), restored(*compiled), reset(*compiled);
    fresh.start(target);
    fresh.start(target);
    restored.restore(State{}, 0);
    restored.start(target);
    assert(target.writes == 1);
    reset.start(target);
    assert(target.writes == 2);
    Motion m{{4,0,0}, {3,2,-12.5}};
    assert(fresh.tick(.5,4,0,1,&target,&m));
    assert(target.writes == 3 && fresh.count() == 1);
    m.velocity.z = 1e50;
    assert(!fresh.tick(.5,4,0,1,&target,&m));
    assert(target.writes == 3 && fresh.count() == 1 && fresh.snapshot()[0] == .5);
    m.velocity.z = -12.5;
    assert(!fresh.tick(.5,4,0,0,&target,&m));
    assert(target.writes == 3 && fresh.count() == 1);
}`);
    execFileSync(process.env.CXX || 'c++', ['-std=c++17','-O2','-I'+path.join(root,'src'),
        cpp,driver,'-o',binary]);
    execFileSync(binary);
    const assets = path.join(root, 'projects/native_delivery/Assets');
    const authored = '// @judas-standalone\n' + fs.readFileSync(path.join(assets, 'delivery.js'), 'utf8');
    fs.copyFileSync(path.join(assets, 'route.js'), path.join(dir, 'route.js'));
    const helper = path.join(dir, 'steering.js');
    const steeringSource = fs.readFileSync(path.join(assets, 'steering.js'), 'utf8');
    assert.throws(() => emit(authored), /fixture.js:4:1: native-only: missing/);
    fs.writeFileSync(helper, steeringSource.replace('-stiffness', 'unknown'));
    assert.throws(() => emit(authored), /steering.js:3:\d+: native-only:/);
    fs.writeFileSync(helper, steeringSource);
    for (const [from, to] of [
        ['input as controlsInput', 'ui as controlsInput'],
        ["axis('move_x')", "axis(dt)"], ["pressed('jump')", "unknown('jump')"],
        ['controls.lane =', 'controls.missing ='],
        ['{entity, properties}', '{entity}'], ['this.parcel = entity', 'this.parcel = other'],
        ["'./steering.js'", "'../steering.js'"], ['{steer}', '{other}'],
        ["type: 'number'", "type: 'string'"], ['this.tuning.damping', 'this.tuning.other'],
        ['ticks: 0', 'offset: 1'], ['steering.offset', 'steering.unknown'],
        ['this.parcel.velocity.x', 'this.other.velocity.x'],
        ['start()', 'restore()'], ['fixedUpdate(dt)', 'async fixedUpdate(dt)'],
        ['this.parcel.velocity = {\n', 'this.other.velocity = {\n']
    ]) {
        assert.ok(authored.includes(from));
        assert.throws(() => emit(authored.replace(from, to)), /fixture\.js:\d+:\d+: native-only:/);
    }
    emit(authored);
    fs.writeFileSync(driver, `#include "scripting/NativeFixed.h"
#include <cassert>
struct Target : JudasFixed::Body {
    int writes = 0;
    float lateral = 0;
    void setVelocity(float x, float, float) override { lateral = x; ++writes; }
};
int main() {
    using namespace JudasFixed;
    Target target;
    Instance first(*compiled, 41), second(*compiled, 57);
    assert(first.body() == 41 && second.body() == 57);
    assert(compiled->width == 5 && compiled->moduleCount == 3);
    auto tuning = compiled->defaults();
    assert(tuning.values[0] == 4 && tuning.values[1] == 6);
    tuning.values[0] = 9;
    first.configure(tuning);
    first.start(target);
    Motion m{{1,0,-21}, {0,0,-12}};
    m.read = [](const void *, InputRead, std::string_view) { return 0.; };
    assert(first.tick(.5,1,-21,12,&target,&m));
    assert(first.snapshot()[1] == 1 && second.snapshot()[1] == 0);
    assert(target.lateral == -4.5f && first.snapshot()[4] == 1);
    second.restore(State{{3,1,0,6,8}}, 8);
    second.start(target);
    assert(target.writes == 2 && second.snapshot()[3] == 6 && first.snapshot()[3] == 1);
    assert(second.tick(.5,1,-21,12,&target,&m));
    assert(target.lateral == -2 && second.snapshot()[4] == 9);
    m.velocity.y = 1e50;
    assert(!first.tick(.5,1,-21,12,&target,&m));
    assert(first.snapshot()[0] == .5 && first.snapshot()[4] == 1 && target.writes == 3);
}`);
    execFileSync(process.env.CXX || 'c++', ['-std=c++17','-O2','-I'+path.join(root,'src'),
        cpp,driver,'-o',binary]);
    execFileSync(binary);
    console.log('Standalone fixed lifecycle, isolation and rollback passed');
} finally {
    fs.rmSync(dir, {recursive:true, force:true});
}
