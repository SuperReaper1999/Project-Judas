export function weakKeys() {
    const a={},b={},fn=()=>0;
    const map=new WeakMap([[a,{i:1}],[b,2]]);
    const set=new WeakSet([a,b,b]);
    const first=map.get(a);
    const chain=map.set(fn,4).set(a,3);
    const before=[map.has(a),map.has({}),map.has(null),map.get(b),map.get(fn),
        map.get(a),first.i,chain===map,set.add(fn)===set,set.has(fn),set.has(b)];
    return [before,map.delete(b),map.delete(b),map.get(b),set.delete(a),set.delete(a),
        set.has(a),map instanceof WeakMap,set instanceof WeakSet,
        Object.prototype.toString.call(map),Object.prototype.toString.call(set),
        Object.keys(map),typeof map.size,typeof set[Symbol.iterator]];
}

export function weakValues() {
    const key=Symbol('model'),item={tag:key},record=new WeakRef(item);
    const weak=new WeakMap([[key,item]]);
    const members=new WeakSet([key,item]);
    const ref=new WeakRef(key);
    const shared=Symbol.for('model');
    return [weak.get(key)===item,weak.get(Symbol('model')),weak.has(shared),members.has(item),
        members.has(key),members.has(shared),record.deref()===item,ref.deref()===key,
        record instanceof WeakRef,Object.prototype.toString.call(record),weak.delete(key),weak.has(key)];
}

export function weakFailures() {
    let closed=0;
    function* inputs() {
        try { yield [{},5]; yield [null,1]; } finally { closed++; }
    }
    const global=Symbol.for('member');
    const errors=[()=>new WeakMap(inputs()),()=>new WeakSet([global]),()=>new WeakRef(global),
        ()=>new WeakMap().set(2,1),()=>new WeakRef(null),()=>WeakSet(),
        ()=>WeakMap.prototype.get.call({},{}),()=>WeakRef.prototype.deref.call({})];
    return [errors.map(cb=>{try { cb(); } catch(e) { return e.name; }}),closed];
}

export function weakInsertion() {
    const map=new WeakMap(),item={},b={};
    const events=[];
    const init=k=>{events.push(k===b);map.set(k,100);return 5;};
    const a=map.getOrInsert(item,2);
    const skipped=map.getOrInsertComputed(item,init);
    const added=map.getOrInsertComputed(b,init);
    try {map.getOrInsertComputed(null,init);} catch(e) {events.push(e.name);}
    try {map.getOrInsertComputed(item,2);} catch(e) {events.push(e.name);}
    return [a,skipped,added,map.get(b),events];
}
