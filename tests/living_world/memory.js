// One ledger per NPC. The game supplies ordered deliveries and decides their meaning.
function requireValid(ok) {
    if (!ok) throw Error('Invalid experience, clock or relationship snapshot');
}
function key(value) {
    return typeof value === 'string' && value.length > 0 && value.length <= 64 &&
           /^[A-Za-z0-9_.:-]+$/.test(value);
}
function fields(value, names) {
    return value && typeof value === 'object' && !Array.isArray(value) &&
           Object.keys(value).length === names.length && names.every(n => Object.hasOwn(value,n));
}
function integer(value) {
    return Number.isSafeInteger(value) && value >= 0;
}

export function createMemory(owner, capacity, lifetime) {
    requireValid(key(owner) && integer(capacity) && capacity >= 1 && capacity <= 64 &&
                 integer(lifetime) && lifetime > 0);
    return {version:1, owner, capacity, lifetime, tick:0, sequence:0, records:[]};
}

// Restoring never runs the game's relationship policy or replays an event.
export function restoreMemory(data, owner, capacity, lifetime) {
    const out = createMemory(owner, capacity, lifetime);
    requireValid(fields(data,['version','owner','capacity','lifetime','tick','sequence','records']) &&
        data.version === 1 && data.owner === owner && data.capacity === capacity &&
        data.lifetime === lifetime && integer(data.tick) && integer(data.sequence) &&
        Array.isArray(data.records) && data.records.length <= capacity);
    for (const row of data.records) {
        requireValid(fields(row,['target','kind','sequence','tick','trust']) &&
            key(row.target) && key(row.kind) && integer(row.sequence) &&
            row.sequence > out.sequence && row.sequence <= data.sequence &&
            integer(row.tick) && row.tick >= out.tick && row.tick <= data.tick &&
            data.tick - row.tick < lifetime &&
            Number.isFinite(row.trust) && Math.abs(row.trust) <= 1 &&
            !out.records.some(other => other.target === row.target));
        out.records.push({...row});
        out.sequence = row.sequence;
        out.tick = row.tick;
    }
    requireValid(out.sequence === data.sequence || out.records.length === 0);
    out.tick = data.tick;
    out.sequence = data.sequence;
    return out;
}

export function advanceMemory(book, tick) {
    requireValid(integer(tick) && tick >= book.tick);
    book.tick = tick;
    while (book.records.length && tick - book.records[0].tick >= book.lifetime)
        book.records.shift();
}

export function trustFor(book, target) {
    const row = book.records.find(r => r.target === target);
    return row ? row.trust * (1 - (book.tick - row.tick) / book.lifetime) : 0;
}

export function deliver(book, sequence, target, kind, delta) {
    requireValid(integer(sequence) && sequence > 0 && key(target) && key(kind) &&
                 Number.isFinite(delta) && Math.abs(delta) <= 1);
    if (sequence <= book.sequence) return false;
    const trust = Math.max(-1, Math.min(1, trustFor(book,target) + delta));
    book.records = book.records.filter(r => r.target !== target);
    if (book.records.length === book.capacity) book.records.shift();
    book.records.push({target,kind,sequence,tick:book.tick,trust});
    book.sequence = sequence;
    return true;
}
