function fold(items, n, visit) {
    const current = items[n];
    return n > 0 ? visit(current) + fold(items, n - 1, visit) : visit(current);
}

export function activationLifetime() {
    const slots = [];
    let sum = 0;
    for (let i = 0; i < 6; ++i) {
        const record = {value:i};
        slots.push(() => ++record.value);
    }
    const a = fold(slots, 5, fn => (sum += fn()));
    const b = slots.map(fn => fn());
    return [a, b, sum];
}

export function indexCases() {
    const values = [1,,3];
    Object.setPrototypeOf(values, {get 1(){ return this[0] + 40; }});
    Object.defineProperty(values, 2, {get(){ return this[0] + 50; }});
    values[-2] = 42;
    values[0.5] = 17;
    values[NaN] = 21;
    const view = new Uint8Array([7,8]);
    return [values[-0], values[1], values[2], values[-2], values[0.5], values[NaN],
            view[-0], view[1], view[2] === undefined];
}
