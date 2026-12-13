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
