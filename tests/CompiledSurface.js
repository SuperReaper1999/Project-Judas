// The validation host supplies its globals for reflection. No game gets
// access to the private engine namespace through this check.
export function inventory(library) {
    const rows=[];
    function collect(path,value) {
        if (!value || (typeof value!=='function'&&typeof value!=='object')) return;
        const seen=new Set();
        let first=true;
        for (let current=value;current;current=Object.getPrototypeOf(current)) {
            if (!first && (current===Function.prototype||current===Object.prototype)) break;
            first=false;
            for(const key of Reflect.ownKeys(current)) {
                if (seen.has(key)) continue;
                seen.add(key);
                if (['name','length','prototype','constructor'].includes(key)) continue;
                const d=Object.getOwnPropertyDescriptor(current,key);
                if (!d) continue;
                const k=typeof key==='symbol'?path+'['+String(key).slice(7,-1)+']':path+'.'+key;
                const type=d.get?'accessor':typeof d.value;
                const fn=type==='function'?d.value:undefined;
                rows.push([k,type,(d.enumerable?'e':'-')+(d.configurable?'c':'-')+(d.writable?'w':'-'),fn?.name,fn?.length]);
            }
        }
    }
    for(const key of Object.getOwnPropertyNames(library)) {
        if (key==='globalThis'||key.startsWith('__')||key==='console'||key==='performance') continue;
        const value=library[key];
        rows.push([key,typeof value,null,typeof value==='function'?value.name:null,typeof value==='function'?value.length:null]);
        collect(key,value);
        if (value && typeof value==='function'&&value.prototype) collect(key+'.prototype',value.prototype);
    }
    collect('(array iterator)',Object.getPrototypeOf([][Symbol.iterator]()));
    collect('(map iterator)',Object.getPrototypeOf((new Map()).keys()));
    collect('(generator)',Object.getPrototypeOf((function*(){})()));
    return rows;
}
