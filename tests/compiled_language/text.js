export function unicode() {
    const icon=String.fromCodePoint(0x1f680);
    const src='A'+icon+'x';
    const high=src[1], low=src.charAt(2);
    const halves=String.fromCharCode(0xd83d,0xde80);
    const isolated='\ud801';
    const text='Cafe\u0301';
    const errors=[];
    for (const fn of [()=>String.fromCodePoint(0x110000),()=>String.fromCodePoint(1.5),
        ()=>text.normalize('bad'),()=>text.repeat(-1)]) {
        try {fn();} catch(e) {errors.push(e.name);}
    }
    return [src.length,[...src].length,high.charCodeAt(0),low.charCodeAt(0),high+low===icon,
        high.concat(low)===icon,halves===icon,src.codePointAt(1),src.codePointAt(2),
        src.slice(1,2)===high,src.at(-2)===low,src.split('').map(v=>v.charCodeAt(0)),
        high,low,isolated,isolated.isWellFormed(),isolated.toWellFormed(),src.isWellFormed(),
        text.normalize(),text.normalize('NFD'),'\ufb00'.normalize('NFKC'),errors];
}

export function uris() {
    const a = 'https://x.io/a path?q=red&key=å🌙#details';
    const b = "a+'?%#";
    const errors=[];
    for(const v of ['%','%0G','%ff','%c0%af','%ed%a0%80','%e2%82','%f4%90%80%80']) {
        try {decodeURIComponent(v);} catch(e) {errors.push(e.name);}
    }
    try {encodeURI('\ud800');} catch(e) {errors.push(e.name);}
    return [encodeURI(a),decodeURI(encodeURI(a)),decodeURI('%2f%23%20%41'),
        encodeURIComponent(b),decodeURIComponent(encodeURIComponent(b)),errors];
}

export function tagged() {
    let previous;
    const order=[];
    const obj={
        prefix:'field',
        tag(parts,...values) {
            const same=previous===parts;
            previous=parts;
            order.push('tag');
            return [this.prefix,same,Object.isFrozen(parts),Object.isFrozen(parts.raw),
                parts.map(x=>x),parts.raw,values,Object.keys(parts)];
        }
    };
    function tag(v) { return obj.tag`a\n${(order.push('a'),v)}b${(order.push('b'),v+2)}!`; }
    const a=tag(4),b=tag(9),c=obj.tag`\unicode`;
    return [a,b,c,order,String.raw`u\n${3}v`,String.raw({raw:['a','b','c']},1,2)];
}
