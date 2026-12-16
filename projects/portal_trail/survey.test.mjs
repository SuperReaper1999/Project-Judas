// Use the exact authored rules. Synthetic coordinates never enter the shipped provider.
import assert from 'node:assert/strict';
import {readFileSync} from 'node:fs';
const source = readFileSync(new URL('./survey.js', import.meta.url));
const moduleUri = text => 'data:text/javascript;base64,' + Buffer.from(text).toString('base64');
const {eligible, locate, observe, validProfile, maxAge, radius, maxError} =
    await import(moduleUri(source));
const geo = {lon: 0, lat: 0, eastScale: 100000, northScale: 100000,
             min: {x: -250, z: -300}, max: {x: 200, z: 200}};
const sites = [{x: 20, z: -50, id: 'north'}, {x: 20, z: 50, id: 'south'}];
const first = {state: 'ready', latitude: .0005, longitude: .0002, accuracy: 5, sampleMs: 3000, ageMs: 1};
const read = (changes, last, sealed=[]) => observe(geo, sites, sealed, last, {...first, ...changes});
const one = read({});
assert.equal(one.target.id, 'north');
assert.equal(one.ready, false);
assert.equal(read({}, one).ready, false);
const two = read({sampleMs: 4000}, one);
assert(two.ready);
assert.equal(eligible(sites, [], two.point, 0), two.target);
assert.equal(read({sampleMs: 4000, ageMs: maxAge}, two).ready, true);
assert.equal(read({sampleMs: 4000}, two, ['north']).ready, false);
assert.equal(eligible(sites, ['north'], two.point, 0), null);
assert.equal(eligible(sites, [], {x: 20+radius-4, z: -50}, 5), null);
assert.equal(eligible(sites, [], {x: 20+radius-5, z: -50}, 5).id, 'north');
// An on-map centre remains useful even when the uncertainty circle is
// much too large to seal a portal, or if the portal was already sealed.
assert.deepEqual(locate(geo, first).point, two.point);
assert.deepEqual(locate(geo, {...first, accuracy: 80}).point, two.point);
assert.equal(locate(geo, {...first, longitude: .002}).point.x, 200);
assert.equal(locate(geo, {...first, longitude: .0021}).point, null);
assert.equal(locate(geo, {...first, ageMs: maxAge + 1}), null);
for (const provider of ['network', 'fused']) {
    const estimate = {...first, provider, accuracy: 1};
    delete estimate.state;
    const waiting = {state: 'listening', estimate};
    assert.deepEqual(locate(geo, waiting).point, two.point);
    assert.equal(locate(geo, waiting).provider, provider);
    assert.equal(locate(geo, {...first, estimate}).provider, 'gps');
    assert.equal(locate(geo, {...first, ageMs: maxAge+1, estimate}).provider, provider);
    for (const state of ['inactive', 'disabled', 'approximate', 'revoked', 'denied'])
        assert.equal(locate(geo, {...waiting, state}), null);
    for (const patch of [{ageMs: maxAge+1}, {ageMs: -1}, {accuracy: 0}, {sampleMs: NaN},
                         {latitude: 91}, {longitude: Infinity}, {provider: 'gps'}])
        assert.equal(locate(geo, {...waiting, estimate: {...estimate, ...patch}}), null);
    const interrupted = observe(geo, sites, [], two, waiting);
    assert.equal(interrupted.ready, false);
    assert.equal(observe(geo, sites, [], interrupted, waiting).ready, false);
    assert.equal(read({sampleMs: 5000}, interrupted).ready, false);
}
let cases = 0;
for (const patch of [
    {ageMs: -1}, {ageMs: maxAge+1}, {ageMs: NaN}, {sampleMs: 0}, {sampleMs: 3999},
    {sampleMs: Infinity}, {longitude: 181}, {latitude: -91}, {longitude: NaN}, {latitude: Infinity},
    {longitude: .002}, {latitude: .00021, sampleMs: 4000}, {sampleMs: 4500, latitude: -.0005},
    {accuracy: 0}, {accuracy: undefined}, {accuracy: NaN}, {accuracy: maxError+.01},
    ...['inactive','disabled','unavailable','listening','invalid','denied','revoked','approximate','stale']
        .map(state => ({state}))
]) {
    const bad = read({sampleMs: 5000, ...patch}, two);
    assert.equal(bad.ready, false);
    assert.equal(bad.point, null);
    assert.equal(read({sampleMs: 6000}, bad).ready, false);
    assert.equal(eligible(sites, [], sites[1], 0).id, 'south');
    cases++;
}
assert(!read({sampleMs: 8000}, two).ready);
assert(!read({sampleMs: 4100}, two).ready);
assert(validProfile({sealed:['north']}, sites));
for (const value of [{sealed:['north','north']},{sealed:['west']},{sealed:[1]},null,{}])
    assert(!validProfile(value, sites));
// Exercise the real action boundary. Force the permission change between
// drawing an enabled button and processing its click, with the drone parked
// at the same site. The emulator separately checks the real OS dialogs.
const services = moduleUri(`
    export const device = {}, ui = {}, world = {}, WorldMap = {}, console = {log() {}};
    export const permissions = {status: () => device.grant};
    export const gps = {start: options => { device.options = options; return device.sample; },
        read: () => device.sample, stop: () => device.stopped = true};
    export const saves = {save: () => ++device.saves};
`);
const tile = moduleUri('export const geo=' + JSON.stringify(geo) + ', sites=' + JSON.stringify(sites) + ', textures={};');
const {device} = await import(services);
const script = readFileSync(new URL('./patrol.js', import.meta.url), 'utf8')
    .replace("'judas'", "'" + services + "'")
    .replace("'./tile.js'", "'" + tile + "'")
    .replace("'./survey.js'", "'" + moduleUri(source) + "'");
const {default: Patrol} = await import(moduleUri(script));
for (const loss of [{state: 'revoked'}, {state: 'granted', precision: 'approximate'}, {state: 'denied'}]) {
    const patrol = new Patrol();
    patrol.touch = {...sites[0]};
    patrol.active = true;
    Object.assign(device, {sample: first, stopped: false, saves: 0, grant: {state: 'granted', precision: 'precise'}});
    patrol.checkGps(device.grant);
    assert.equal(device.options.estimates, true);
    device.sample = {...first, sampleMs: 4000};
    patrol.checkGps(device.grant);
    assert.equal(patrol.target().id, 'north');
    device.grant = loss;
    patrol.seal();
    assert.equal(device.stopped, true);
    assert.equal(patrol.markerSource(), '');
    assert.deepEqual(patrol.sealed, []);
    assert.equal(device.saves, 0);
    patrol.seal(); // A new, explicit touch action is still allowed.
    assert.deepEqual(patrol.sealed, ['north']);
    assert.equal(device.saves, 1);
}
console.log('PASS GPS/estimate markers, permission loss at seal, touch/GPS eligibility, profiles and', cases, 'invalidations');
