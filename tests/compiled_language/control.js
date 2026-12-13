// Author scripts in this suite also run in the ordinary QuickJS player.
// The runner compares each observation across a full scene reload.
export function selection() {
    const seen = [];
    const token = n => (seen.push(n), n);
    for (const choice of [2, 4, '4', 7, 0]) {
        switch (token(choice)) {
        case token(2):
            seen.push('first');
            // fall through
        default:
            seen.push('default');
            break;
        case token(4):
            seen.push('four');
            continue;
        case token(7): {
            const value = 2 * choice;
            seen.push(value);
        }
        }
        seen.push('after');
    }
    return seen;
}

export function hoisting() {
    const before = typeof total;
    if (before === 'undefined') {
        var total = 5;
    }
    var total;
    const fromVar = [], fromLet = [];
    for (var i = 0; i < 3; i++) {
        let point = ++total;
        fromVar.push(() => i);
        fromLet.push(() => point);
    }
    var value;
    for (value of [8, 7]) total += value;
    return [before, total, value, i, fromVar.map(f => f()), fromLet.map(f => f())];
}

export function labelled() {
    const visits = [];
    let n = 0;
    outer: do {
        ++n;
        for (const k of [0, 1, 2]) {
            try {
                if (n === 2) continue outer;
                if (n === 4) break outer;
                if (k === 1) continue;
                visits.push(n * 10 + k);
            } finally {
                visits.push(-n);
            }
        }
    } while (n < 5);
    done: {
        visits.push('done');
        break done;
        visits.push('bad');
    }
    return visits;
}

export function cleanup() {
    const trace = [];
    function work() {
        for (let i = 0; i <= 3; ++i) {
            try {
                switch (i) {
                case 0: continue;
                case 1: break;
                case 2: return 3;
                }
                trace.push('after switch');
            } finally {
                trace.push(i);
            }
        }
    }
    function override() {
        try { return 'old'; }
        finally { return 'new'; }
    }
    return [work(), trace, override()];
}

export function enumeration() {
    const obj = {z: 5, 9: 4, 2: 0, remove: true, name: 'bob'};
    const seen = [];
    for (const field in obj) {
        if (field === '2') delete obj.remove;
        seen.push(field, obj[field]);
    }
    for (const field in null) seen.push(field);
    for (const index in ['a', 'b']) seen.push(index);
    let last;
    for (last in 'abc') seen.push(last);
    return [seen, last];
}

export function temporal() {
    const log = [];
    const sample = () => value;
    try { log.push(sample()); } catch (e) { log.push(e.name); }
    let value = 9;
    const list = [1];
    try { for (const list of list) log.push(list); }
    catch (e) { log.push(e.name); }
    log.push(sample());
    try {
        switch (2) {
            case 1: let a = 7; break;
            case 2: log.push(a);
        }
    } catch (e) { log.push(e.name); }
    function defaults(a = b, b = 1) { return a + b; }
    try { defaults(); } catch (e) { log.push(e.name); }
    return log;
}

export function unpacking() {
    let reads = 0;
    const record = { get value() { reads++; return [3, 7]; }, tag: 6, name: 'Ada' };
    const field = () => (reads++, 'value');
    const {[field()]: [a, ...xs], extra = 8, ...remaining} = record;
    const [head, , ...tail] = new Set(['a', 'b', 'c', 'd']);
    const [emoji, ...rest] = '🔥ab';
    const cursor = new Map([[1,'a'],[2,'b'],[3,'c']]).values();
    const [next] = cursor;
    const [x] = [];
    const [y = 2] = [];
    return [reads,a,xs,extra,remaining,head,tail,emoji,rest,next,[...cursor],typeof x,y];
}

export function reassignment() {
    const target = {};
    let v, rest, name, more;
    const original = {x: 4, tag: 'a', y: 6};
    const same = ({x:target.x, name='missing', ...rest} = original);
    [v = 3, target.y, ...more] = [undefined, 8, 5, 6];
    let sum = 0;
    for ([target.k,v] of [[1,2],[3,4]]) sum += target.k * v;
    return [target, v, rest, name, more, sum, original === same];
}

export function chain() {
    let events = 0;
    const absent = null, present = {id:3, get(x) { return x + this.id; }};
    const tick = () => ++events;
    const a = absent?.[tick()]?.(tick());
    const b = absent?.foo[tick()];
    const c = present?.['get'](tick());
    const d = present.missing?.(tick());
    const e = delete absent?.[tick()];
    const f = (void tick(), events);
    let type;
    try { type = (absent?.foo).test; } catch (error) { type=error.name; }
    return [typeof unknownGlobal, typeof a, typeof b, c, typeof d, e, f, type, events];
}
