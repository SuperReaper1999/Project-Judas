// Use the exact authored rules. Synthetic coordinates never enter the shipped provider.
import assert from 'node:assert/strict';
import {readFileSync} from 'node:fs';
const source = readFileSync(new URL('./survey.js', import.meta.url));
const {eligible, observe, validProfile, maxAge, radius, maxError} =
    await import('data:text/javascript;base64,' + source.toString('base64'));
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
console.log('PASS touch/GPS eligibility, unique samples, profile validation and', cases, 'invalidations');
