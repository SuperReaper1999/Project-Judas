export function initializeCollections() {
    const events=[];
    class Table extends Map {
        set(key,value) { events.push(key); return super.set(key,value*3); }
    }
    class Stack extends Set {
        add(value) { return super.add(Math.abs(value)); }
    }
    const table=new Table([[1,5],[2,6],[1,7]]);
    const stack=new Stack([-1,2,-2,3]);
    const size=Object.getOwnPropertyDescriptor(Map.prototype,'size');
    const bad=[()=>Set(),()=>Map([]),()=>Set.prototype.has.call(table,1),
        ()=>Map.prototype.entries.call(stack),()=>size.get.call({}),()=>new Map([0])];
    return [table instanceof Table,table instanceof Map,Stack[Symbol.species]===Stack,
        stack instanceof Stack,table.size,stack.size,events,[...table],[...stack],
        size.get.call(table),size.enumerable,size.configurable,Reflect.set(table,'size',10),
        table.entries===table[Symbol.iterator],stack.keys===stack.values,
        stack.values===stack[Symbol.iterator],
        bad.map(fn=>{try {fn();} catch(e) {return e.name;}})];
}

export function insertAndCompute() {
    const m=new Map([[NaN,5],['a',undefined]]);
    const seen=[];
    const existing=m.getOrInsert(NaN,6);
    const missing=m.getOrInsertComputed(-0,k=>{
        seen.push(Object.is(k,-0));
        m.set(k,7);
        m.set('b',4);
        return 9;
    });
    const present=m.getOrInsertComputed('a',()=>seen.push('bad'));
    const kept=m.getOrInsert(0,11);
    try {m.getOrInsertComputed(0,null);} catch(e) {seen.push(e.name);}
    try {m.getOrInsertComputed(3,()=>{throw 42;});} catch(e) {seen.push(e);}
    return [existing,missing,present,kept,[...m],m.size,m.has(3),seen,Object.is([...new Set([-0])][0],-0)];
}

export function regroup() {
    const bucket=Symbol('type'), shared={};
    const a=Object.groupBy(['N','E','S','W'],(v,i)=>i%2?'__proto__':bucket);
    const b=Map.groupBy([1,2,3,4,5,6],(v,i)=>i%3===1?shared:i%3===2?NaN:-0);
    const text=Object.groupBy('a🙂b',v=>v.length);
    let closed=0;
    function* stream() { try {yield 'one';yield 'two';} finally {closed++;} }
    try { Map.groupBy(stream(),()=>{throw new Error('stop');}); } catch (e) {closed+=10;}
    try { Object.groupBy(stream(),()=>{throw 42;}); } catch (e) {closed+=e;}
    return [a[bucket],a.__proto__,Object.getPrototypeOf(a)===null,Object.keys(a),
        b instanceof Map,b.size,b.get(NaN),b.get(shared),b.get(0),[...b.values()],text,closed];
}

export function setAlgebra() {
    const source=new Set([2,4,3,NaN]), small=new Set([3,2]), large=new Set([3,2,9,NaN,12,14]);
    const other=new Map([[2,5],['four',4]]);
    return [small.isSubsetOf(source),source.isSupersetOf(large),source.isDisjointFrom(small),
        small.isDisjointFrom(new Set([4])),small.isSubsetOf(other),[...source.intersection(small)],
        [...source.intersection(large)],[...source.union(other)],[...source.difference(large)],
        [...source.difference(other)],[...source.symmetricDifference(other)],[...source]];
}

export function setLikeProtocol() {
    const steps=[];
    const other={
        get size() {steps.push('size');return 2;},
        get has() {steps.push('has');return k=>{steps.push(k);return k===1;};},
        get keys() {steps.push('keys');return function*(){
            try {yield 1;yield 1;yield 4;yield 4;} finally {steps.push('closed');}
        };}
    };
    const a=new Set([1,2,3]);
    const b=new Set([1]);
    const subset=b.isSubsetOf(other);
    const disjoint=a.isDisjointFrom(other);
    const supersets=a.isSupersetOf(other);
    const sym=[...a.symmetricDifference(other)];
    const intersection=[...a.intersection(other)];
    const errors=[null,{}, {size:-1}, {size:2,has:true}, {size:0,has(){return false;}}];
    return [subset,disjoint,supersets,sym,intersection,steps,
        errors.map(x=>{try {a.union(x);} catch(e) {return e.name;}})];
}

export function wideCollections() {
    const object={}, symbol=Symbol('key');
    const special=[undefined,null,NaN,-0,Infinity,'0',true,false,1n,'',symbol,Symbol('key'),object,{}];
    const keys=special.concat(Array.from({length:140},(_,i)=>i%2?'group '+i:i+1));
    const map=new Map(), set=new Set();
    keys.forEach((key,i)=>{map.set(key,i);set.add(key);});
    map.set(NaN,900); map.set(0,901); map.set(symbol,902); map.set(object,903);
    const describe=x=>typeof x==='object'&&x!==null||typeof x==='symbol'?['index',keys.indexOf(x)]:
        [typeof x,String(x),Object.is(x,-0)];
    const lookups=keys.map(k=>[map.get(k),set.has(k),map.has(k)]);
    const order=[...map.keys()].map(describe);
    for (const k of keys.slice(9,112)) {map.delete(k);set.delete(k);}
    for (const k of keys.slice(45,90)) {map.set(k,-1);set.add(k);}
    const each=[];
    map.forEach((value,key)=>each.push([value,describe(key)]));
    return [lookups,order,map.size,set.size,each,Array.from(set,describe),
        map.has({}),set.has(Symbol('key')),map.has(1n),map.get(0),map.get(-0)];
}

export function collectionCursors() {
    const ids=Array.from({length:96},(_,i)=>i);
    const map=new Map(ids.map(i=>[i,i+100]));
    const set=new Set(ids);
    const readers=[map.keys(),map.values(),map.entries(),set.values(),set.entries()];
    const walk=n=>readers.map((it,j)=>Array.from({length:n+j},()=>it.next().value));
    const before=walk(11);
    for (let i=0;i<80;i++) {map.delete(i);set.delete(i);}
    for (let i=100;i<118;i++) {map.set(i,i+100);set.add(i);}
    const between=walk(4);
    map.clear(); set.clear();
    for (const i of [3,1,2]) {map.set(i,i+300);set.add(i);}
    const end=readers.map(it=>[...it]);
    map.set(17,42);set.add(42);
    return [before,between,end,readers.map(it=>it.next().done)];
}

export function collectionReentry() {
    const ids=Array.from({length:128},(_,i)=>i);
    const parts=new Map(ids.map(i=>[i,2*i]));
    const result=parts.getOrInsertComputed(202,k=>{
        for(let i=0;i<115;i++)parts.delete(i);
        parts.set(k,'draft');
        for(let i=300;i<372;i++)parts.set(i,-i);
        return 'ready';
    });
    const left=new Set(ids),right=new Set(ids.slice(100).concat([200,500,1000]));
    for(let i=1;i<60;i+=3)left.delete(i);
    return [result,parts.size,parts.get(202),[...parts.values()],
        [...left.intersection(right)],[...left.union(right)],[...left.symmetricDifference(right)],
        [...left.difference(right)],[...Map.groupBy(ids.concat(ids),x=>x).values()].map(xs=>xs.length)];
}
