export function usingBlocks() {
    const log=[];
    const open=id=>({id,get [Symbol.dispose]() {
        log.push('open'+id);
        return function(){log.push('end'+this.id);};
    }});
    function choose() {
        using top=open(1);
        try {
            using a=open(2), none=null, empty=undefined, b=open(3);
            return a.id+b.id;
        } finally {log.push('finally');}
    }
    const total=choose();
    for (let i=0;i<3;i++) {
        using item=open(5+i);
        if (i===0) continue;
        if (i===1) break;
    }
    try {
        using first=open(8), malformed={};
    } catch (e) {log.push(e.name);}
    return [log,total];
}

export function usingErrors() {
    const log=[];
    function bad(id) {
        return {[Symbol.dispose](){log.push(id);throw id;}};
    }
    try {
        using one=bad(1),two=bad(2);
        throw 'initial';
    } catch(e) {
        log.push(e.name,e.error,e.suppressed.name,e.suppressed.error,e.suppressed.suppressed);
    }
    try {
        (function(){using result=bad(3);return 4;})();
    } catch(e) {log.push('return',e);}
    return log;
}

export function usingIterations() {
    const log=[];
    function make(id) {return {id,[Symbol.dispose]() {log.push('close'+id);}};}
    function* values() {
        try {yield make(1);yield make(2);yield make(3);} finally {log.push('done');}
    }
    outer: for (using item of values()) {
        log.push(item.id);
        if (item.id===1) continue outer;
        if (item.id===2) break outer;
    }
    for (using init=make(4);init.id<6;init.id++) log.push(init.id);
    return log;
}

export function disposableLifetimes() {
    const log=[];
    const a=new DisposableStack();
    const item={
        tag:'resource',
        [Symbol.dispose]() {log.push(this.tag);}
    };
    const held=a.use(item);
    a.use(null);
    const id=a.adopt(4,function(v) {log.push([v,this===undefined]);});
    a.defer(()=>log.push('last'));
    item[Symbol.dispose]=()=>log.push('wrong');
    const b=a.move();
    const flags=[held===item,id,b instanceof DisposableStack, a.disposed,b.disposed,
        b.dispose===b[Symbol.dispose],Object.prototype.toString.call(b)];
    a.dispose();
    b[Symbol.dispose]();
    b.dispose();
    for (const f of [()=>a.use(item),()=>b.move(),()=>b.defer(()=>{}),
        ()=>new DisposableStack().use({}),()=>new DisposableStack().adopt(1,4)]) {
        try { f(); } catch(e) {log.push(e.name);}
    }
    return [flags,b.disposed,log];
}

export function disposeWithFailure() {
    const log=[];
    const stack=new DisposableStack();
    stack.defer(()=>{log.push(stack.disposed);throw 'first';});
    stack.defer(()=>{log.push('next');throw 'last';});
    try {stack.dispose();}
    catch (e) {log.push(e.name,e.error,e.suppressed);}
    function* owner() {
        using item={ [Symbol.dispose](){log.push('released');} };
        yield 'active';
        yield 'pending';
    }
    const session=owner();
    const active=session.next();
    log.push('running');
    const end=session.return(4);
    const after=session.next();
    return [log,active,end,after];
}

export function usingLabels() {
    const log=[];
    function resource(label) { return {[Symbol.dispose]() { log.push(label); }}; }
    block: {
        using hold=resource('block');
        for (let i=0;i<2;++i) {
            using step=resource(i);
            try {
                using child=resource('inner');
                if (i===0) continue;
                break block;
            } finally { log.push('finally'); }
        }
    }
    return log;
}
