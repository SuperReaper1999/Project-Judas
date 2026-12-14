// A small non-scalar native workload. Exercise target ICU data as well as C++.
export function run() {
    const scores = new Uint16Array([12, 5]);
    scores[1] += scores[0];
    return [scores[1], 'e\u0301'.normalize(), /\p{Script=Greek}/u.test('\u03a9'),
        Number('1.5e1'), Number('1e-400') === 0, Number('1e400') === Infinity];
}
