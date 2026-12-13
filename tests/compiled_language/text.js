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

export function copiedPrimitives() {
    const key="lead\u0000\ud800";
    let source={name:key.repeat(127),amount:123456789123456789n};
    const old=source.name, stored=new Map([[old,source.amount]]);
    const copy={...source};
    copy.amount++;
    source.name="replaced";
    source=null;
    const saved=stored.get(key.repeat(127));
    const nested=[];
    const a=Symbol({toString(){nested.push(Symbol(key));return key;}});
    const b=nested[0];
    const d={[a]:49,[b]:58};
    return [old===copy.name,copy.name.length,copy.name.slice(-key.length),String(saved),
        String(copy.amount),a!==b,a.description===b.description,d[a],d[b],Reflect.ownKeys(d).length];
}

export function textConversions() {
    const log=[],rows=[];
    function hook(key,v) {return {[Symbol.toPrimitive](hint) {log.push([key,hint]);return v;}};}
    function call(fn) {try{return fn();}catch(e){return e.name;}}
    for (const key of ['slice','substring','substr','at','charAt','charCodeAt','codePointAt',
        'startsWith','endsWith','includes','indexOf','lastIndexOf','padStart','padEnd','repeat','split','normalize']) {
        for (const [x,y] of [[1,2],['a',undefined],[0,Symbol()],[6,'x'],[Symbol(),2],[0n,3]]) {
            log.length=0;
            const result=call(()=>String.prototype[key].call(hook('input',' ab '),hook('x',x),hook('y',y)));
            rows.push([key,result,log.slice()]);
        }
    }
    log.length=0;
    const text=String.fromCharCode(hook('first',65),hook('second',66));
    const code=String.fromCodePoint(hook('code',0x1f604));
    const raw=String.raw({raw:{0:'x',1:'y',get length(){return hook('size',2);}}},1);
    return [rows,text,code,raw,log];
}

export function literalUnits() {
    const text='😄🐈A😄\0!';
    const out=[];
    for(const needle of ['\ud83d','\ude04','🐈','A','\0','!','']) {
        for(const start of [undefined,-1,0,1,2,8,NaN]) {
            out.push([text.indexOf(needle,start),text.lastIndexOf(needle,start),
                text.startsWith(needle,start),text.endsWith(needle,start),text.includes(needle,start),
                text.split(needle,start)]);
        }
        out.push([text.replace(needle,'|'),text.replaceAll(needle,'$&!')]);
    }
    return [out,text.length,' a\t\r\n'.trim(),'\0 a \0'.trim(),'i'.toLocaleUpperCase('tr'),
        'I'.toLocaleLowerCase('tr'),new String('abc').padEnd(1,'!')];
}

export function replacedStringMethods() {
    const trace=[];
    const split=()=> 'abc|def'.split('|',1);
    const trim=x=>x.trim();
    const saved=Object.getOwnPropertyDescriptor(String.prototype,'trim');
    const results=[trim(' a '),split()];
    try {
        String.prototype.trim=function(){return '['+this+']';};
        results.push(trim(' b '));
        Object.defineProperty(String.prototype,'trim',{configurable:true,
            get(){trace.push(['get',typeof this]);return saved.value;}});
        results.push(trim(' c '));
        delete String.prototype.trim;
        Object.defineProperty(Object.prototype,'trim',{configurable:true,
            get(){trace.push(['parent',typeof this]);return saved.value;}});
        results.push(trim(' d '));
        Object.defineProperty(String.prototype,Symbol.split,{configurable:true,
            get(){trace.push('split');return function(value,n){return [typeof this,this,value,n];};}});
        results.push(split(),'abc|def'.split(new String('|'),1));
        const pattern={
            get [Symbol.matchAll]() {trace.push('matchAll');return s=>s.length;},
            get [Symbol.match]() {trace.push('match');return true;},
            get [Symbol.replace]() {trace.push('replace');return (s,t)=>s+t;},
            get flags() {trace.push('flags');return 'g';}
        };
        results.push('abc'.matchAll(pattern),'def'.replaceAll(pattern,'!'));
    } finally {
        delete Object.prototype.trim;
        delete String.prototype[Symbol.split];
        Object.defineProperty(String.prototype,'trim',saved);
    }
    return [results,trace,trim(' e '),split()];
}
