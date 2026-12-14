export function parseNumbers() {
    const text = ['','  -25.5px','0xFa','0b1101','0o371','\u00a0+13e2\ufeff','Inf','Infinity','-Infinity','-0','.125e+','0x','+0b1','12_000','3e-5'];
    function show(x) { return Object.is(x,-0) ? '-zero' : String(x); }
    return [text.map(v=>[show(Number(v)),show(parseFloat(v)),show(parseInt(v)),isFinite(v),isNaN(v)]),
        Number.parseInt('077'),Number.parseInt('0x1e',16),Number.parseInt('0X10',10),
        Number.parseInt('-11',2), Number.parseFloat('-4.5t'), Number.parseInt('xyz',36),
        Number.isNaN(parseInt('1',37)),Number.isNaN('abc'),Number.isFinite('3')];
}

export function numericOptions() {
    const log=[];
    const hook=(id,x)=>({[Symbol.toPrimitive](hint){log.push(id+':'+hint);return x;}});
    const check=fn=>{try{return String(fn());}catch(e){return e.name;}};
    const values=[];
    for(const key of ['toString','toPrecision','toFixed','toExponential','valueOf','toLocaleString']){
        for(const x of [1.25,NaN,new Number(42),'not numeric']) {
            for(const n of [2,0n,undefined]){
                values.push(check(()=>Number.prototype[key].call(x,hook('n',n))));
            }
        }
    }
    return [values,check(()=>parseInt(hook('input','ff'),hook('base',16))),
        check(()=>parseInt(hook('input',Symbol()),hook('bad',2))),
        check(()=>parseFloat(hook('decimal','2.5px'),hook('ignored',0))),
        check(()=>NaN.toExponential(1n)),check(()=>Infinity.toPrecision(Symbol())),log];
}

export function exponentBoundaries() {
    const out=[];
    let x=Number.MIN_VALUE;
    for(let i=-1074;i<=1023;++i) {
        if(i%37===0||i===-1017||i===-1022||i===1023)
            out.push([i,String(x),x.toExponential(),(-x).toExponential()]);
        x*=2;
    }
    return out;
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

export function radixBoundaries() {
    const values=[.1,.25,.8,1/3,-3.4,23.3,Number.EPSILON,2**-1022,Number.MIN_VALUE,
        Number.MAX_VALUE,Number.MAX_SAFE_INTEGER,2**53,2**64,1e23];
    const input=['01011010011010001100001010000011000000011110101000011011',
        '1'+'0'.repeat(52)+'1','1'+'0'.repeat(51)+'11','1'.repeat(1024),
        '1'+'0'.repeat(1024),'0'.repeat(1200)+'1111'];
    return [
        values.map(x=>[2,3,5,8,16,24,32,36].map(base=>x.toString(base))),
        input.map(text=>[String(parseInt(text,2)),String(Number('0b'+text)),
            String(parseInt('-'+text+'x',2)),String(Number('0b'+text+'x'))]),
        ['1ffffffffffffff','1ffffffffffffff0','23456789ab01234567','f'.repeat(257)]
            .map(h=>[String(Number('0x'+h)),String(parseInt(h,16))]),
        [-1,1].map(sign=>[String(parseInt(sign+'202672483982837487236546',10)),
            String(parseInt(sign+'abc123xyz789',36))]),
        String(Number('0o765432123456701234567')),
    ];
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

export function decimalIdentifiers() {
    const lower=Number.MIN_SAFE_INTEGER,upper=Number.MAX_SAFE_INTEGER;
    const values=[-0,-1,0,18,8001,999999,1000000,1000000.5,-2147483648,4294967296,
        lower-3,lower-1,lower,lower+1,upper-1,upper,upper+1,upper+3,1e20,1e21];
    const names=values.map(x=>[String(x),x.toString(),x.toExponential(),
        new String(x).valueOf(),Object.keys({[x]:x})[0]]);
    const seen=[];
    const obj={[Symbol.toPrimitive](hint) {seen.push(hint);return 8001;}};
    const raw='text\u0000\ud800';
    const symbol=Symbol('id');
    let error;
    try {new String(symbol);} catch(e) {error=e.name;}
    return [names,String(raw),new String(raw).valueOf(),String(obj),Number(obj),Boolean(obj),
        new Number(obj).valueOf(),seen,Number(321n),String(symbol),error,String(),Number(),Boolean()];
}
