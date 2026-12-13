export function parseNumbers() {
    const text = ['','  -25.5px','0xFa','0b1101','0o371','\u00a0+13e2\ufeff','Inf','Infinity','-Infinity','-0','.125e+','0x','+0b1','12_000','3e-5'];
    function show(x) { return Object.is(x,-0) ? '-zero' : String(x); }
    return [text.map(v=>[show(Number(v)),show(parseFloat(v)),show(parseInt(v)),isFinite(v),isNaN(v)]),
        Number.parseInt('077'),Number.parseInt('0x1e',16),Number.parseInt('0X10',10),
        Number.parseInt('-11',2), Number.parseFloat('-4.5t'), Number.parseInt('xyz',36),
        Number.isNaN(parseInt('1',37)),Number.isNaN('abc'),Number.isFinite('3')];
}

export function constants() {
    const values = [Number.MAX_SAFE_INTEGER,Number.MIN_SAFE_INTEGER,Number.EPSILON,Number.MIN_VALUE,
        Number.MAX_VALUE,Number.POSITIVE_INFINITY,Number.NEGATIVE_INFINITY,Number.NaN,
        Math.PI, Math.E, Math.LN2, Math.LN10, Math.LOG10E, Math.LOG2E, Math.SQRT2, Math.SQRT1_2];
    return [values.map(x => String(x)), Math.clz32(0), Math.clz32(-5), Math.clz32(0x200),
        [Math.cosh(0),Math.sinh(0),Math.tanh(0),Math.asinh(0),Math.acosh(1),Math.atanh(0)],
        Math.expm1(0), Math.log1p(0), Math.hypot(3,4,12), Number.isNaN(1 ** Infinity),
        Object.is(Math.min(0,-0),-0),Object.is(Math.max(-0,0),0),Object.is(Math.round(-.5),-0),
        Object.is(Math.round(-0),-0), Math.random()>=0 && Math.random()<1];
}

export function formatNumbers() {
    const values = [0,-0,1,1.25,2.5,-2.5,123.456,-0.0625,0.000000125,1.23e21];
    const errors = [];
    for (const fn of [()=>1..toString(1), ()=>1..toPrecision(0), ()=>1..toFixed(101), ()=>1..toExponential(-1)]) {
        try { fn(); } catch (e) { errors.push(e.name); }
    }
    return [values.map(x=>[x.toFixed(),x.toFixed(1),x.toExponential(2),x.toPrecision(2),x.toPrecision(5)]),
        (250).toString(16),(-33).toString(2), (42.5).toString(2), 1295..toString(36),
        0xff000000.toString(16), errors];
}
