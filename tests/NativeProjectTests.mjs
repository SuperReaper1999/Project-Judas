// Exercise the real exporter registry, including additions which aren't
// visible to a depfile from the previous build.
import assert from 'node:assert/strict';
import {execFileSync} from 'node:child_process';
import fs from 'node:fs';
import path from 'node:path';
import {fileURLToPath} from 'node:url';

const root = fileURLToPath(new URL('../', import.meta.url));
const build = path.resolve(process.argv[2]);
const dir = fs.mkdtempSync(path.join(build, 'project-test-'));
const game = path.join(dir, 'game');
const assets = path.join(game, 'Assets');
const cpp = path.join(dir, 'game.cpp');
function compile() {
    execFileSync(process.execPath, [path.join(root, 'scripts/compile_judasjs.mjs'),
        path.join(game, 'Delivery.judasproj'), cpp, '--project', path.join(build, 'judas_export')],
        {stdio: 'pipe'});
    return fs.readFileSync(cpp, 'utf8');
}
try {
    fs.cpSync(path.join(root, 'projects/native_delivery'), game, {recursive: true});
    const baseline = compile();
    assert.equal(baseline.match(/static double helper\d+\(/g)?.length, 1);
    assert.equal(baseline.match(/static const Program program\{/g)?.length, 3);
    // Run the actual generated contact callback, including exact thresholds
    // that are difficult to drive reliably with rigid bodies.
    function events(restores) {
        const driver = path.join(dir, 'event.cpp');
        const binary = path.join(dir, 'event');
        fs.writeFileSync(driver, `#include "game.cpp"
#include <cassert>
using namespace JudasFixed;
struct TestBody : Body { void setVelocity(float, float, float) override {} };
int main() {
    Instance timer(*entryFor("cccc121abb234456a1733a90c113549b"), 4002);
    assert(!timer.definition().needsBody());
    ModuleState shared;
    Motion motion{};
    motion.shared = &shared;
    assert(timer.tick(0.01, 0, 0, 0, nullptr, &motion));
    assert(timer.snapshot()[0] == 1 && shared.size() == 1 && shared.begin()->second == 1);
    motion.shared = nullptr;
    assert(!timer.tick(0.01, 0, 0, 0, nullptr, &motion));
    assert(timer.count() == 1 && timer.snapshot()[0] == 1);
    const auto *producer = entryFor("584ea124530703bace66a0d8a04061ba");
    assert(producer && producer->collision && producer->target(4005) == 4005);
    Contact c{{0,0,1}, {0,0,-4}, {1,2,3}, false, 180};
    Signal msg;
    producer->collision(c, msg);
    assert(msg.name.empty());
    c.available = true;
    c.normalImpulse = 179.99;
    producer->collision(c, msg);
    assert(msg.name.empty());
    c.normalImpulse = 180;
    c.relativeVelocity = {50,0,-3.99};
    producer->collision(c, msg);
    assert(msg.name.empty());
    c.relativeVelocity.z = -4;
    producer->collision(c, msg);
    assert(msg.name == "yard.contact" && msg.number("closing") == 4);
    assert(msg.number("normalImpulse") == 180 && msg.vectors.at("v").x == 50);
    assert(msg.vectors.at("point").z == 3);
    TestBody body;
    Instance guide(*entryFor("502a82fa73d9473cab963e6a7aa0213c"), 4004);
    assert(guide.subscription().empty());
    guide.start(body);
    assert(guide.subscription() == msg.name);
    guide.deliver(4005, msg);
    const auto prior = guide.snapshot();
    assert(prior[2] == 4 && prior[3] == 4005);
    msg.numbers.clear();
    try { guide.deliver(4003, msg); assert(false); } catch (Retry &) {}
    assert(guide.snapshot() == prior);
    guide.restore({}, 86);
    guide.start(body);
    assert(guide.subscription() == "${restores ? 'yard.contact' : ''}");
}`);
        execFileSync(process.env.CXX || 'c++', ['-std=c++17','-I'+path.join(root,'src'),driver,'-o',binary]);
        execFileSync(binary);
    }
    events(true);
    const guide = path.join(assets, 'guide.js');
    const original = fs.readFileSync(guide, 'utf8');
    fs.writeFileSync(guide, original.replace(/    restore\(\) \{[^}]*\}/, ''));
    assert.notEqual(compile(), baseline);
    events(false);
    fs.writeFileSync(guide, original.replace("world.entity('4003')", 'world.entity(dt)'));
    assert.throws(compile, /guide\.js:\d+:\d+: native-only: world.entity/);
    fs.writeFileSync(guide, original);
    const axles = path.join(assets, 'axles.js');
    const wheelSource = fs.readFileSync(axles, 'utf8');
    for (const predicate of ['child=>other.wheel', 'child=>child.wheel.enabled',
        'child=>child.unknown', 'child=>{return child.wheel;}', 'async child=>child.wheel']) {
        fs.writeFileSync(axles, wheelSource.replace('child=>child.wheel',predicate));
        assert.throws(compile, /axles\.js:\d+:\d+: native-only:/);
    }
    fs.writeFileSync(axles, wheelSource);
    for (const [from,to] of [['wheel?.settings','wheel.settings'],['??Infinity','??0'],
        ["world.entity('4010')", "world.entity('18446744073709551616')"]]) {
        assert.ok(original.includes(from));
        fs.writeFileSync(guide, original.replace(from,to));
        assert.throws(compile, /guide\.js:\d+:\d+: native-only:/);
    }
    fs.writeFileSync(guide, original);
    console.log('PASS strict child predicates, mount queries and invalid entity IDs');
    const contact = path.join(assets, 'contact.js');
    const source = fs.readFileSync(contact, 'utf8');
    for (const [from, to] of [
        ['normalImpulse==null||',''], ['onCollisionEnter','onCollisionStay'],
        ['signals.emit', 'signals.send'], ['{v,point,closing,normalImpulse}', '{...v}'],
        ['closing<4', 'closing<=4'], ['relativeVelocity:v', 'unknown:v']
    ]) {
        assert.ok(source.includes(from));
        fs.writeFileSync(contact, source.replace(from, to));
        assert.throws(compile, /contact\.js:\d+:\d+: native-only:/);
    }
    fs.writeFileSync(contact, source);
    console.log('PASS collision guards, payload, sender, restore subscriptions and strict event diagnostics');
    const extra = path.join(assets, 'extra.js');
    fs.writeFileSync(extra, 'export default class Extra { update() {} }');
    assert.equal(compile(), baseline); // no sidecar yet
    const meta = extra + '.judasmeta';
    fs.writeFileSync(meta, 'JudasAssetMeta 1\nid "0123456789abcdef0123456789abcdef"\ntype script\nsource "Assets/extra.js"\n');
    assert.throws(compile, /extra\.js:1:\d+: native-only:/);
    fs.copyFileSync(path.join(assets, 'guide.js'), extra); // same class name, different asset ID
    const expanded = compile();
    assert.equal(expanded.match(/static const Program program\{/g)?.length, 4);
    assert.equal(expanded.match(/static double helper\d+\(/g)?.length, 1);
    fs.unlinkSync(meta);
    assert.equal(compile(), baseline);
    const steering = path.join(assets, 'steering.js');
    fs.appendFileSync(steering, '\n// Revised helper\n');
    assert.notEqual(compile(), baseline);
    fs.unlinkSync(steering + '.judasmeta');
    assert.throws(compile, /expected registered scalar helper/);
    console.log('PASS registry additions, removals, strict diagnostics and shared dependency identity');
} finally {
    fs.rmSync(dir, {recursive: true, force: true});
}
