// Pure helpers need no annotations. The compiler must still honour
// observable argument evaluation and fresh, writable returned records.
const offset=(a,b)=>({x:a.x+b.x,y:a.y+b.y,z:a.z+b.z});
const scale=(a,n)=>({x:a.x*n,y:a.y*n,z:a.z*n});
const difference=(a,b)=>offset(a,scale(b,-1));
function norm(p){return Math.hypot(p.x,p.y,p.z);}

export function recordMath() {
    const a={x:1,y:3,z:5},b={x:-2,y:-1,z:5};
    const sum=offset(a,scale(b,2)),old=sum.x;
    sum.x=42;
    return [norm(difference(a,b)),sum,old,offset(a,scale(b,2)),sum!==offset(a,scale(b,2)),
        Object.keys(sum),offset(a,{x:3,y:2,z:-4}),Object.getPrototypeOf(sum)===Object.prototype];
}

export function recordGuards() {
    const log=[],p={x:1,y:2,z:3};
    const base={x:5,y:6,get z(){log.push("z");return 7;}};
    const viaProxy=new Proxy(base,{get(t,k){log.push(k);return t[k];}});
    const shadow=()=>{log.push("a");return p;};
    const one=offset(base,p),two=norm(difference(viaProxy,p)),three=offset(shadow(),p);
    const four=offset({x:1,y:2,z:3},{x:0,y:2,z:"!"});
    const before=Math.hypot;
    let five;
    try {
        Math.hypot=(x,y,z)=>{log.push("hypot");return 54;};
        five=norm(difference(p,p));
    } finally {Math.hypot=before;}
    const inherited=Object.create({x:1,y:2,z:3});
    return [one,two,three,four,five,scale(inherited,4),log];
}

function beforeInit(p) {return later(p);}
let early;
try {early=beforeInit({x:1,y:2});} catch(e) {early=e.name;}
const later=p=>p.x+p.y;

export function shadowedMath() {
    const Math={hypot(){return 23;}};
    const p={x:2,y:3,z:4};
    function norm(p){return Math.hypot(p.x,p.y,p.z);}
    return [early,beforeInit(p),norm(p),later({x:"a",y:2})];
}

const dot=(a,b)=>a.x*b.x+a.y*b.y+a.z*b.z;
const project=(a,v)=>dot(a,{...v,z:0})+dot(a,{...v,z:1});
const copy=v=>({...v,z:0});

export function spreadInputs() {
    const a={x:1,y:2,z:3},v={x:2,y:3,z:4,extra:'visible'};
    const trace=[];
    const observed={
        x:2,y:3,
        get z(){ trace.push('overwritten'); return 4; },
        get [Symbol.iterator](){ trace.push('symbol'); return null; },
    };
    const indirect=new Proxy(v,{
        ownKeys(o){ trace.push('keys'); return Reflect.ownKeys(o); },
        get(o,k,r){ trace.push(k); return Reflect.get(o,k,r); }
    });
    const hidden={x:1};
    Object.defineProperty(hidden,'y',{value:2,enumerable:false});
    const inherited=Object.create({y:5});
    inherited.x=7;
    const throws={x:1,y:2,get other(){trace.push('throw');throw new Error('stop');}};
    let problem;
    try { project(a,throws); } catch (e) {problem=e.message;}
    const direct=project(a,v),fresh=project(a,{x:2,y:3,z:99});
    const fromGetter=project(a,observed),viaProxy=project(a,indirect);
    const keep=copy(v),again=copy(v);
    keep.extra='changed';
    return [direct,fresh,fromGetter,viaProxy,problem,trace,Number.isNaN(project(a,hidden)),
        Number.isNaN(project(a,inherited)),again,Object.keys(copy({x:1,z:2,y:0})),keep!==again];
}

const xyz=(x=0,y=0,z=0)=>({x,y,z});
const plus=(a,b)=>xyz(a.x+b.x,a.y+b.y,a.z+b.z);
const combine=(a,b,c)=>{
    const p=plus(a,b),q=plus(p,c);
    return xyz(p.x,q.y,p.z*q.z);
};
const reads=[];
const side=(p,unused=reads.push('default'))=>xyz(p.x,p.y,p.z);
const earlyReference=(a,b)=>{
    const result=plus(a,b);
    const plus=3;
    return result;
};

export function indirectHelpers() {
    const table=[combine,side,earlyReference];
    const a=xyz(1,2,3),b=xyz(4,5,6),c=xyz(7,8,9);
    const data={get x(){ reads.push('x');return 1; },y:2,z:3};
    const indirect=table[0](a,b,c);
    const getter=table[0](data,b,c);
    const strings=table[0]({...a,x:'one'},b,c);
    const asBound=table[0].bind(null,a);
    const result=asBound(b,c);
    result.x=-50;
    const normal=table[1](a,0),omitted=table[1](a);
    const explicit=table[1](a,undefined),wrapped=side(data,undefined);
    let error;
    try { table[2](a,b); } catch(e) { error=e.name; }
    return [indirect,getter,strings,result,asBound(b,c),normal,omitted,explicit,wrapped,reads,error];
}
