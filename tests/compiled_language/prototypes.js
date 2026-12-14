export function legacyStrings() {
    const raw='Ab !@#$%^&*()-_+=[]{}.,?/~\x00\u00fe\u0160🌞\ud800';
    const encoded=escape(raw);
    const invalid='%u123%xx%20%uDFFF%z';
    return [encoded,unescape(encoded)===raw,unescape(invalid),
        'é'.localeCompare('e\u0301'),'a'.localeCompare('b'),'b'.localeCompare('a'),
        'abc'.localeCompare('abb'),'\u{10000}'.localeCompare('\ue000'),
        '  x  '.trimLeft(),'  x  '.trimRight(),String.prototype.trimLeft===String.prototype.trimStart,
        'abcdef'.substr(-3,2),'abcdef'.substr(1,-3),'abc'.substr(1)];
}

export function taggedStrings() {
    const s='Judas & Co.';
    const out=[];
    for (const k of ['anchor','big','blink','bold','fixed','fontcolor','fontsize','italics',
                         'link','small','strike','sub','sup']) out.push(s[k]('a"b"&'));
    try {String.prototype.link.call(null,'x');} catch(e) {out.push(e.name);}
    return out;
}

export function localizedLists() {
    const data=[1,2.5,3n,null,undefined,'Judas',{toLocaleString(){return 'local';}},[5,6]];
    const sparse=[,8,undefined];
    const custom={toString(){return 8;}};
    return [data.toLocaleString(),sparse.toLocaleString(),Uint8Array.of(3,8).toLocaleString(),
        (1234.567).toLocaleString('en-US'),custom.toLocaleString(),Array[Symbol.species]===Array,
        Object.getPrototypeOf(Array.prototype[Symbol.unscopables])===null,
        Object.keys(Array.prototype[Symbol.unscopables]).sort()];
}

export function inheritedAccessors() {
    const key=Symbol('level');
    const parent={};
    function get(){return this.value;}
    function set(value){this.value=value+1;}
    parent.__defineGetter__(key,get);
    parent.__defineSetter__(key,set);
    const child=Object.create(parent);
    child[key]=7;
    const log=[child[key],child.__lookupGetter__(key)===get,child.__lookupSetter__(key)===set];
    Object.defineProperty(child,key,{value:5});
    log.push(child[key],child.__lookupGetter__(key),child.__lookupSetter__(key));
    let count=0;
    const textKey={toString(){count++;return 'x';}};
    parent.__defineGetter__('x',get);
    log.push(child.__lookupGetter__(textKey)===get,count);
    try {child.__defineSetter__('bad',3);} catch(e) {log.push(e.name);}
    return log;
}

export function iteratorPrototypeAccessors() {
    const proto=Iterator.prototype;
    const ctor=Object.getOwnPropertyDescriptor(proto,'constructor');
    const tag=Object.getOwnPropertyDescriptor(proto,Symbol.toStringTag);
    const child=Object.create(proto);
    const result=[ctor.get.name,ctor.set.name,ctor.get.length,ctor.set.length,child.constructor===Iterator];
    try { proto.constructor=1; } catch(e) { result.push(e.name); }
    child.constructor=7;
    result.push(child.constructor,Object.keys(child));
    Object.defineProperty(child,Symbol.toStringTag,{value:'before',writable:true});
    tag.set.call(child,'after');
    result.push(child[Symbol.toStringTag],Object.getOwnPropertyDescriptor(child,Symbol.toStringTag).enumerable);
    return result;
}

export function stringPrototypeLength() {
    const proto=String.prototype;
    const desc=Object.getOwnPropertyDescriptor(proto,'length');
    try {
        const box=new String('');
        return [desc.configurable,desc.writable,Reflect.deleteProperty(proto,'length'),
            Object.hasOwn(proto,'length'),proto.length,Reflect.deleteProperty(box,'length'),box.length];
    } finally { Object.defineProperty(proto,'length',desc); }
}
