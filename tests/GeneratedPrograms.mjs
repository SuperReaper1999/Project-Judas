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

    // Keep each source small enough to shrink, but check many actual
    // matches per compilation. All matching happens in the two players.
    function patternBatch(family,make) {
        const rows=[];
        for (let i=0;i<16;++i) {
            const body=make();
            const flags=pick(['','i','g','gu','v','giu','iy','d','du','dgv','imu','ms','y','dyu']);
            const source=Array.from({length:next()%10},()=>pick(['a','a','b','a','1','\n','b','c','A',' ','ſ','🌙'])).join('');
            rows.push([body,flags,source,next()%(source.length+2)]);
        }
        const input=JSON.stringify(JSON.stringify(rows));
        const body=`const examples=JSON.parse(${input}), results=[];
            for (const [pattern,flags,subject,from] of examples) {
                try {
                    const re=new RegExp(pattern,flags);
                    re.lastIndex=from;
                    const m=re.exec(subject);
                    results.push([re.lastIndex,m&&[m.index,[...m],m.groups,m.indices,m.indices?.groups]]);
                } catch (e) {results.push(e.name);}
            }
            return results;`;
        return {index,family,source:wrap(body)};
    }
    if (suite==='async') {
        // Return a live observation. The host drains jobs before serializing
        // it, so a pair of stranded queues cannot pass as two empty logs.
        const input=()=>pick([String(k),'Promise.resolve('+n+')',
            '{then(ok,bad){ok('+small()+');bad(404);}}']);
        const request=()=>pick(['g.next('+small()+')','g.next()','g.throw('+small()+')',
            'g.return('+next()+')','g.return(Promise.resolve('+small()+'))']);
        const attempts=()=>Array.from({length:3+next()%5},request).join(',');
        const cases={
            reactions:()=>`
                const ticket=Promise.withResolvers();
                const p=ticket.promise.then(x=>{ log.push('value',x); return x; })
                    .finally(()=>{log.push('finally');return ${input()};});
                queueMicrotask(()=>{log.push('job');queueMicrotask(()=>log.push('tail'));});
                ticket.resolve(${input()});
                ticket.reject(${small()});
                return await p;`,
            generator:()=>`
                async function* values() {
                    try {
                        const first=yield ${input()};
                        log.push('sent',first);
                        yield await ${input()};
                        return ${input()};
                    } catch (reason) {log.push('caught',reason);yield ${n};}
                    finally {log.push('cleanup');${pick(['yield 8;','await 9;',''])}}
                }
                const g=values();
                return Promise.allSettled([g.next(),${attempts()}]);`,
            delegation:()=>`
                async function* child() {yield ${input()};yield ${input()};return ${n};}
                async function* parent() {
                    try { const end=yield* ${pick(['child()','[1,2,3]'])};log.push('end',end);yield ${k}; }
                    finally {log.push('done');}
                }
                const g=parent();
                return Promise.allSettled([g.next(),${attempts()}]);`,
            iteration:()=>`
                let i=0;
                const source={
                    [Symbol.${pick(['iterator','asyncIterator'])}](){return this;},
                    get next(){log.push('acquire');return ()=>({value:i++,done:i>${n}});},
                    return(){log.push('return');${pick(['throw 11;','return {done:true};'])}}
                };
                for await (const item of source) {
                    log.push(item);
                    if (item===${next()%n}) ${pick(['break;','return item;','throw 17;','continue;'])}
                }
                return ${next()};`,
            disposal:()=>`
                const acquire=key=>({
                    async [Symbol.asyncDispose](){
                        log.push('async',key);await ${input()};${pick(['throw key;','log.push(key);'])}
                    },
                    [Symbol.dispose](){log.push('sync',key);}
                });
                await using one=acquire(${k});
                ${pick(['await using','using'])} two=acquire(${n});
                ${pick(['throw 27;','return 3;','return await 4;'])}`,
            receivers:()=>`
                class Base { score() {return ${k};} }
                class Box extends Base {
                    #n=${n};
                    async *items(x) {yield await x; yield this.#n+super.score();yield arguments[0];}
                }
                const held=[];
                for await (const item of new Box().items(${small()})) held.push(()=>item);
                return held.map(read=>read());`
        };
        const family=Object.keys(cases)[index%Object.keys(cases).length];
        const source=`async function exercise(log) {
            ${cases[family]()}
        }
        export function run() {
            const log=[],out={log,settled:false};
            function reason(error) {
                if (error instanceof SuppressedError) return [reason(error.error),reason(error.suppressed)];
                return error instanceof Error?error.name:error;
            }
            exercise(log).then(value=>{out.value=value;out.settled=true;},
                error=>{out.error=reason(error);out.settled=true;});
            return out;
        }
        `;
        return {index,family:'async-'+family,source,mustSettle:true};
    }
    if (suite==='typed') {
        // Exercise live source reads and stale bounds across conversions.
        // Each operation gets a fresh buffer and its own observable log.
        const types=['Int8','Uint8','Uint8Clamped','Int16','Uint16','Int32','Uint32',
            'Float16','Float32','Float64','BigInt64','BigUint64'];
        const type=types[index%types.length];
        const ops=['construct','from','of','set','fill','with','copyWithin','slice','subarray',
            'map','filter','toSorted','toReversed','at','apply','borrow'];
        const rows=ops.map(op=>[op,pick(['iterator','arrayLike','typed','short','detach','grow','mutate','throw']),
            pick(['offset','length','read','value','next','map','end']),next()%6,small()%7,small()%7,small()]);
        return {index,family:'typed-'+type,source:wrap(`
            const A=${type}Array,size=A.BYTES_PER_ELEMENT;
            const cast=x=>${type.startsWith('Big')?'BigInt(x)':'x'};
            const results=[];
            for (const [op,mode,hook,n,x,y,z] of JSON.parse(${JSON.stringify(JSON.stringify(rows))})) {
                const log=[],buffer=new ArrayBuffer(n*size,{maxByteLength:8*size}),view=new A(buffer);
                for(let i=0;i<n;++i)view[i]=cast(z+i);
                let fired=false,result,error;
                function touch(name,v) {
                    log.push(name);
                    if (!fired&&name===hook) {
                        fired=true;
                        if (mode==='short') buffer.resize(size);
                        if (mode==='grow') buffer.resize(8*size);
                        if (mode==='detach') buffer.transfer();
                        if (mode==='mutate') view[0]=cast(72);
                        if (mode==='throw') throw 'hook';
                    }
                    return v;
                }
                const offset={valueOf(){return touch('offset',x);}},end={valueOf(){return touch('end',y);}};
                const value={valueOf(){return touch('value',cast(z));}};
                const source={get length(){return touch('length',2);},get 0(){return touch('read',value);},
                    get 1(){log.push('later:'+view[0]);return cast(9);}};
                if (mode==='iterator') Object.defineProperty(source,Symbol.iterator,{
                    get(){log.push('iterator');return function*(){yield touch('next',value);yield cast(2);};}
                });
                if(mode==='typed'||op==='apply'||op==='borrow'){
                    Object.defineProperty(view,'length',{get(){return touch('length',2);}});
                }
                const input=mode==='typed'?view:source;
                const fn=(v,i)=>touch('map',i?v:value);
                try {
                    if(op==='construct')result=new A(input);
                    if(op==='from')result=A.from(input,fn);
                    if(op==='of')result=A.of(value,cast(y));
                    if(op==='set')result=view.set(input,offset);
                    if(op==='fill')result=view.fill(value,offset,end);
                    if(op==='with')result=view.with(offset,value);
                    if(op==='copyWithin')result=view.copyWithin(offset,y,end);
                    if(op==='slice'||op==='subarray')result=view[op](offset,end);
                    if(op==='map'||op==='filter')result=view[op](fn);
                    if(op==='toSorted'||op==='toReversed')result=view[op]();
                    if(op==='at')result=String(view.at(offset));
                    if(op==='apply')result=Reflect.apply((...xs)=>xs.map(String),null,view);
                    if(op==='borrow')result=Array.prototype.map.call(view,String);
                    if(ArrayBuffer.isView(result))result=Array.from(result,String);
                } catch(e) {error=e.name||e;}
                results.push([op,log,error,result,buffer.detached?'detached':Array.from(view,String)]);
            }
            return results;`)};
    }
    if (suite==='arrays') {
        // Keep holes distinct from own undefineds. Vary the receiver's
        // descriptors independently of the operation and its conversions.
        const ops=['sort','toSorted','copyWithin','reverse','fill','push','pop','unshift','shift','splice',
            'slice','toSpliced','toReversed','with','at','join','indexOf','includes','lastIndexOf',
            'map','filter','find','findLastIndex','flatMap','reduce','every','some'];
        const rows=Array.from({length:12},()=>[
            pick(ops),pick(['dense','sparse','sealed','fixed','frozen','like','proxy','parent','accessor','mutate']),
            Array.from({length:next()%8},()=>pick([null,true,'1','x','😄','\ue000','',small(),next()%10])),
            next()%5,small()%7,small()%7,small()%7]);
        return {index,family:'array-operations',source:wrap(`
            const results=[];
            for (const [op,shape,data,mode,x,y,z] of JSON.parse(${JSON.stringify(JSON.stringify(rows))})) {
                const log=[];
                let a=data;
                if (shape!=='dense'&&a.length>1) delete a[1];
                if (shape!=='dense'&&a.length>2) a[2]=undefined;
                if (shape==='sealed') Object.seal(a);
                if (shape==='frozen') Object.freeze(a);
                if (shape==='fixed') Object.defineProperty(a,'length',{writable:false});
                if (shape==='like') a={length:a.length,...a};
                if (shape==='parent') Object.setPrototypeOf(a,{1:'base'});
                if (shape==='accessor'&&a.length) Object.defineProperty(a,0,{
                    get(){log.push('read');return 'A';},set(v){log.push(['set',v]);},configurable:true
                });
                if (shape==='proxy') a=new Proxy(data,{
                    get(t,k){if (typeof k==='string') log.push('g'+k);return t[k];},
                    has(t,k){log.push('h'+k);return k in t;},
                    set(t,k,v){log.push('s'+k);t[k]=v;return true;},
                    deleteProperty(t,k){log.push('d'+k);return delete t[k];}
                });
                const fn=(v,i,src)=>{
                    if (shape==='mutate'&&i===0) {src[2]=42;delete src[1];}
                    return mode%2?v:i+1;
                };
                const hook={valueOf(){log.push('number');if(shape==='mutate') a.length=1;return y;}};
                let args=[[],[x],[x,y],[x,y,z],[x,hook,z]][mode];
                if (['sort','toSorted'].includes(op)&&mode<4)
                    args=mode?[function(l,r){return {valueOf(){return String(l).length-String(r).length;}};}]:[];
                if (['map','filter','find','findLastIndex','flatMap','every','some'].includes(op)) args=[fn];
                if (op==='reduce') args=[(sum,v)=>sum+String(v), ''];
                let out;
                try {const v=Array.prototype[op].apply(a,args);out=v===a?'@self':v;}
                catch(e) {out='!'+e.name;}
                const receiver=shape==='proxy'?data:a;
                const events=log.slice();
                results.push([out,events,receiver.length,Object.keys(receiver),receiver,
                    Array.isArray(out)?Object.keys(out):null]);
            }
            return results;`)};
    }
    if (suite==='helpers') {
        // Definitions must be at module scope. Exercise both a direct call
        // and a first-class reference so the two speculative paths each
        // encounter ordinary data, visible effects and coercion failures.
        const arithmetic=()=>pick(['+','-','*','/','%']);
        const data=()=>`{x:${real()},y:${real()},z:${small()}}`;
        const probes={
            plain:()=>`p.y=${real()};`,
            strings:()=>`p.x=${word()};`,
            inherited:()=>`p=Object.create(p);p.y=${small()};`,
            hidden:()=>`Object.defineProperty(p,'x',{enumerable:false});`,
            getter:()=>`Object.defineProperty(p,'${pick(['x','y','extra'])}',{enumerable:true,
                get(){log.push("read");return ${value()};}});`,
            symbol:()=>`Object.defineProperty(p,Symbol(),{enumerable:true,get(){log.push("symbol");}});`,
            proxy:()=>`p=new Proxy(p,{get(t,k){log.push(String(k));return t[k];}});`,
            conversion:()=>`p.x={valueOf(){log.push("valueOf");return ${value()};}};`,
            missing:()=>`p.x=undefined;`,
            error:()=>`Object.defineProperty(p,'x',{get(){throw new RangeError();}});`
        };
        const family=Object.keys(probes)[index%Object.keys(probes).length];
        const head=`const log=[];
const create=(x=log.push("x"),y=log.push("y"),z=${n})=>({x,y,z});
const combine=(a,b)=>create(a.x${arithmetic()}b.y,a.y${arithmetic()}b.x,a.z${arithmetic()}b.z);
function project(a,b,v=log.push("default")){
    const p=combine({...a,z:v},b);
    const q=combine(p,b);
    return create(p.x${arithmetic()}q.x,p.y${arithmetic()}q.y,q.z);
}
`;
        const body=`let p=${data()};
            const a=${data()},b=${data()},table=[project];
            function attempt(fn){try{return fn();}catch(e){return e.name;}}
            const v=project(a,b,${k});
            v.x=${next()};
            ${probes[family]()}
            const direct=attempt(()=>project(p,b,${n}));
            const indirect=attempt(()=>table[0](p,b,${n}));
            const fallback=attempt(()=>project(p,b,undefined));
            const omitted=attempt(()=>table[0](p,b));
            return [v,direct,indirect,fallback,omitted,log];`;
        return {index,family,source:head+wrap(body)};
    }
    if (suite==='numbers') {
        // Carry raw binary64 words, so neither the build host's decimal
        // formatting nor literal parsing supplies an expected answer.
        const cases=[];
        const digits='0123456789abcdefghijklmnopqrstuvwxyz';
        for (let i=0;i<16;i++) {
            const base=next()%35+2, length=pick([11,16,17,21,35,54,57,92,129,330]);
            const text=Array.from({length},()=>digits[next()%base]).join('');
            const high=i%4?next():(next()%2047)<<20;
            cases.push([high,i%4?next():0,base,text,next()%100+1]);
        }
        const data=JSON.stringify(JSON.stringify(cases));
        return {index,family:'numbers',source:wrap(`
            const results=[],bits=new DataView(new ArrayBuffer(8));
            for (const [hi,lo,base,text,n] of JSON.parse(${data})) {
                bits.setUint32(0,hi);
                bits.setUint32(4,lo);
                const x=bits.getFloat64(0);
                results.push([x.toString(base),String(parseInt(text,base)),
                    String(x),x.toExponential(),x.toPrecision(n),x.toFixed(n)]);
            }
            return results;`)};
    }
    if (suite==='patterns') {
        const leaf=()=>pick(['a','b','a','b','.','\\w','\\d','\\s','[ab]','[^a]','[a-b]','[\\db]','(?:)','🌙']);
        const q=()=>pick(['','','?','*','+','{0,2}','{1,3}?','??','+?','*?']);
        const unit=()=>leaf()+q();
        const families={
            captures:()=>pick(['(','(?:','(?<n>'])+unit()+'|'+leaf()+')'+q()+pick(['\\1','','$','a']),
            lookbehind:()=>pick(['(?<=','(?<!'])+'('+unit()+')'+unit()+')'+pick(['\\1',unit(),'$','\\b']),
            assertions:()=>pick(['','^','\\b','\\B'])+unit()+pick(['(?=','(?!'])+'('+unit()+'))'+unit(),
            repetitions:()=>'('+leaf()+pick(['|',''])+'('+leaf()+')?)'+q()+unit()+pick(['','\\1','\\2','$']),
            references:()=>pick(['\\k<n>',''])+'(?<n>'+unit()+')'+q()+leaf()+'\\k<n>',
            classes:()=>pick(['[a-z]','\\p{Letter}','\\p{sc=Grek}','[\\d-a]','[^\\S]','[\\q{a|ab|bb}]',
                '[\\u{61}-z]','[a&&b]','[a--a]','[\\b1]','[\\D0]','[\\v\\n]','[\\x61b]'])+q()+unit(),
            modifiers:()=>pick(['(?i:','(?-i:','(?s:','(?m:'])+pick(['','^'])+unit()+')'+pick(['','b','$']),
            escapes:()=>pick(['\\a','\\v','\\y','\\c1','\\1','\\0','\\9','\\_','\\b','\\B','\\G','\\07','\\x61','\\u{61}'])+unit()
        };
        const family=Object.keys(families)[index%Object.keys(families).length];
        return patternBatch(family,families[family]);
    }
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
    // Preserve both earlier seed/index mappings. Exercise the fast cases
    // and their observable slow paths in the same generated environment.
    const compiler={
        aliasing:()=>`const raw=new ArrayBuffer(32), a=new Int32Array(raw,0,4);
            const b=new Int32Array(raw,${pick([0,4,8,16])},4);
            function update(a,b) {
                for(let i=0;i<a.length;i++) b[i]=a[i]*${n}+${k};
                return b[${next()%4}];
            }
            a.set([${real()},${small()},${real()},${next()}]);
            return [update(a,b),[...a],[...b]];`,
        numericGuard:()=>`const values=[${small()},${real()},${real()}],trace=[];
            const p={x:${small()},y:${n},z:${k}};
            ${pick(['','Object.defineProperty(p,"x",{get(){trace.push(1);return 2;}});',
                'Object.defineProperty(values,1,{get(){trace.push(2);return 7;}});',
                'values[0]={valueOf(){trace.push(3);return -1;}};','delete values[2];'])}
            const q=Math.${pick(['min','max','hypot'])}(...values.map((v,i)=>Math.abs(v-[p.x,p.y,p.z][i])*${n}));
            return [q,trace];`,
        liveRecord:()=>`const result=[],o={a:${k},b:1,c:2,d:3,e:4,f:5,g:6,h:7,i:8,j:9,k:10,l:11,m:12,n:13};
            for(const key of ["${pick(['b','d','g','m','a'])}","z","a","m"]){
                delete o[key];
                o[key]=${next()};
                result.push(o.a,o.g,o.m,o.z,o.absent,Object.keys(o));
            }
            Object.defineProperty(o,"a",{get(){return ${n};}});
            return [result,o.a];`,
        transientLoop:()=>`const functions=[],a=[${small()},${small()},${small()},${k},${next()}];
            for(const x of a) {
                let y=x;
                if (x%${n}===0) functions.push(()=>y+=${n});
                else (v=>v+y)(${k});
            }
            for(let i=0;i<${n};i++) if(i%2) functions.push(()=>i);
            return [functions.map(f=>f()),functions.map(f=>f())];`,
        mapCursor:()=>`const m=new Map([[1,1],[2,2],[3,3],[4,4]]), trace=[], it=m.values();
            for(const v of it) {
                trace.push(v);
                if (v===${1+next()%4}) {
                    m.delete(${1+next()%4});
                    m.set(6,${10+n});
                    ${pick(['','m.clear();m.set(7,23);','break;'])}
                }
            }
            return [trace,it.next(),[...m.values()],${next()}];`,
        forwarded:()=>`function sink(...args){return args;}
            function bridge(first,...items){return sink(first,...items);}
            const p=Object.getPrototypeOf([].values()),f=p.next;
            try {
                ${pick(['','p.next=function(){const r=f.call(this); if(!r.done) r.value+=2;return r;};'])}
                return bridge(${k},${n},${small()},${next()});
            } finally { p.next=f; }`,
        brands:()=>`class Parent {
                #x=${k};
                #plus(n){this.#x+=n;return this.#x;}
                has(o){return [#x in o,#plus in o];}
                go(x){return this.#plus(x);}
            }
            class Child extends Parent{
                #x=${next()};
                go(x){return [super.go(x),this.#x+x];}
            }
            const o=new Child(),d=Object.create(o),p=new Proxy(o,{});
            ${pick(['Object.freeze(o);','Object.seal(o);',''])}
            return [o.has(o),o.has(p),o.has(d),o.go(${n}),Reflect.ownKeys(o)];`,
        suspension:()=>`class Base { get value(){return this.n;} set value(x){this.n=x;} }
            class Child extends Base {
                #n=${k}; n=${next()};
                *go(d){ this.#n+=yield d;super.value+=yield this.#n;return [this.n,this.#n]; }
            }
            const it=new Child().go(${n});
            return [it.next(),it.next(${small()}),it.${pick(['next','return'])}(${n}),it.next()];`,
        stringSet:()=>{
            const string=()=>Array.from({length:1+next()%4},()=>pick(['a','B','b','a','ç','🎲','β'])).join('');
            const a=string(),b=string(),c=string(),v=JSON.stringify(a+b+c+b+a);
            return `const re=/[\\q{${a}|${b}|${c}}${pick(['&&','--',''])}\\q{${c}|${a}}]/${pick(['giv','gv'])};
                const text=${v};
                return [text.match(re),[...text.matchAll(re)].map(x=>x.index),text.replace(re,${JSON.stringify(String(next()))})];`;
        },
        textCompare:()=>`let n=0;const test=x=>{n++;return x;};const a=${word()};
            const b={toString(){n+=10;return a;}};
            return [test(b)===${word()},test(a)!==${word()},a===${word()},test(a)===a,n,${next()}];`,
        elementOrder:()=>`const log=[],a=[${small()},${next()},${real()}];
            const i={toString(){log.push("key");return "1";}};
            Object.defineProperty(a,1,{get(){log.push("read");return ${k};},set(v){log.push(v);}});
            a[i]+=${n};
            const b=new Proxy(a,{get(t,k){log.push(k);return t[k];}});
            return [b[1],a[${pick(['NaN','Infinity','-0','0.5','2','2n'])}],log];`,
        mapMutation:()=>`const o=new Map([[0,${next()}],[1,${small()}],[2,${k}]]),values=[];
            const cursor=o.values(),normal=cursor.next,closed=()=>{values.push("close");return {};};
            cursor.return=closed;
            cursor.next=function(){const item=normal.call(this);values.push("next");return item;};
            for (const x of cursor) {values.push(x); if(values.length>=${n})break; cursor.next=null;}
            return [values,normal.call(cursor)];`
    };
    // State transitions like those in fixed callbacks. Keep old seed streams intact.
    const lifecycle={
        pending:()=>`const events=[],seen=[];
            for(let i=0;i<${n};i++)events.push({id:i,amount:i+(${k})});
            events.forEach(({id,amount},i)=>{
                if(i===0)events.push({id:99,amount:${next()}});
                if(i===1)delete events[2];
                seen.push([id,amount]);
            });
            return [seen,JSON.parse(JSON.stringify(events))];`,
        listeners:()=>`const handlers=new Map(),trace=[];
            for(let i=0;i<${n};i++)handlers.set(i,v=>trace.push(v+i));
            handlers.forEach((fn,id)=>{
                if(id===0){handlers.delete(1);handlers.set(99,v=>trace.push(-v));}
                fn(${next()});
            });
            return [trace,Array.from(handlers.keys())];`,
        checkpoint:()=>`const state={tick:${next()},actors:[${elements()}]};
            const text=JSON.stringify(state,(key,v)=>key==="0"?undefined:v);
            const restored=JSON.parse(text,(key,v)=>key==="${n-1}"?undefined:v);
            restored.actors.push(${k});
            return [text,Object.keys(restored.actors),restored,state.actors.length];`,
        recover:()=>`const log=[],state={value:${k}};
            function apply(step){
                const old=state.value;
                try {state.value+=step; if(step<0)throw new RangeError("step");}
                catch(e){state.value=old;log.push(e.name);}
                finally{log.push(state.value);}
            }
            apply(-${n});apply(${next()});apply(${small()});
            return [state,log];`
    };
    // Keep references alive across grouping, getter side effects and method calls.
    let propertyKeyOrder;
    const receivers={
        lengthConversion:()=>`const a=[${next()},2,3],log=[];
            const size={valueOf(){log.push("coerce");return ${n%3};}};
            try{${pick(['a.length=size','Object.defineProperty(a,"length",{value:size})','Reflect.defineProperty(a,"length",{value:size})'])};}
            catch(e){log.push(e.name);}
            return [a,log];`,
        immutablePrototype:()=>`const proto=Object.prototype,base=Object.create(null);
            base.id=${next()};
            try{return [Reflect.setPrototypeOf(proto,null),Reflect.setPrototypeOf(proto,base),({}).id];}
            finally{Reflect.setPrototypeOf(proto,null);}`,
        proxyKeys:()=>`const keys=[],t={a:${next()},b:${n}};
            const p=new Proxy(t,{has(obj,key){keys.push("has:"+key);return false;}});
            for(const key in p)keys.push([key,p[key]]);
            return keys;`,
        stringKeys:()=>`const keys=[],s=String(${next()});
            Object.defineProperty(String.prototype,"extra",{value:${n},configurable:true,enumerable:true});
            try{for(const k in s)keys.push(k);
                for(const k in new String(s))keys.push(k);}
            finally{delete String.prototype.extra;}
            return keys;`,
        fieldOrder:()=>`const log=[];
            class Actor {
                speed=(log.push("field"),${next()});
                constructor(v=(log.push("param"),this.speed)){this.v=v;}
            }
            const a=new Actor();
            return [a.v,log];`,
        methodReceiver:()=>`const a={score:${next()}, read(){return this?.score??-1;}};
            return [(a.read)(),((a["read"]))(),(a?.read)?.(),(0,a.read)()];`,
        groupedChain:()=>`const events=[];
            const a={id:${next()},get read(){events.push("get");return function(){events.push(this?.id);};}};
            const missing=null;
            (a?.read)(events.push("arg"));
            (missing?.read)?.(events.push("skip"));
            try{(missing?.read)(events.push("arg2"));}catch(e){events.push(e.name);}
            return events;`,
        boxedReceiver:()=>`const p=Object.prototype,values=[${next()},${word()},false,2n,Symbol("id")];
            return values.map(x=>{const boxed=p.valueOf.call(x);
                return [typeof boxed,boxed===x,boxed.valueOf()===x,p.toString.call(boxed)];});`,
        propertyKeyOrder:()=>{
            propertyKeyOrder={marker:next()};
            return `const log=[],key={toString(){log.push(${propertyKeyOrder.marker});return "x";}};
            for(const method of ["hasOwnProperty","propertyIsEnumerable","isPrototypeOf"]){
                try{log.push(Object.prototype[method].call(null,method==="isPrototypeOf"?0:key));}
                catch(e){log.push(e.name);}
            }
            return log;`;
        },
        primitiveTag:()=>`const a=${next()},old=Object.getOwnPropertyDescriptor(Number.prototype,Symbol.toStringTag);
            try{Object.defineProperty(Number.prototype,Symbol.toStringTag,{configurable:true,
                get(){return "Score"+this.valueOf();}});
                return [Object.prototype.toString.call(a),Object.prototype.toString.call(Object(a))];}
            finally{if(old)Object.defineProperty(Number.prototype,Symbol.toStringTag,old);
                else delete Number.prototype[Symbol.toStringTag];}`,
        reviverProxy:()=>`const seen=[];
            const a=JSON.parse("[1,2]",function(key,v){
                if(key==="0"&&v===1)this[1]=new Proxy([,${next()}],{get(t,k){seen.push("get:"+k);return t[k];}});
                seen.push(key);return v;});
            return [seen,a];`,
        applyOrder:()=>`const log=[],a={get length(){log.push(${next()});throw new RangeError();}};
            for(const op of [()=>Reflect.apply({},null,a),()=>Function.prototype.apply.call({},null,a),
                              ()=>Reflect.apply(()=>1,null,a)]){
                try{op();}catch(e){log.push(e.name);}
            }
            return log;`,
        numericOrder:()=>`const log=[],b={valueOf(){log.push(${next()});return ${k};}};
            for(const op of [()=>Symbol() ${pick(['-','*','/','%','**'])} b,()=>Symbol() ${pick(['|','&','^','<<','>>','>>>'])} b,
                              ()=>Symbol()+b,()=>Symbol()<b]){
                try{op();}catch(e){log.push(e.name);}
            }
            return log;`
    };
    // Public object operations interact with getters, proxies, iteration and
    // built-in internal slots. The trace includes reads that should NOT happen.
    const properties={
        shadowedTag:()=>`const kinds=[new Set(),new Map(),Object(2n),Object(Symbol()),new ArrayBuffer(8),
                new DataView(new ArrayBuffer(8)),new Uint8Array(1),new TypeError(),/x/,new Date(1),[],()=>1];
            const tag=o=>Object.prototype.toString.call(o);
            return kinds.map(o=>{const old=tag(o);
                Object.defineProperty(o,Symbol.toStringTag,{value:${next()}});
                return [old,tag(o)];});`,
        throwOrder:()=>`const l=[],key={toString(){l.push(${next()});throw new RangeError();}};
            for(const fn of [()=>Object.hasOwn(null,key),()=>Object.getOwnPropertyDescriptor(null,key),
                ()=>Object.defineProperty(null,key,{}),()=>Reflect.set(1,key,2),()=>Reflect.deleteProperty(1,key),
                ()=>Reflect.has(1,key),()=>Reflect.getOwnPropertyDescriptor(1,key)]){
                try{l.push(fn());}catch(e){l.push(e.name);}
            }
            return l;`,
        inheritedAssignment:()=>`const l=[],target={},proto={};
            Object.defineProperty(proto,"hp",{set(v){l.push(v);this.value=v;}});
            Object.setPrototypeOf(target,proto);
            const receiver=Object.create(target);
            l.push(Reflect.set(target,"hp",${next()},receiver));
            return [l,target.value,receiver.value,Object.keys(receiver)];`,
        lengthFrozen:()=>`const l=[],a=[${next()},1],v={valueOf(){l.push("coerce");return ${n%3};}};
            Object.defineProperty(a,"length",{writable:false});
            for(const fn of [()=>Reflect.set(a,"length",v),()=>Object.defineProperty(a,"length",{value:v})===a,
                ()=>Reflect.defineProperty(a,"length",{value:v}),()=>a.length=v]){
                try{l.push(fn());}catch(e){l.push(e.name);}
            }
            return [l,a];`,
        shrinkBlocker:()=>`const a=[${next()},2,3,4],i=${n%3};
            Object.defineProperty(a,i,{configurable:false});
            const ok=Reflect.defineProperty(a,"length",{value:i,writable:false});
            return [a,ok,Object.getOwnPropertyDescriptor(a,"length"),Reflect.set(a,3,9)];`,
        deletion:()=>`const events=[],x=null,y={first:{n:${next()}}};
            const r=[delete x?.p,delete x?.[events.push("key")],delete y?.first.n,
                delete (y.first.n),delete y.first?.missing];
            return [events,r,y];`,
        shadow:()=>`const proto={x:${next()},y:2},o=Object.create(proto);
            Object.defineProperty(o,"x",{value:1});o.z=3;
            const seen=[];for(const key in o)seen.push([key,o[key]]);
            return [Object.keys(o),Reflect.ownKeys(o),seen];`,
        changedDescriptor:()=>`const log=[],sym=Symbol("item"),input={
                get a(){log.push("a");delete this.b;this.c=${next()};return 2;},b:3,[sym]:4};
            const o=${pick(['Object.assign({},input)','{...input}'])};
            return [log,Object.keys(o),o.a,o.b,o.c,o[sym]];`,
        proxyKeyOrder:()=>`const seen=[],target={a:${next()},b:2},proxy=new Proxy(target,{
                ownKeys(t){seen.push("keys");return ["b","a"];},
                getOwnPropertyDescriptor(t,k){seen.push("desc "+k);return Reflect.getOwnPropertyDescriptor(t,k);},
                get(t,k){seen.push("get "+k);return t[k];}
            });
            const out=${pick(['Object.assign({},proxy)','{...proxy}','Object.entries(proxy)','Object.values(proxy)'])};
            return [seen,out];`,
        arrayReceiver:()=>`const l=[],p=[1,2],a=[${next()},2,3],key={valueOf(){l.push(1);return ${n%4};}};
            const ok=Reflect.set(p,"length",key,a);
            return [a,p,l,ok];`,
        prototypeChain:()=>`const base={x:${next()}},o=Object.create(base),l=[];
            const p=new Proxy(o,{getPrototypeOf(t){l.push(1);return Object.getPrototypeOf(t);}});
            l.push(base.isPrototypeOf(p),Object.prototype.isPrototypeOf(p),Reflect.setPrototypeOf(base,o));
            return [l,p.x];`,
        boxedKeys:()=>`const s=String(${next()});
            return [s,Object.getOwnPropertyNames(s),Object.keys(Object(s)),Object.hasOwn(s,"0"),
                Object.prototype.propertyIsEnumerable.call(s,"length"),Object.getOwnPropertyDescriptor(s,"1")];`
    };
    let forwarded;
    const descriptors={
        lockedPrototype:()=>`const p=[1,2],out=[];
            Object.defineProperty(p,"length",{writable:false});
            for(const t of [p,Object.create(p),new Proxy(p,{}),Object.create(new Proxy(p,{}))]){
                const a=[${next()},4,5],log=[],receiver=${pick(['a','{}','new Proxy(a,{})','Object.create(a)'])};
                const ok=Reflect.set(t,"length",{valueOf(){log.push(1);return ${n%4};}},receiver);
                out.push([ok,log,a,Object.hasOwn(receiver,"length")]);
            }
            return out;`,
        convertedLength:()=>`const out=[];
            for(const when of [0,1,2]){
                const a=[${next()},2,3],log=[];
                function lock(){${pick(['Object.freeze(a)','Object.defineProperty(a,"length",{writable:false})'])};}
                if(!when)lock();
                const value={valueOf(){if(log.push(1)===when)lock();return ${pick([1,3])};}};
                const ok=Reflect.set(${pick(['[1,2]','{}','{length:2}'])},"length",value,a);
                out.push([ok,log,a,Object.getOwnPropertyDescriptor(a,"length").writable]);
            }
            return out;`,
        proxyReceiver:()=>{
            forwarded={first:next(),length:n%5};
            return `const a=[${forwarded.first},5,6],log=[];
            const receiver=new Proxy(a,{
                getOwnPropertyDescriptor(t,k){log.push(["get",k]);return Reflect.getOwnPropertyDescriptor(t,k);},
                defineProperty(t,k,d){log.push(["define",k,Object.keys(d)]);return Reflect.defineProperty(t,k,d);}
            });
            const size={valueOf(){log.push("size");return ${forwarded.length};}};
            let outcome;
            try{outcome=Reflect.set(${pick(['{}','[]'])},"length",size,receiver);}
            catch(e){outcome=e.name;}
            return [outcome,a,log];`;
        },
        blockedShrink:()=>`const a=[${next()},1,2,3,4,5],block=${1+n%4};
            Object.defineProperty(a,String(block),{configurable:false});
            const ok=Reflect.defineProperty(a,"length",{value:${n%4},writable:${!!(next()%2)}});
            return [ok,a,Object.getOwnPropertyDescriptor(a,"length"),Reflect.set(a,"5",6)];`,
        receiverAccessor:()=>`const a=[${next()},10],r={},log=[];
            Object.defineProperty(r,"1",{set(v){log.push(v);},get(){return 8;},configurable:true});
            const receiver=${pick(['r','new Proxy(r,{})','Object.create(r)'])};
            const ok=Reflect.set(a,"1",${n},receiver);
            return [ok,log,receiver[1],a,Object.hasOwn(receiver,"1")];`,
        inheritedIndex:()=>`const a=[${next()},2,3],r=[1,,3];
            Object.defineProperty(a,"1",{writable:${!!(n%2)},configurable:${!!(next()%2)}});
            Object.setPrototypeOf(r,a);
            const ok=Reflect.set(r,"1",${k});
            return [ok,a[1],r[1],Object.hasOwn(r,1),Reflect.deleteProperty(r,"1"),r[1]];`,
        frozenAccessor:()=>`const log=[],base=Object.freeze({
                set v(value){log.push([this.name,value]);},get v(){return this.name;}});
            const child=Object.create(base);
            child.name=${next()};Object.freeze(child);
            const target=${pick(['child','new Proxy(child,{})','base'])};
            const ok=Reflect.set(target,"v",${n},child);
            return [ok,log,child.v,Object.hasOwn(child,"v")];`,
        lengthShadow:()=>`const a=[${next()},1,2],o=Object.create(a),log=[];
            const size={valueOf(){log.push(1);return 1;}};
            ${pick(['Object.preventExtensions(o);','Object.seal(a);','Object.freeze(a);',''])}
            const ok=Reflect.set(o,"length",size);
            return [ok,log,o.length===size,a.length,Object.hasOwn(o,"length")];`
    };
    const cases=({descriptors,properties,receivers,lifecycle,compiler,interactions})[suite]??recipes;
    const family=Object.keys(cases)[index%Object.keys(cases).length];
    const body=cases[family]();
    return {index,family,source:wrap(body),forwarded,propertyKeyOrder};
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
