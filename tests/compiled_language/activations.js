function fold(items, n, visit) {
    const current = items[n];
    return n > 0 ? visit(current) + fold(items, n - 1, visit) : visit(current);
}

export function activationLifetime() {
    const slots = [];
    let sum = 0;
    for (let i = 0; i < 6; ++i) {
        const record = {value:i};
        slots.push(() => ++record.value);
    }
    const a = fold(slots, 5, fn => (sum += fn()));
    const b = slots.map(fn => fn());
    return [a, b, sum];
}

export function indexCases() {
    const values = [1,,3];
    Object.setPrototypeOf(values, {get 1(){ return this[0] + 40; }});
    Object.defineProperty(values, 2, {get(){ return this[0] + 50; }});
    values[-2] = 42;
    values[0.5] = 17;
    values[NaN] = 21;
    const view = new Uint8Array([7,8]);
    return [values[-0], values[1], values[2], values[-2], values[0.5], values[NaN],
            view[-0], view[1], view[2] === undefined];
}

export function orderedExpressions() {
    const calls = [];
    const read = n => (calls.push(n), n);
    const x = [read(1),read(2),read(3)][read(2)];
    const length = [read(4), read(5)]['length'];
    const previous = Math.abs;
    let result;
    try {
        Object.defineProperty(Math, 'abs', {
            configurable: true,
            get() {
                calls.push('target');
                return function(v) { calls.push(this === Math); return v + 10; };
            }
        });
        result = Math.abs(read(-7));
    } finally {
        Object.defineProperty(Math, 'abs', {value:previous, writable:true, configurable:true});
    }
    return [x, length, calls, result, Math.abs(-5), Math.abs('-2'), Math.max(1,2,3)];
}

export function regexState() {
    function instance() { return /[a-z]+/gi; }
    const a = instance(), b = instance();
    const word = 'Hi 123 Bye';
    return [a !== b, a.exec(word)[0], a.lastIndex, b.lastIndex, b.test(word), a.exec(word)[0],
            a.test(word), a.lastIndex, b.lastIndex, word.replace(/[a-z]+/gi, w => w.toUpperCase())];
}

export function liveBindings() {
    const held=[], log=[];
    let i=0;
    // Keep only selected environments alive. Each callback can modify
    // its own captured cell even after several unobserved iterations.
    for (const value of [10,20,30,40,50]) {
        let n=value;
        const get=()=>++n;
        if (++i%2) held.push(get);
        else { log.push(get()); continue; }
    }
    for (let k=0;k<6;k++) {
        if (k%2) held.push(()=>k);
    }
    while (i--) {
        let x=i;
        try { if (x===3) throw x; if (x===1) break; }
        catch (e) { held.push(()=>x+e); }
        finally { log.push(x); }
    }
    const first=held.map(f=>f()),second=held.map(f=>f());
    return [log,first,second];
}

export function stringTests() {
    let n=0;
    const f=()=>{++n; return 'a\0b';};
    const obj={valueOf(){++n;return '1';},toString(){++n;return '1';}};
    return [f()==='a\0b',obj!=='1',obj==='1',1n==='1',true==='true',n,
        'x'===String.fromCharCode(120),'\ud800'!=='\ufffd',null?.v==='undefined'];
}

export function capturedConstants() {
    const kept=[],log=[];
    function create(outside) {
        const label={value:outside};
        for (let i=0;i<4;i++) {
            const step={add:i+5}, offset=i+2;
            const project=n=>label.value+step.add*n+offset;
            // Captures share object identity but must never appear as
            // indexed properties of the arrow itself.
            log.push([Object.keys(project),project[0],project(1)]);
            project[0]=301;
            project[1]=302;
            kept.push(project);
            step.add++;
            if (i%2===0) continue;
            log.push([project(2),project.apply(null,[2])]);
        }
        label.value++;
    }
    create(2); create(10);
    return [log,kept.map(f=>[f(1),f.call(null,3),f[0],f[1],f.length,f.name])];
}

export function sharedCaptures() {
    const trace=[];
    let current=1;
    const variable=()=>++current;
    const later=()=>finish;
    try {later();} catch(e) {trace.push(e.name);}
    const self=n=>n?self(n-1)+1:0;
    const finish=7;
    trace.push(later(),self(5),variable(),variable(),current);
    const next=()=>()=>++current;
    const fn=next();
    current=40;
    class Parent { read(){return this.x;} }
    class Child extends Parent {
        constructor(x){super();this.x=x;}
        run(value) {
            const inner=()=>super.read()+arguments[0]+value;
            return inner;
        }
    }
    const child=new Child(5),read=child.run(6);
    child.x++;
    return [trace,fn(),variable(),current,read()];
}
