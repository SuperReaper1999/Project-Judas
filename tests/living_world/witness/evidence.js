import {deliver,restoreMemory} from './memory.js';

function key(value) {
    return typeof value === 'string' && value.length > 0 && value.length <= 64 &&
           /^[A-Za-z0-9_.:-]+$/.test(value);
}

function integer(value) {
    return Number.isSafeInteger(value) && value >= 0;
}

function fields(value, names) {
    return value && typeof value === 'object' && !Array.isArray(value) &&
           Object.keys(value).length === names.length && names.every(n => Object.hasOwn(value,n));
}

// The companion owns only provenance. The original ledger validates all base
// fields, capacity, chronology and uniqueness and can still load v1 directly.
export function restoreWitnessMemory(data, owner, capacity, lifetime) {
    if (data?.version !== 2) return restoreMemory(data,owner,capacity,lifetime);
    if (!Array.isArray(data.records) || data.records.length > 64)
        throw Error('Invalid witness records');
    const records = data.records.map(row => {
        if (!row || !Object.hasOwn(row,'source')) return row;
        if (!key(row.source) || !key(row.witness) ||
            !Number.isFinite(row.confidence) || row.confidence <= 0 || row.confidence > 1 ||
            (row.witness === owner ? row.source !== owner || row.confidence !== 1 : row.source === owner))
            throw Error('Invalid witness provenance');
        const {source,witness,confidence,...base} = row;
        return base;
    });
    const book = restoreMemory({...data,version:1,records},owner,capacity,lifetime);
    book.version = 2;
    book.records = data.records.map(row=>({...row}));
    return book;
}

// Shared game stream: sequence and tick belong to the original event.
// The receiver supplies its own policy delta. Never transmit a trust balance.
function remember(book, event, source, witness, confidence, delta) {
    if (!event || !integer(event.sequence) || !event.sequence || !key(event.target) ||
        !key(event.kind) || !integer(event.tick) || event.tick > book.tick ||
        book.tick-event.tick >= book.lifetime || !key(source) || !key(witness) ||
        !Number.isFinite(delta) || Math.abs(delta)>1 ||
        !Number.isFinite(confidence) || confidence<=0 || confidence>1) return false;
    const last = book.records[book.records.length-1];
    if (event.sequence <= book.sequence || (last && event.tick < last.tick)) return false;
    // Age from occurrence, including time spent in transit.
    const atEvent = {...book,tick:event.tick};
    if (!deliver(atEvent,event.sequence,event.target,event.kind,delta*confidence)) return false;
    book.records = atEvent.records;
    book.sequence = atEvent.sequence;
    book.version = 2;
    Object.assign(book.records[book.records.length-1],{source,witness,confidence});
    return true;
}

// Call synchronously at the occurrence, with this NPC's own AISenses sample.
export function witnessEvent(book, event, sample, range, delta) {
    if (event?.tick !== book.tick || sample?.cached !== false || sample.stale !== false ||
        sample.age !== 0 || !Number.isFinite(range) || range<0 ||
        !Array.isArray(sample.targets) || !sample.targets.some(t =>
            t.entityId === event.target && t.visible === true &&
            Number.isFinite(t.distance) && t.distance>=0 && t.distance<=range)) return false;
    return remember(book,event,book.owner,book.owner,1,delta);
}

export function reportFor(book, target) {
    const row = book.records.find(r => r.target === target);
    if (!row?.witness) return null;
    return {sequence:row.sequence,tick:row.tick,target,kind:row.kind,
            witness:row.witness,confidence:row.confidence};
}

// sender is the engine's senderId, after the game checks the recipient policy.
export function hearReport(book, sender, report, reliability, delta) {
    if (!fields(report,['sequence','tick','target','kind','witness','confidence']) ||
        sender === book.owner || report.witness === book.owner ||
        !Number.isFinite(report.confidence) || report.confidence<=0 || report.confidence>1 ||
        !Number.isFinite(reliability) || reliability<=0 || reliability>1) return false;
    return remember(book,report,sender,report.witness,report.confidence*reliability,delta);
}
