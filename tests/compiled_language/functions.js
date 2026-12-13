export function callableIdentity() {
    const factorial = function recurse(n) { return n > 1 ? n * recurse(n - 1) : 1; };
    const pair = (x, y = 7, ...extra) => [x, y, extra];
    function strict(a, b) {
        const captured = () => [arguments.length, arguments[1], [...arguments]];
        a = 41;
        arguments[1] = 9;
        let status;
        try { void arguments.callee; } catch (e) { status = e.name; }
        return [a, b, arguments[0], captured(), Array.isArray(arguments), status];
    }
    return [factorial.name, factorial.length, factorial(6), pair.name, pair.length,
            pair(5), strict.name, strict.length, strict(2, 3, 4)];
}

export function constructors() {
    function Entry(x, y) {
        this.coords = [x, y];
        this.owner = () => new.target.name;
    }
    Entry.prototype.total = function() { return this.coords[0] + this.coords[1]; };
    const Bound = Entry.bind({wrong:true}, 2);
    const entry = new Bound(4);
    const asList = {0:'A', 1:'B', length:2};
    function join(a, b) { return this.prefix + a + b; }
    const other = Reflect.construct(Entry, asList, class NewOwner {});
    return [entry.total(), entry.owner(), entry instanceof Entry, entry instanceof Bound,
        entry.constructor === Entry, Bound.length, Bound.name, other.owner(),
        join.apply({prefix:'-'}, asList), Reflect.apply(join, {prefix:'+'}, asList), Array.from(asList)];
}

export function fields() {
    const events = [];
    const key = letter => (events.push(letter), 'field' + letter);
    class Root {
        constructor(value = 1) { this.value = value; this.kind = new.target.name; }
        get weight() { return this.value * 2; }
        static hint() { return this.name; }
        score(x) { return x + this.value; }
    }
    let times = 0;
    const resolve = () => (++times, Root);
    const Child = class extends resolve() {
        static [key('a')] = (events.push('init'), 3);
        [key('b')] = this.value + 1;
        static { events.push(this.fielda); }
        static describe() { return super.hint(); }
        constructor(x) { super(x); }
        read() { return [this.kind, super.weight, this.fieldb, super['score'](5)]; }
    };
    const a = new Child(2), b = new Child(4);
    return [events, times, Child.describe(), Child.length, a.read(), b.read(), a instanceof Root];
}

export function superRules() {
    class Factory {
        constructor(x) { return {id:x}; }
    }
    class Default extends Factory { flag = 4; }
    class Explicit extends Factory {
        flag = this.id + 5;
        constructor(x) { super(x); this.twice = this.flag * 2; }
    }
    const errors = [];
    const before = class extends Factory { constructor() { this.x = 2; super(1); } };
    const twice = class extends Factory { constructor() { super(1); super(2); } };
    const never = class extends Factory { constructor() {} };
    const primitive = class extends Factory { constructor() { return 5; } };
    const arrow = () => 4;
    for (const C of [before, twice, never, primitive, arrow]) {
        try { new C(); } catch (e) { errors.push(e.name); }
    }
    try { Factory(3); } catch (e) { errors.push(e.name); }
    return [new Default(9), new Explicit(4), errors];
}

export function computedOrder() {
    let counter = 0;
    const obj = { [++counter]: ++counter, [++counter]: ++counter };
    const classes = [];
    for (let i = 0; i < 3; ++i) {
        classes.push(class Local { [i] = i + 10; self() { return Local; } });
    }
    return [obj, classes.map(C => [new C(), new C().self() === C])];
}
