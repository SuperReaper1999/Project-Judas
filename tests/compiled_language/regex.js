export function construction() {
    const value = new RegExp('[a-z]+', 'yig');
    const same = RegExp(value), other = new RegExp(value), different = RegExp(other,'m');
    const errors = [];
    for(const [p,f] of [['abc','gg'],['','q'],['(',''],['[',''],['a{4,2}','']]) {
        try { new RegExp(p,f); } catch (e) { errors.push(e.name); }
    }
    return [value instanceof RegExp, same===value,other===value,value.source,value.flags,
        value.global,value.sticky,value.ignoreCase,value.multiline,String(value),
        different.flags,RegExp().source,new RegExp('a/b\n').source,Object.keys(value),
        Object.getOwnPropertyDescriptor(value,'lastIndex').configurable,errors];
}

export function anchored() {
    const s='D4 / D900';
    const pattern=/D(\d+)/y;
    const first=pattern.exec(s), a=pattern.lastIndex;
    const blocked=pattern.exec(s), b=pattern.lastIndex;
    pattern.lastIndex=5;
    const found=pattern.test(s), c=pattern.lastIndex;
    pattern.lastIndex=7;
    const search=s.search(pattern);
    const sequence=/[A-Z]/gy;
    return [first[0],first[1],a,blocked,b,found,c,search,pattern.lastIndex,
        'AB3CD'.match(sequence),sequence.lastIndex,'foo42'.match('\\d+')[0],
        'a1b'.search('[0-9]'), /end$/.test('end\n'), /end$/m.test('end\n')];
}

export function captures() {
    const line='oak:02 ash:17 leaf:4';
    const re=/(?<tree_name>[a-z]+):(?<amount>\d+)(?<extra>!?)\b/dg;
    const entry=re.exec(line);
    const result=[entry.index,entry.input,entry.groups,Object.getPrototypeOf(entry.groups)===null,
        entry.indices,entry.indices.groups,entry.indices.groups.tree_name===entry.indices[1]];
    const matches=line.matchAll(re);
    const initial=re.lastIndex;
    re.lastIndex=0;
    const remaining=[];
    for(const part of matches) remaining.push([part[1],part.groups.amount,part.index]);
    const missed=/(?<a>a)?b/d.exec('b');
    return [result,remaining,initial,re.lastIndex,matches.next().done,missed,missed.groups,
        missed.indices,missed.indices.groups, /([a-z]+)-\1/.test('four-four'),
        /(?<word>bar) \k<word>/.test('bar bar'), 'abc111xyz'.match(/(?<=abc)\d+(?=xyz)/)[0]];
}

export function replaceGroups() {
    const samples=['xy1','xy','xy9'];
    const changes=[];
    const re=/(?<key>\w{2})(?<n>\d)?/g;
    const source=samples.join(' ');
    const formatted=source.replace(re,'$<n>_$<key>_$<missing>');
    const mapped=source.replace(re,(all,key,n,offset,text,groups)=>{
        changes.push([all,key,n,offset,text,groups]);
        return groups.key+n;
    });
    return [formatted,mapped,changes,'a1b2c'.split(/(\d)/),'ab'.replaceAll('', '_')];
}

export function unicodePatterns() {
    const s='x🌙y';
    const all=re=>[...s.matchAll(re)].map(m=>[m[0],m.index]);
    const r=/./dug;
    const matches=[...s.matchAll(r)];
    const indices=matches.map(m=>m.indices[0]);
    return [s.match(/./g),s.match(/./gu),all(/(?:)/g),all(/(?:)/gu), s.split(/(?:)/),
        s.split(/(?:)/u),indices,/\ud83c/.test(s), /\u{1f319}/u.test(s),/\p{Letter}+/u.test('Été'),
        /\w/.test('é'),/\d/.test('٣'),/\s/u.test('\ufeff'),s.replaceAll('', '.')];
}
