// Small finite programs, not generated expected answers. Each recipe uses
// fresh deterministic choices so a seed and index reproduce one module
// without running any of the preceding cases.
export function program(seed,index,suite='core') {
    let state=(seed+Math.imul(index+1,0x9e3779b9))>>>0;
    const next=()=>{
        state=(Math.imul(state,1664525)+1013904223)>>>0;
        let n=state;
        n=Math.imul(n^(n>>>16),0x21f0aaad);
        n=Math.imul(n^(n>>>15),0x735a2d97);
        return (n^(n>>>15))>>>0;
    };
    const pick=a=>a[next()%a.length];
    const small=()=>next()%31-15;
    const real=()=>pick(['NaN','-0','0','Infinity','-Infinity','1e-308','1.001','-0.5','4294967295',
        '2147483648','9007199254740991',String(small()),String(next())]);
    const value=()=>pick([real(),String(small()),'null','undefined','false','true','""','"2"','"foo"']);
    const word=()=>JSON.stringify(pick(['','a ', 'ßİ','abcb','1a2','\u0000c','🎲','e\u0301','\ud800','𝄞a']));
    const elements=()=>Array.from({length:3+next()%5},()=>next()%5?value():'').join(',');
    const op=()=>pick(['+','-','*','/','%','|','^','&','<<','>>','>>>','==','===','<','<=','>=','>','||','&&','??']);
    const expression=d=>d&&next()%4?'('+expression(d-1)+' '+op()+' '+expression(d-1)+')':value();
    const n=next()%8+1,k=small();
    const recipes={
        operators:()=>`return [${expression(3)},${expression(2)},${expression(1)}];`,
        numbers:()=>`const a=${real()},b=${real()};return [Math.${pick(['max','min','imul','pow','atan2','hypot'])}(a,b),Math.${pick(['round','trunc','ceil','fround','sign','abs','floor','clz32'])}(a),a/b];`,
        closures:()=>`const f=[];for(let i=0;i<${n};i++){let x=i*(${k});f.push((y=${small()})=>[i,x++,y+x]);}return [f.map(fn=>fn()),f.map(fn=>fn(${small()}))];`,
        branches:()=>`let x=${k};outer:for(let i=0;i<${n};i++){for(let j=0;j<4;j++){try{if(j===${next()%4})continue outer;if(i===${next()%6})break outer;x+=j;}finally{x+=${small()};}}}return x;`,
        arrays:()=>`const a=[${elements()}];const b=a.${pick(['slice','splice','toSpliced','fill','copyWithin','with'])}(${k},${small()},${value()});return [a,b,Object.keys(a),Object.keys(b)];`,
        sparse:()=>`const a=[${elements()}];let seen=[];const b=a.${pick(['find','findLast','some','every','filter','map','flatMap'])}((v,i)=>{seen.push([v,i]);if(i===1)delete a[${n}];return v ${op()} ${value()};});return [b,seen];`,
        text:()=>`const a=${word()}+${word()};return [a.${pick(['slice','substring','substr','at','charCodeAt','codePointAt'])}(${k},${small()}),a.length,[...a],a.split(${word()},${n})];`,
        descriptors:()=>`const p={x:${small()}};const a=Object.create(p);Object.defineProperty(a,'x',{value:${k},configurable:${!!(next()%2)},writable:${!!(next()%2)}});const changed=Reflect.set(a,'x',${value()});const erased=Reflect.deleteProperty(a,'x');return [changed,erased,a.x,Object.getOwnPropertyDescriptor(a,'x')];`,
        classes:()=>`class A {constructor(x){this.x=x;} get total(){return this.x+(${k});}}class B extends A {#n=${n};run(y){return this.#n++*y+super.total;}}const a=new B(${small()});return [a.run(${small()}),a.run(${small()}),a instanceof A];`,
        typed:()=>`const a=new ${pick(['Uint8','Uint8Clamped','Float32','Float64','Int32','Uint16','Int8','Float16'])}Array([${elements()}]);const b=a.subarray(${small()},${n});b.reverse();return [[...a],[...b],a.byteLength,a.includes(${real()})];`,
        iterator:()=>`let closed=0;function* items(){try{for(let i=0;i<${n};i++)yield i+(${k});}finally{closed++;}}const [first,second=${small()}]=items();return [first,second,closed];`,
        destructure:()=>`const a={a:${value()},b:${value()},c:${value()}};let hits=0;const {a:x=++hits,b:y=++hits,...rest}=a;return [x,y,hits,rest,Object.keys(rest)];`,
        collections:()=>`const a=[${elements()}];const s=new Set(a);const m=new Map(a.map((x,i)=>[x,i]).filter(x=>x));s.delete(${value()});s.add(${value()});return [[...s],[...m],s.has(${value()}),m.get(${value()})];`,
        bigint:()=>`const a=BigInt(${k}),b=BigInt(${n});return [String(a ${pick(['+','-','*','/','%','&','^','|','<<','>>','**'])} b),String(BigInt.asIntN(${n},a)),String(BigInt.asUintN(${n},a))];`,
        proxy:()=>`const log=[];const a={x:${k},get y(){return this.x+${n};}};const p=new Proxy(a,{get(t,k,r){log.push(k);return Reflect.get(t,k,r);},set(t,k,v,r){log.push(k);return Reflect.set(t,k,v,r);}});p.x+=${value()};return [p.y,a.x,log,Object.keys(p)];`,
        regexp:()=>`const s=${word()}+${word()};const r=/${pick(['a+','(.)','[0-9]','(?:)','(b)?c','^.|.$','a|b'])}/${pick(['g','gi','gu','i','u'])};return [s.replace(r,'[$&]'),r.lastIndex,s.split(r,${n}),r.test(s),r.lastIndex];`
    };
    const interactions={
        reentry:()=>`const a=[${elements()}];let calls=0;const x={valueOf(){calls++;a.length=${n-1};return ${k};}};const b=a.${pick(['copyWithin','slice','splice','fill','with','at','includes','toSpliced'])}(x,${n},${small()});return [b,a,calls,Object.keys(a)];`,
        species:()=>`let trace=[];class A extends Array {static get [Symbol.species](){trace.push(${k});return ${pick(['Array','null','A'])};}}const a=new A(${k},${n},${small()});delete a[${next()%3}];const b=a.${pick(['slice','concat','map','flat','filter','flatMap'])}(${pick(['x=>x+1','v=>v>0','x=>[x]','1'])});return [b,b instanceof A,Object.keys(b),trace];`,
        iterators:()=>`let log=[];function* values(){try {yield ${value()};yield ${k};return ${n};}finally{log.push(${small()});}}const a=values();const b=a.next();const c=a.${pick(['next','return'])}(${value()});const d=a.next();return [b,c,d,log];`,
        proxyKeys:()=>`let log=[];const s=Symbol("key");const a={b:${k},[s]:${n},[${n}]:${value()},a:${value()}};const p=new Proxy(a,{ownKeys(t){return Reflect.ownKeys(t).reverse();},get(t,key,r){log.push(String(key));return Reflect.get(t,key,r);}});const b=${pick(['{...p}','Object.entries(p)','Object.keys(p)','Object.assign({},p)','JSON.stringify(p)'])};return [b,log,Reflect.ownKeys(p).map(String)];`,
        proxyCalls:()=>`function C(x){this.n=x;return x+${n};}const p=new Proxy(C,{apply(f,a,v){return Reflect.apply(f,a,v);},construct(f,a,r){return Reflect.construct(f,[a[0]+(${k})],r);}});const b={},a=new p(${small()});return [a.n,p.call(b,${value()}),b.n,a instanceof C,a instanceof p];`,
        nestedFinally:()=>`let log=[];function act(x){try{try{if(x<0)throw x;return x+${n};}finally{log.push(x);}}catch(e){return e+${small()};}finally{log.push(${k});}}return [act(${small()}),act(${k}),log];`,
        computed:()=>`const s=Symbol(),key=${word()},a={[key]:${value()},[s]:${k},x:${n}};const {[key]:v,...b}=a;return [v,b,Object.hasOwn(b,s),b[s],Object.keys(a)];`,
        extend:()=>`class A { #x=${k}; get x(){return this.#x;} set x(x){this.#x=x;} }class B extends A {go(n){super.x=super.x+n;return ()=>super.x+${n};}}let b=new B();const f=b.go(${small()});return [f(),b.go(${k})(),f(),b.x];`,
        views:()=>`const b=new ArrayBuffer(8,{maxByteLength:32});const a=new Uint16Array(b,2);a.set([${k},${n},${small()}]);const before=a.slice();b.resize(${8+next()%24});a[${next()%6}]=${small()};return [b.byteLength,a.length,[...before],[...a],b.slice(${k},${n}).byteLength];`,
        atomic:()=>`const a=new ${pick(['Int8','Int16','Int32','Uint8','Uint16','Uint32'])}Array(new SharedArrayBuffer(16));const x=Atomics.store(a,0,${real()});const y=Atomics.${pick(['exchange','compareExchange','add','sub','or','xor','and'])}(a,0,${value()},${small()});return [x,y,Atomics.load(a,0),[...a]];`,
        atomicBig:()=>`const a=new ${pick(['BigInt64','BigUint64'])}Array(1);Atomics.store(a,0,BigInt(${k})<<BigInt(${next()%72}));const x=Atomics.${pick(['exchange','compareExchange','add','sub','or','xor','and'])}(a,0,BigInt(${small()}),2n);return [x,a[0]].map(String);`,
        escaped:()=>`const x=${word()}+${word()}+${pick(['"/"','"-"','"\\t"','"0"','"?$"'])};const y=RegExp.escape(x);const r=new RegExp(y,"${pick(['gu','g','gv'])}");return [y,r.test(x),r.lastIndex,x.replace(r,"#")];`,
        regexCalls:()=>`const s=${word()}+${word()};const re=/${pick(['.','(.)','a|b','[0-9]+','(?:)'])}/${pick(['gu','g','gi','gv'])};const log=[];re.lastIndex=${n};const b=s.replace(re,(v,...args)=>{log.push(args[args.length-2]);return v+${n};});return [b,log,re.lastIndex,[...s.matchAll(re)].map(x=>x.index)];`,
        regexCustom:()=>`const log=[];class R extends RegExp { exec(s){log.push(this.lastIndex);return super.exec(s);} }const r=new R(${pick(['"."','"[a-z]"','"a+"','"(?:)"'])},"${pick(['gi','gu','g'])}");const a=${word()}+${word()};const b=a.${pick(['match','search','split','replace'])}(r,${n});return [log,b,r.lastIndex];`,
        methodLookup:()=>`let log=[];const a={x:${k},get f(){log.push(1);return function(x){return x+this.x;};}};const b={x:${small()},f(x){return x%${n};}};let p=a;const first=p.f((p=b,${n}));return [first,p.f(${k}),log];`,
        mutation:()=>`let calls=[];const a=[${k},${n},${small()}];const b=a.${pick(['map','filter','every','some','find','flatMap'])}((v,i)=>{calls.push(i);if(i===0)Object.defineProperty(a,"${1+next()%2}",{get(){calls.push(${k});return ${value()};}});return v+${small()};});return [calls,b];`
    };
    // Retain the first 16-family campaign's seed/index correspondence.
    const cases=suite==='interactions'?interactions:recipes;
    const family=Object.keys(cases)[index%Object.keys(cases).length];
    const body=cases[family]();
    return {index,family,source:wrap(body)};
}

// Tag the values JSON alone would drop or silently convert to null. The
// reference runs this exact same source; no expected result comes from Node.
export function wrap(body) {
    return `function exercise() {
    ${body}
}
export function run() {
    try {
        return JSON.stringify(exercise(), (k,v) => v===undefined ? "@undefined" :
            typeof v==="number" ? Object.is(v,-0) ? "@-0" : !Number.isFinite(v) ? "@"+v : v : v);
    } catch(e) {
        return "throw:"+e.name;
    }
}
`;
}
