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
