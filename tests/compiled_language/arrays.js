export function sparse() {
    const list = [, 4, undefined, , 6];
    delete list[1];
    list[7] = 11;
    const visited = [];
    const mapped = list.map((x, i) => (visited.push(i), x ?? 99));
    const empty = Array(4);
    let folded = '';
    try { empty.reduce((a, b) => a + b); } catch (e) { folded = e.name; }
    return [list, list.length, Object.keys(list), Object.keys(mapped), Object.entries(empty),
        [1 in list, 2 in list, 4 in list], visited, mapped, folded, Object.keys([...list]),
        list.indexOf(undefined), list.includes(undefined), list.lastIndexOf(undefined), list.at(-1)];
}

export function methods() {
    const items = [1,,3,4,5];
    const copied = items.slice().copyWithin(0,2,4);
    const reversed = items.toReversed();
    const ordered = items.toSorted((a, b) => b - a);
    const replaced = items.with(-1, 9);
    const spliced = items.toSpliced(1,2,10,11);
    const nested = [9, [1, , [2, [3]]], , 7];
    return [items, copied, reversed, ordered, replaced, spliced, nested.flat(), nested.flat(2),
        nested.flat(Infinity), items.reduceRight((t,x) => t + x,''), items.findLast(x => x <= 4),
        items.findLastIndex(x => x == null), items.flatMap(x => [x, , x * 2]), Array.of(4)];
}

export function mutation() {
    const a = [1,2,3,4], trace = [];
    const result = a.map((value, index, source) => {
        if (index === 0) {
            delete source[1];
            source.push(21, 22);
            source[3] = 40;
        }
        trace.push([value, index, source.length]);
        return value + 1;
    });
    return [result, Object.keys(result), a, trace, Array.from({0:'A',2:'B',length:3})];
}

export function collections() {
    const points = new Map([['north',2],['south',4],['west',6]]);
    const seen = [];
    points.forEach(function(v,k,parent) {
        seen.push(this.label + k + v);
        if (k==='north') { parent.delete(k); parent.set('east',8); }
    },{label:'at-'});
    const cursor = points.keys();
    const head = cursor.next();
    points.delete('south');
    const values = new Set([9,8,7,7]);
    values.forEach((v,key,parent) => {
        seen.push([v,key]);
        if (v===9) { parent.clear(); parent.add(5); }
    });
    return [head, [...cursor], [...points], seen, [...values], points instanceof Map,
        values instanceof Set, typeof points.add, typeof values.get];
}

export function sortingConversions() {
    const one={toString(){count++;return '10';}};
    let count=0;
    const data=[one,,,undefined,{toString(){count++;return '2';}},one,1];
    const order=data.toSorted();
    const checks=[count,order.map(x=>x===one?'one':typeof x),Object.keys(order)];
    count=0;
    data.sort();
    checks.push(count,Object.keys(data),data.map(x=>x===one?'one':typeof x));
    for(const method of ['sort','toSorted']) {
        const result=[7,1,7,2][method]((a,b)=>({[Symbol.toPrimitive](hint){
            if (hint!=='number') throw new Error(hint);
            return a-b;
        }}));
        const words=['\ue000','😃','a','\ud83d','z','\u0000'][method]();
        checks.push(result,words);
        for(const fn of [()=>({valueOf(){throw new RangeError('order');}}),()=>1n,3]) {
            try {Array.prototype[method].call({get length(){checks.push('size');return 2;},0:1,1:2},fn);}
            catch(e) {checks.push(e.name);}
        }
    }
    return checks;
}

export function genericReceivers() {
    const out=[];
    for(const name of ['every','map','filter','flatMap','some','find','findLastIndex','reduce']) {
        const visited=[];
        let first;
        function see(v,i,a) {
            if (!first) first=a;
            visited.push([v,i,typeof a,a===first]);
            return false;
        }
        const fn=name==='reduce'?(s,v,i,a)=>see(v,i,a):see;
        Array.prototype[name].call('ab',fn,0);
        out.push([name,visited]);
    }
    for(const v of ['a',true,3n,Symbol()]) {
        out.push([Array.prototype.toString.call(v),
            Object.prototype.toString.call(Array.prototype.reverse.call(v))]);
    }
    out.push(Array.prototype.toString.call({join(){return this.foo;},foo:'joined'}));
    return out;
}

export function readonlyOperations() {
    const out=[];
    for(const method of ['sort','reverse','copyWithin','fill','shift','unshift','push','pop','splice']){
        for(const a of [[],[1],[1,2],[2,1],[,],[undefined]]){
            const frozen=Object.freeze(a);
            const side={valueOf(){out.push('index');return 0;}};
            const args=method==='fill'?[1,side,0]:method==='copyWithin'?[side,0,0]:[];
            try {
                const v=frozen[method](...args);
                out.push([v===a,v]);
            } catch(e){out.push(e.name);}
        }
    }
    return out;
}

export function copyTraps() {
    const out=[];
    for(const name of ['with','toReversed','toSorted','toSpliced']) {
        const log=[];
        const source=new Proxy([3,,1,undefined],{
            get(t,k){log.push(['get',k]);return t[k];},
            has(t,k){log.push(['has',k]);return k in t;}
        });
        const copy=source[name](...(['with','toSpliced'].includes(name)?[0,1]:[]));
        out.push([name,log,copy,Object.keys(copy)]);
    }
    return out;
}

export function borrowedTypedArrayMethods() {
    const view = new Uint8Array([7, 8, 9]);
    const trace = [];
    Object.defineProperty(view, 'length', {
        configurable: true, get() { trace.push('length'); return 1; }
    });
    const mapped = Array.prototype.map.call(view, (value, index, receiver) => {
        trace.push([index, receiver === view]);
        return value + 1;
    });
    const borrowedAt = Array.prototype.at.call(view, -1);
    const typedAt = view.at(-1);
    const typedMap = Array.from(view.map(value => value + 1));

    Object.defineProperty(view, 'length', {configurable: true, value: 5});
    const sparseMap = Array.prototype.map.call(view, value => value * 2);
    const sparseSlice = Array.prototype.slice.call(view);
    const hasUndefined = Array.prototype.includes.call(view, undefined);
    const undefinedIndex = Array.prototype.indexOf.call(view, undefined);

    Object.defineProperty(view, 'length', {
        get() { throw new RangeError('custom length'); }
    });
    let thrown;
    try { Array.prototype.join.call(view); }
    catch (error) { thrown = error.name; }
    return [trace, mapped, borrowedAt, typedAt, typedMap,
        sparseMap, Object.keys(sparseMap), sparseSlice, Object.keys(sparseSlice),
        hasUndefined, undefinedIndex, thrown, view.at(-1)];
}
