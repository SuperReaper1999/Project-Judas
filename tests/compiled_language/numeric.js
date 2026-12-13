// These functions exercise the same source on typed and dynamic data.
// A late guard failure must not expose a partially updated output.
function integrate(src, dst, gain) {
    let sum=0;
    for (let i=0;i<src.length;i++) {
        const x=src[i]*gain;
        dst[i]=dst[i]+Math.abs(x);
        sum+=dst[i];
    }
    return sum;
}

export function numericViews() {
    const samples=[];
    for (const View of [Int32Array,Float32Array,Float64Array]) {
        const values=new View([21,2,-4,7,6,90]);
        const slice=values.subarray(1,5);
        const target=new View([7,1,4,3,2,8]);
        const sum=integrate(slice,target.subarray(1,5),1.25);
        samples.push([sum,...target]);
        // A prior write is visible to the next read on overlapping views.
        samples.push([integrate(slice,values.subarray(2,6),1.5),...values]);
    }
    const view=new Int32Array(2);
    const n=integrate(new Int32Array([3,9,4]),view,1);
    return [samples,Number.isNaN(n),...view];
}

export function numericGuards() {
    const source=new Float64Array([3,-7,4]);
    const target=new Float64Array(3);
    let calls=0;
    const original=Math.abs;
    try {
        Math.abs=function(x){calls++;return x+1;};
        const changed=integrate(source,target,2);
        Math.abs=original;
        Object.defineProperty(source,'length',{get(){calls++;return 2;}});
        const shorter=integrate(source,target,2);
        const custom=integrate([1,2,3],target,{valueOf(){calls++;return .25;}});
        return [changed,shorter,custom,calls,...target];
    } finally { Math.abs=original; }
}

export function lexicalLoop() {
    const i=84;
    function score(x) {
        let sum=0;
        for (let i=0;i<3;++i) sum+=i*x;
        return sum+i;
    }
    function withMath(Math,values) {
        let s=0;
        for (let i=0;i<values.length;++i) s+=Math.abs(values[i]);
        return s;
    }
    return [score(5),withMath({abs:x=>x*2},new Float32Array([-1,4]))];
}

export function denseWrites() {
    const trace=[];
    const proto={set 2(v){trace.push(v);}};
    const values=[1,2,,4];
    Object.setPrototypeOf(values,proto);
    values[0]=9;
    values[2]=8;
    Object.defineProperty(values,'1',{set(x){trace.push(-x);}});
    values[1]=3;
    Object.freeze(values);
    try { values[0]=1; } catch(e) { trace.push(e.name); }
    const o={a:1,get a(){return 2;},set a(v){trace.push(v);},b:3};
    o.a=7;
    return [values[0],values[1],values[2],values.length,o.a,trace];
}

function distance(row,offset) {
    return Math.hypot(...row.coords.map((v,i)=>Math.max(0,Math.abs(v-[offset.x,offset.y][i])-row.radii[i])));
}
export function mappedNumbers() {
    const trace=[];
    const row={coords:[4,-5],radii:[1,2]};
    const offset={x:0,y:1};
    const exact=distance(row,offset);
    const previous=Math.max;
    try {
        Math.max=(a,b)=>{trace.push([a,b]);return b*.5;};
        trace.push(distance(row,offset));
    } finally { Math.max=previous; }
    Object.defineProperty(offset,'y',{get(){trace.push('y');return 1;}});
    trace.push(distance(row,offset));
    row.coords.map=function(cb){trace.push('own');return [cb(9,0)];};
    trace.push(distance(row,offset));
    return [exact,trace];
}

export function mapProtocols() {
    const events=[];
    function sum(a) { return Math.min(...a.map(x=>x*2)); }
    const row=[4,6];
    row.constructor={get [Symbol.species](){events.push('constructor');return Array;}};
    const sparse=[,3];
    const values=[sum(row),String(sum(sparse)),String(sum([])),Object.is(sum([0,-0]),-0)];
    const iterator=Array.prototype[Symbol.iterator];
    try {
        Array.prototype[Symbol.iterator]=function(){events.push('iterator');return iterator.call([93]);};
        const overridden=sum([3,4]);
        values.push(overridden);
    } finally { Array.prototype[Symbol.iterator]=iterator; }
    return [events,values];
}
