export function parse() {
    const seen=[];
    const obj=JSON.parse('{"a":1,"b":[null,2,3],"__proto__":42,"a":9}', function(key,value) {
        seen.push([key, Array.isArray(this)]);
        if(key==='1') return undefined;
        return typeof value==='number'?value+1:value;
    });
    const errors=[];
    for(const value of ['+1','1.','01','true false','{"a":1,}','[1,,2]','[1,]', '"\\x10"', '["abc]']) {
        try {JSON.parse(value);} catch(e) {errors.push(e.name);}
    }
    return [obj,seen,Object.keys(obj.b),Object.getPrototypeOf(obj)===Object.prototype,
        Object.hasOwn(obj,'__proto__'),Object.is(JSON.parse('-0'),-0),String(JSON.parse('1e400')),
        JSON.parse('"\\ud800x\\ud83d\\ude80"'),errors];
}

export function stringify() {
    const calls=[];
    const value={first:4,skip:'ignored',second:{toJSON(k) {calls.push(k);return {z:8,a:'z'};}},
        list:[1,undefined,NaN,Infinity,Symbol('id')]};
    const text=JSON.stringify(value,function(k,v) {
        calls.push([k, Array.isArray(this)]);
        if(k==='skip') return undefined;
        return typeof v==='number'?v*2:v;
    },2);
    const selection=JSON.stringify(value,['list','first','first','second','z'],'..');
    const cycle={}; cycle.self=cycle;
    let err;
    try { JSON.stringify(cycle); } catch (e) {err=e.name;}
    return [text,selection,calls,err,JSON.stringify(cycle,['missing']),
        JSON.stringify([5n],(_,v)=>typeof v==='bigint'?String(v):v),
        typeof JSON.stringify(undefined),JSON.stringify({value:'\u0000\n\r\t"\\'})];
}

export function rawFragments() {
    const n=JSON.rawJSON('100000000000000000012345');
    const spellings=['true','null','-0','1e+17','"a\\nb"','false'];
    const fragments=spellings.map(s=>JSON.rawJSON(s));
    const seen=[];
    for (const s of ['{}','[]','[1]','0 ',' 1','',"NaN",'false true','01']) {
        try { JSON.rawJSON(s);seen.push('accepted'); } catch (e) {seen.push(e.name);}
    }
    return [JSON.isRawJSON(n),JSON.isRawJSON({rawJSON:'null'}),JSON.isRawJSON(Object.create(n)),
        Object.getPrototypeOf(n)===null,Object.isFrozen(n),
        Object.getOwnPropertyDescriptor(n,'rawJSON'),JSON.stringify(fragments),
        JSON.stringify({n,plain:{rawJSON:'3'},alt:{toJSON(){return n;}}},null,2),
        JSON.stringify([n,2n],(_,v)=>typeof v==='bigint'?JSON.rawJSON(v):v),seen];
}

export function boxedStringify() {
    const log=[];
    const indent=new Number(2);
    indent.valueOf=function(){log.push('indent');return 4;};
    const keys=['a'];
    Object.defineProperty(keys,'0',{get(){log.push('key');return 'a';}});
    const a=new Number(2);
    a.valueOf=function(){log.push('number');return 7;};
    const text=JSON.stringify({a},keys,indent);

    const s=new String('original');
    s[Symbol.toPrimitive]=function(hint){log.push(hint);return 'abcdefghijk';};
    const plain=JSON.stringify(s);
    const spaced=JSON.stringify([1],null,s);
    const b=new Boolean(false);
    b.valueOf=function(){log.push('should not run');return true;};
    const bool=JSON.stringify(b);

    indent.valueOf=function(){log.push('throw');throw new Error('bad space');};
    let failure;
    try { JSON.stringify({a},keys,indent); } catch (e) { failure=e.message; }
    return [text,plain,spaced,bool,failure,log];
}

export function jsonContext() {
    const text=' {"id": 90071992547409931234, "part":[1.500, -0, true, null, "\\u0042"], "z":1,"z":2.25e+4} ';
    const log=[];
    const result=JSON.parse(text,function(k,v,context) {
        log.push([k,context.source,Object.keys(context),arguments.length]);
        if (k==='id') return BigInt(context.source).toString();
        return v;
    });
    const root=JSON.parse('  -123.000E+1\n',(k,v,ctx)=>ctx.source);
    return [log,result,root];
}

export function reviverChanges() {
    const log=[];
    const updated=JSON.parse('{"first":1,"later":2,"nested":{"x":3},"zero":-0,"same":4}',function(key,value,ctx) {
        if (key==='first') {
            this.later=7;
            this.nested={x:3};
            this.zero=0;
            this.same=4;
        }
        log.push([key,ctx.source]);
        return value;
    });
    return [updated,log];
}

export function reviverPropertyReplacement() {
    const log=[];
    const array=JSON.parse('[1,2]',function(key,value) {
        if (key==='0') Object.defineProperty(this,'1',{
            configurable:true, enumerable:true,
            get(){log.push('get');return 7;},
            set(next){log.push('set:'+next);}
        });
        return key==='1'?value+2:value;
    });
    let object;
    try {
        object=JSON.parse('{"a":1,"b":2}',function(key,value) {
            if (key==='a') Object.defineProperty(this,'b',{configurable:false,writable:false});
            return typeof value==='number'?value+2:value;
        });
    } catch(e) {object=e.name;}
    return [array,Object.getOwnPropertyDescriptor(array,'1'),log,object];
}

export function repeatedKeys() {
    const log=[];
    for (const count of [2,8,9,12]) {
        for (const last of ['3.0','4.0']) {
            const parts=['"x":3'];
            for(let i=2;i<count;++i) parts.push('"k'+i+'":true');
            parts.push('"x":'+last);
            const result=JSON.parse('{'+parts.join(',')+'}',(k,v,ctx)=>{
                if(k==='x')log.push([count,v,ctx.source]);
                return v;
            });
            if(result.x!==Number(last)) throw Error('wrong duplicate value');
        }
    }
    return log;
}
