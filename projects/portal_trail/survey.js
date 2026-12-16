// Shared objective rules. The accuracy circle has to fit inside the portal.
// The game stores portal IDs only. A GPS observation is never a saved reward.
export const radius = 35;
export const maxAge = 3000;
export const maxError = 12;

export function distance(a, b) {
    return Math.hypot(a.x - b.x, a.z - b.z);
}

export function eligible(sites, sealed, point, error) {
    if (!point || !Number.isFinite(error) || error < 0 || error > maxError) return null;
    return sites.find(s => !sealed.includes(s.id) && distance(point, s) + error <= radius) || null;
}

export function project(geo, reading) {
    return {
        x: (reading.longitude - geo.lon) * geo.eastScale,
        z: (geo.lat - reading.latitude) * geo.northScale
    };
}

export function observe(geo, sites, sealed, previous, reading) {
    function reject(reason) {
        return {reason, point: null, target: null, ready: false};
    }
    if (!reading || reading.state !== 'ready') return reject(reading?.state || 'unavailable');
    const {sampleMs, ageMs, accuracy, latitude, longitude} = reading;
    if (![sampleMs, ageMs, accuracy, latitude, longitude].every(Number.isFinite) ||
        Math.abs(latitude) > 90 || Math.abs(longitude) > 180 ||
        sampleMs <= 0 || ageMs < 0 || accuracy <= 0) return reject('invalid');
    if (ageMs > maxAge) return reject('stale');
    if (accuracy > maxError) return reject('coarse');
    const point = project(geo, reading);
    if (point.x - accuracy < geo.min.x || point.x + accuracy > geo.max.x ||
        point.z - accuracy < geo.min.z || point.z + accuracy > geo.max.z) return reject('outside');
    const target = eligible(sites, sealed, point, accuracy);
    let ready = false;
    if (previous?.point) {
        const dt = sampleMs - previous.sampleMs;
        const shift = distance(previous.point, point);
        if (dt < 0 || (dt === 0 && (shift !== 0 || accuracy !== previous.accuracy)))
            return reject('invalid');
        if (dt < maxAge && shift > previous.accuracy + accuracy + 8 * dt / 1000)
            return reject('jump');
        // Repeated polls of one sample never count as a second observation.
        if (target && target.id === previous.target?.id)
            ready = dt === 0 ? previous.ready : dt <= maxAge && dt >= 250;
    }
    return {point, accuracy, sampleMs, target, ready, reason: !target ? 'tracking' : ready ? 'inside' : 'confirming'};
}

export function validProfile(data, sites) {
    if (!data || !Array.isArray(data.sealed) || data.sealed.length > sites.length) return false;
    return data.sealed.every((id, i) => sites.some(s => s.id === id) && data.sealed.indexOf(id) === i);
}
