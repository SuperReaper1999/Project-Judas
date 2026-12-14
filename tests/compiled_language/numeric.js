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

export function movingMapValues() {
    const map=new Map([[1,11],[2,22],[3,33],[4,44]]);
    const cursor=map.values(), seen=[];
    for (const value of cursor) {
        seen.push(value);
        if (value===11) {
            map.delete(1);
            map.delete(3);
            map.set(2,25);
            map.set(5,55);
        } else if (value===44) {
            map.clear();
            map.set(6,66);
        }
    }
    map.set(7,77);
    return [seen,cursor.next().done,[...map.values()]];
}

export function observableOperatorInputs() {
    const trace=[];
    const make=(tag,v)=>{trace.push(tag);return {valueOf(){trace.push('coerce '+tag);return v;}};};
    const mixed=make('l',2)+make('r','4');
    const numeric=make('n',5)*make('m',3);
    const left=[1,2,3];
    Object.defineProperty(left,1,{get(){trace.push('getter');return 7;}});
    delete left[0];
    const base=Object.create(Array.prototype);
    base[0]=12;
    Object.setPrototypeOf(left,base);
    const key=make('key',1);
    const holes=[left[-0],left[1],left[key],left[1.5],left[NaN],left[Infinity],left[2]];
    return [trace,mixed,numeric,holes,2n+4n===6n,0===-0,NaN!==NaN,0/0<=3,Object.is(0/-2,-0)];
}


function updateLocal(gain,count) {
    const p={x:1,y:0,z:null};
    for (let i=0;i<count;i++) {
        p.x*=gain;
        p.y+=p.x*i;
        p.z=i;
    }
    return p.x+p.y+p.z;
}

export function scalarLocals() {
    const increment=n=>{
        const state={i:n,edge:null};
        for (let k=0;k<n;k++) {state.i++;state.edge=state.i*2;}
        return state.edge+state.i;
    };
    let reads=0;
    const custom={valueOf(){++reads;return 2;}};
    const nums=[];
    for (let i=0;i<24;i++) nums.push(updateLocal(0.997,i),increment(i));
    return [nums,updateLocal(custom,3),reads,updateLocal(1,0),updateLocal(-0,3)];
}

export function recordEscape() {
    function shared(n){
        const p={x:1},q=p;
        for (let i=0;i<n;i++) {p.x+=i;q.x*=2;}
        return q.x;
    }
    function key(n) {
        const p={x:1};
        for (let i=0;i<n;i++) p[i%2?'y':'x']=i;
        return p.y+p.x;
    }
    return [shared(4),key(7)];
}

export function mapCaptures() {
    const log=[];
    const obj={get x(){log.push('x'); return log.length;}};
    const f=a=>Math.max(...a.map(x=>x>0?obj.x:x));
    const s=f([]),t=f([-1,-2]),u=f([2,-3,4]);
    const proxy=new Proxy({ys:[7,9]}, {get(target,key){
        log.push(key);
        return target[key];
    }});
    const p=Math.hypot(...[3,4].map((v,i)=>proxy.ys[i]-v));
    const early=Math.min(...[].map(v=>late+v));
    const late=7;
    return [s,t,u,p,early,log];
}

export function rowScores() {
    function nearest(xs,ys,out,z) {
        let best=10000;
        for (let i=0;i<xs.length;++i) {
            const d=Math.hypot(xs[i]-z,ys[i]);
            out[i]=d;
            best=Math.min(best,out[i]);
        }
        return best;
    }
    function dependent(xs) {
        for (let i=0;i<xs.length;i++) xs[i]=i>0?xs[i-1]+1:8;
        return xs[2];
    }
    function recurrent(xs) {
        let total=1;
        for (let i=0;i<xs.length;i++) total+=total*xs[i];
        return total;
    }
    const x=new Float64Array([3,1,4]), y=new Float64Array([4,0,3]);
    const out=new Float32Array(3);
    const wide=new Float64Array(1024), result=new Float32Array(1024);
    wide[3]=4;
    const minimum=nearest(wide,wide,result,1);
    const saved=result[3];
    const miss=nearest(wide,wide.subarray(1),result,2);
    return [minimum,saved,Number.isNaN(miss),result[3],Number.isNaN(result[1023]),
            nearest(x,y,out,0),...out,nearest(x,y,x,0),...x,
            nearest(x,y.subarray(1),out,1),...out,recurrent(y),dependent(y)];
}

export function positionGuards() {
    let calls=0;
    const entities=[{get transform(){return {position:{x:++calls,y:calls+3}};}}];
    const score=Math.max(...entities.map(e=>e.transform.position.x+e.transform.position.y));
    const maybe=Math.min(...entities.map((e,i)=>i>0?e.transform.position.x:7));
    return [score,maybe,calls];
}

export function orderedVelocityWrites() {
    const seen=[];
    const targets=[{set velocity(v){seen.push(v.x);}}, {set velocity(v){seen.push(v.y);}}];
    const intent={x:2,y:3,z:4};
    for(const m of targets) m.velocity=intent;
    for(const m of targets) m.velocity={x:seen.length,y:seen.length};
    return seen;
}
