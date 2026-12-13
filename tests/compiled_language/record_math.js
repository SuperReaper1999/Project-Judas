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
