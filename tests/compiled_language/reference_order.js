// Grouping keeps a reference, while comma expressions return detached values.
export function groupedReferences() {
    const log = [];
    const actor = {
        score: 7,
        read() { return this?.score ?? -1; },
        tag(parts) { return this.score + parts[0]; }
    };
    log.push((actor.read)(), ((actor['read']))(), (actor?.read)?.(), (0, actor.read)(),
             (actor.tag)`m`, typeof (absent));
    (actor.score) = 9;
    (actor.score) += 2;
    log.push((actor.score)++, ++(actor['score']), delete (actor.score), 'score' in actor);
    const missing = null;
    (missing?.read)?.(log.push('skipped'));
    try { (missing?.read)(log.push('evaluated')); } catch (e) { log.push(e.name); }
    return log;
}

export function fieldInitialization() {
    const log = [];
    class Base {
        #speed = (log.push('base'), 11);
        constructor({v = this.#speed}) { log.push(v); }
    }
    class Child extends Base {
        package = (log.push('child'), 'ok');
        constructor(data = (log.push('arg'), {get v() { log.push('get'); }})) {
            super(data);
            log.push(this.package);
        }
    }
    new Child();
    return log;
}

export function lengthConversions() {
    const log = [];
    for (const mode of ['assign','define','reflect']) {
        const a = [1,2,3];
        let calls = 0;
        const size = {valueOf(){ return ++calls; }};
        try {
            if (mode === 'assign') a.length = size;
            if (mode === 'define') Object.defineProperty(a,'length',{value:size});
            if (mode === 'reflect') Reflect.defineProperty(a,'length',{value:size});
        } catch (e) { log.push(e.name); }
        log.push(calls, a.length);
    }
    const list = [5,6];
    const count = {valueOf(){log.push('toNumber'); Object.freeze(list); return 1;}};
    try { list.length = count; } catch (e) { log.push(e.name); }
    return [list, log];
}

export function visitReviverArray() {
    const trace = [];
    const state = JSON.parse('[1,2]', function(key, value) {
        if (key === '0' && value === 1)
            this[1] = new Proxy([,3],{get(t,k){trace.push('read:'+k);return t[k];}});
        trace.push(key);
        return value;
    });
    return [trace, state];
}

export function deletionOrder() {
    const events = [], missing = null, obj = {key:5};
    const log = x => { events.push(x); return 'key'; };
    const results = [delete missing?.key, delete missing?.[log('unreachable')],
        delete (missing?.deep.key), delete obj?.[log('key')], delete log('value'),
        delete (0, obj), delete (1+2)];
    try { delete (missing?.deep).key; } catch (e) { events.push(e.name); }
    return [events, results, obj];
}

export function receiverLengthLocks() {
    const out = [];
    for (const mode of ['prototype', 'receiver', 'freeze', 'late', 'resize']) {
        const base = [1, 2], list = [5, 6, 7], log = [];
        if (mode === 'prototype') Object.defineProperty(base, 'length', {writable:false});
        if (mode === 'receiver') Object.defineProperty(list, 'length', {writable:false});
        const value = {valueOf() {
            log.push('size');
            if (mode === 'freeze') Object.freeze(list);
            if (mode === 'late') Object.defineProperty(list, 'length', {writable:false});
            if (mode === 'resize') list[5] = 1;
            return 3;
        }};
        out.push([Reflect.set(Object.create(base), 'length', value, list), log, list,
                  Object.getOwnPropertyDescriptor(list, 'length').writable]);
    }
    return out;
}

export function forwardedArrayLength() {
    const items = [1,2,3], log = [];
    const receiver = new Proxy(items, {
        defineProperty(target, key, change) {
            log.push(Object.keys(change));
            return Reflect.defineProperty(target, key, change);
        }
    });
    const size = {valueOf(){ log.push('size'); return 2; }};
    let outcome;
    try { outcome = Reflect.set([], 'length', size, receiver); }
    catch (e) { outcome = e.name; }
    return [outcome, items, log, Object.getOwnPropertyDescriptor(items,'length').writable];
}
