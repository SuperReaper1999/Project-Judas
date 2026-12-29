// Engine-owned library code. This file is compiled with the gameplay
// emitter at engine build time. It has no script loader or engine imports.
const apply=Reflect.apply;
const define=Object.defineProperty;
const iterator=Symbol.iterator;
const tag=Symbol.toStringTag;
const owns=Object.hasOwn;
function setIteratorProperty(receiver,key,value) {
    requireObject(receiver);
    if (receiver===Iterator.prototype) throw new TypeError('invalid iterator receiver');
    if (owns(receiver,key)) receiver[key]=value;
    else define(receiver,key,{value,writable:true,configurable:true,enumerable:true});
}

function requireObject(value) {
    if (value===null||(typeof value!=='object'&&typeof value!=='function'))
        throw new TypeError('expected an iterator object');
    return value;
}
function callable(value) {
    if (typeof value!=='function') throw new TypeError('expected a function');
    return value;
}
function getIterator(value,strings) {
    if (!strings||typeof value!=='string') requireObject(value);
    const method=value[iterator];
    return method==null?value:requireObject(apply(method,value,[]));
}
function direct(object) {
    return {object,next:object.next,done:false};
}
function completed() {
    return {value:undefined,done:true};
}
function read(cursor) {
    if (cursor.done) return completed();
    // If next itself throws, the iterator has already failed. A consumer's
    // callback error, by contrast, should close the still-live source.
    cursor.done=true;
    const item=requireObject(apply(cursor.next,cursor.object,[]));
    if (item.done) return completed();
    const value=item.value;
    cursor.done=false;
    return {value,done:false};
}
function closeObject(object) {
    const stop=object.return;
    if (stop!=null) requireObject(apply(stop,object,[]));
}
function close(cursor) {
    if (!cursor||cursor.done) return;
    cursor.done=true;
    closeObject(cursor.object);
}
function closeAfterError(cursor) {
    try { close(cursor); } catch (_) { /* Preserve the original throw. */ }
}
function argumentError(object,error) {
    try { closeObject(object); } catch (_) {}
    throw error;
}

export class Iterator {
    constructor() {
        if (new.target===Iterator) throw new TypeError('Iterator is abstract');
    }
    static from(value) {
        const object=getIterator(value,true);
        return object instanceof Iterator?object:new IteratorWrapper(object);
    }
    static zip(inputs,options=undefined) { return zip(inputs,options,false); }
    static zipKeyed(inputs,options=undefined) { return zip(inputs,options,true); }
    static concat(...values) {
        const sources=values.map(value=>[requireObject(value),callable(value[iterator])]);
        let index=0,cursor;
        return new IteratorHelper(()=>{
            while (true) {
                if (!cursor) {
                    if (index===sources.length) return completed();
                    const [object,method]=sources[index++];
                    cursor=direct(requireObject(apply(method,object,[])));
                }
                const item=read(cursor);
                if (!item.done) return item;
                cursor=undefined;
            }
        },()=>close(cursor));
    }
    [Symbol.iterator]() { return this; }
    [Symbol.dispose]() {
        const stop=this.return;
        if (stop!=null) apply(stop,this,[]);
    }
    get [Symbol.toStringTag]() { return 'Iterator'; }
    set [Symbol.toStringTag](value) {
        setIteratorProperty(this,tag,value);
    }
    map(fn) { return lazy(this,'map',fn); }
    filter(fn) { return lazy(this,'filter',fn); }
    flatMap(fn) { return lazy(this,'flatMap',fn); }
    take(count) { return lazy(this,'take',count); }
    drop(count) { return lazy(this,'drop',count); }
    chunks(count) { return lazy(this,'chunks',count); }
    windows(count,undersized=undefined) { return lazy(this,'windows',count,undersized); }
    every(fn) { return consume(this,'every',fn); }
    some(fn) { return consume(this,'some',fn); }
    find(fn) { return consume(this,'find',fn); }
    forEach(fn) { consume(this,'forEach',fn); }
    includes(needle) { return consume(this,'includes',needle); }
    join(separator) { return consume(this,'join',separator); }
    reduce(fn) { return consume(this,'reduce',fn,arguments.length>1,arguments[1]); }
    toArray() { return consume(this,'array'); }
}

// The intrinsic prototype is protected, but derived iterators can shadow it.
define(Iterator.prototype,'constructor',{
    configurable:true,
    get:define(function(){return Iterator;},'name',{value:''}),
    set:define(function(value){setIteratorProperty(this,'constructor',value);},'name',{value:''})
});

class IteratorWrapper extends Iterator {
    #cursor;
    constructor(object) {
        super();
        this.#cursor=direct(object);
    }
    next() {
        const cursor=this.#cursor;
        const item=requireObject(apply(cursor.next,cursor.object,arguments));
        return item.done?completed():{value:item.value,done:false};
    }
    return() {
        const object=this.#cursor.object;
        const stop=object.return;
        return stop==null?completed():requireObject(apply(stop,object,arguments));
    }
}

// Track both the outer and any active inner cursor through the closure.
// Closing before the first next must also release the original source.
class IteratorHelper extends Iterator {
    #pull;
    #finish;
    #running=false;
    #zip;
    #failed=false;
    constructor(pull,finish,zipper=false) {
        super();
        this.#zip=zipper;
        this.#pull=pull;
        this.#finish=finish;
    }
    next() {
        if (this.#failed) throw new TypeError('running zipper');
        if (this.#running) throw new TypeError('iterator is running');
        if (!this.#pull) return completed();
        this.#running=true;
        try {
            const step=this.#pull();
            if (step.done) this.#pull=this.#finish=undefined;
            return step;
        } catch (error) {
            // After a failed zip the bundled player rejects further reads
            // and returns, even though all its inputs have been closed.
            this.#failed=this.#zip;
            try { this.#finish(); } catch (_) {}
            this.#pull=this.#finish=undefined;
            throw error;
        } finally { this.#running=false; }
    }
    return() {
        if (this.#failed) throw new TypeError('running zipper');
        if (this.#running) throw new TypeError('iterator is running');
        const finish=this.#finish;
        this.#pull=this.#finish=undefined;
        if (finish) finish();
        return completed();
    }
}
define(IteratorHelper.prototype,tag,{value:'Iterator Helper',configurable:true});

function lazy(object,mode,option,undersized) {
    requireObject(object);
    let limit=0;
    try {
        if (mode==='drop'||mode==='take') {
            limit=Math.trunc(+option);
            if (Number.isNaN(limit)||limit<0) throw new RangeError('invalid iterator count');
        } else if (mode==='chunks'||mode==='windows') {
            if (!Number.isInteger(option)) throw new TypeError('expected an integer size');
            if (option<1||option>4294967295) throw new RangeError('invalid iterator size');
            if (undersized!==undefined&&undersized!=='only-full'&&undersized!=='allow-partial')
                throw new TypeError('invalid undersized option');
            limit=option;
        } else callable(option);
    } catch (error) { argumentError(object,error); }
    const cursor=direct(object);
    let index=0,inner,window=[];
    function finish() {
        try { close(inner); } finally { close(cursor); }
    }
    return new IteratorHelper(()=>{
        while (true) {
            if (inner) {
                const nested=read(inner);
                if (!nested.done) return nested;
                inner=undefined;
            }
            if (mode==='take'&&index>=limit) {
                close(cursor);
                return completed();
            }
            const item=read(cursor);
            if (item.done) {
                if (window.length&&(mode==='chunks'||(index<limit&&undersized==='allow-partial'))) {
                    const value=window;
                    window=[];
                    return {value,done:false};
                }
                return item;
            }
            const i=index++;
            if (mode==='drop') {
                if (i>=limit) return item;
            } else if (mode==='take') return item;
            else if (mode==='chunks'||mode==='windows') {
                window.push(item.value);
                if (window.length===limit) {
                    const value=window;
                    window=mode==='windows'?window.slice(1):[];
                    return {value,done:false};
                }
            } else {
                const value=option(item.value,i);
                if (mode==='map') return {value,done:false};
                if (mode==='flatMap') inner=direct(getIterator(value,false));
                else if (value) return item;
            }
        }
    },finish);
}

function consume(object,mode,option,initialized=false,total=undefined) {
    requireObject(object);
    try {
        if (mode==='join') option=option===undefined?',':''+option;
        else if (mode!=='array'&&mode!=='includes') callable(option);
    } catch (error) { argumentError(object,error); }
    const cursor=direct(object);
    let index=0,text='';
    const values=[];
    try {
        while (true) {
            const {done,value}=read(cursor);
            if (done) break;
            const i=index++;
            if (mode==='array') values.push(value);
            else if (mode==='join') {
                if (i) text+=option;
                if (value!=null) text+=String(value);
            } else if (mode==='reduce') {
                total=initialized?option(total,value,i):value;
                initialized=true;
            } else if (mode==='includes') {
                if (value===option||(Number.isNaN(value)&&Number.isNaN(option))) return true;
            } else {
                const yes=option(value,i);
                if (mode==='some'&&yes) return true;
                if (mode==='every'&&!yes) return false;
                if (mode==='find'&&yes) return value;
            }
        }
    } catch (error) { closeAfterError(cursor); throw error; }
    finally { close(cursor); }
    if (mode==='array') return values;
    if (mode==='join') return text;
    if (mode==='every') return true;
    if (mode==='some'||mode==='includes') return false;
    if (mode==='reduce') {
        if (!initialized) throw new TypeError('empty iterator without initial value');
        return total;
    }
}

// Acquire inputs in order. On a short row, an early return, or a failure
// during setup, release every open cursor in reverse acquisition order.
function zip(inputs,options,keyed) {
    requireObject(inputs);
    if (options===undefined) options={};
    requireObject(options);
    const supplied=options.mode;
    const mode=supplied===undefined?'shortest':supplied;
    if (mode!=='shortest'&&mode!=='longest'&&mode!=='strict') throw new TypeError('invalid zip mode');
    const padding=mode==='longest'?options.padding:undefined;
    if (padding!==undefined) requireObject(padding);
    const cursors=[],keys=[],fill=[];
    function finish() {
        let failed=false,reason;
        for (let i=cursors.length-1;i>=0;--i) {
            try { close(cursors[i]); }
            catch (e) { if (!failed) {failed=true;reason=e;} }
        }
        if (failed) throw reason;
    }
    try {
        if (keyed) {
            for (const key of Reflect.ownKeys(inputs)) {
                if (!Object.getOwnPropertyDescriptor(inputs,key)?.enumerable) continue;
                const input=inputs[key];
                if (input===undefined) continue;
                keys.push(key);
                cursors.push(direct(getIterator(input,false)));
            }
            if (padding!==undefined) for (const key of keys) fill.push(padding[key]);
        } else {
            for (const input of inputs) cursors.push(direct(getIterator(input,false)));
            if (padding!==undefined) {
                const values=direct(requireObject(apply(padding[iterator],padding,[])));
                while (fill.length<cursors.length) {
                    const item=read(values);
                    if (item.done) break;
                    fill.push(item.value);
                }
                close(values);
            }
        }
    } catch (error) {
        try { finish(); } catch (_) {}
        throw error;
    }
    return new IteratorHelper(()=>{
        const row=keyed?Object.create(null):[];
        let ended=0;
        for (let i=0;i<cursors.length;++i) {
            const item=read(cursors[i]);
            if (item.done) {
                if (mode==='shortest') { finish();return completed(); }
                ++ended;
            }
            if (mode==='strict'&&ended&&ended!==i+1) throw new TypeError('mismatched zip inputs');
            row[keyed?keys[i]:i]=item.done?fill[i]:item.value;
        }
        if (ended===cursors.length) return completed();
        return {value:row,done:false};
    },finish,true);
}

// Web-style error codes exposed by the bundled desktop script runtime.
// The reserved legacy numbers still have constants, but no matching name.
const exceptionCodes=[
    ['INDEX_SIZE','IndexSize'],['DOMSTRING_SIZE'],['HIERARCHY_REQUEST','HierarchyRequest'],
    ['WRONG_DOCUMENT','WrongDocument'],['INVALID_CHARACTER','InvalidCharacter'],['NO_DATA_ALLOWED'],
    ['NO_MODIFICATION_ALLOWED','NoModificationAllowed'],['NOT_FOUND','NotFound'],['NOT_SUPPORTED','NotSupported'],
    ['INUSE_ATTRIBUTE','InUseAttribute'],['INVALID_STATE','InvalidState'],['SYNTAX','Syntax'],
    ['INVALID_MODIFICATION','InvalidModification'],['NAMESPACE','Namespace'],['INVALID_ACCESS','InvalidAccess'],
    ['VALIDATION'],['TYPE_MISMATCH','TypeMismatch'],['SECURITY','Security'],['NETWORK','Network'],
    ['ABORT','Abort'],['URL_MISMATCH','URLMismatch'],['QUOTA_EXCEEDED','QuotaExceeded'],
    ['TIMEOUT','Timeout'],['INVALID_NODE_TYPE','InvalidNodeType'],['DATA_CLONE','DataClone']
];
function domString(value) {
    if (typeof value==='symbol') throw new TypeError('cannot convert a symbol to a string');
    return String(value);
}
export class DOMException {
    #name;
    #message;
    constructor(message='',name='Error') {
        this.#message=domString(message);
        this.#name=domString(name);
        Error.captureStackTrace(this,DOMException);
    }
    get name() { return this.#name; }
    get message() { return this.#message; }
    get code() {
        const name=this.#name;
        for (let i=0;i<exceptionCodes.length;++i) {
            const prefix=exceptionCodes[i][1];
            if (prefix&&prefix+'Error'===name) return i+1;
        }
        return 0;
    }
}
Object.setPrototypeOf(DOMException.prototype,Error.prototype);
define(DOMException.prototype,tag,{value:'DOMException',configurable:true});
for (const field of ['name','message','code'])
    define(DOMException.prototype,field,{enumerable:true});
for (let i=0;i<exceptionCodes.length;++i) {
    const descriptor={value:i+1,enumerable:true};
    const key=exceptionCodes[i][0]+'_ERR';
    define(DOMException,key,descriptor);
    define(DOMException.prototype,key,descriptor);
}

// Both generated using scopes and DisposableStack share these records.
// Capture the disposer when the value is acquired, including the receiver.
export function addDisposableResource(env,value,asynchronous=false) {
    if (asynchronous) {
        // Record a missing async disposer so the scope can coalesce awaits.
        if (value==null) env.stack.push({empty:true});
        else addAsync(env.stack,value);
        env.asynchronous=true;
        return value;
    }
    if (value!=null) {
        const method=callable(requireObject(value)[Symbol.dispose]);
        env.stack.push({method,receiver:value,args:[],immediate:true});
    }
    return value;
}
export function disposeResources(env) {
    let {stack,hasError,error}=env;
    if (env.asynchronous) return disposeAsyncResources(stack,hasError,error);
    while (stack.length) {
        const entry=stack.pop();
        try { apply(entry.method,entry.receiver,entry.args); }
        catch (failure) {
            error=hasError?new SuppressedError(failure,error):failure;
            hasError=true;
        }
    }
    if (hasError) throw error;
}
function active(stack) {
    if (!stack) throw new ReferenceError('stack is disposed');
    return stack;
}
export class DisposableStack {
    #stack=[];
    get disposed() { return this.#stack===undefined; }
    use(value) {
        return addDisposableResource({stack:active(this.#stack)},value);
    }
    defer(method) {
        active(this.#stack).push({method:callable(method),receiver:undefined,args:[]});
    }
    adopt(value,method) {
        active(this.#stack).push({method:callable(method),receiver:undefined,args:[value]});
        return value;
    }
    move() {
        const result=new DisposableStack();
        result.#stack=active(this.#stack);
        this.#stack=undefined;
        return result;
    }
    dispose() {
        const stack=this.#stack;
        if (!stack) return;
        this.#stack=undefined;
        disposeResources({stack,hasError:false,error:undefined});
    }
}
define(DisposableStack.prototype,tag,{value:'DisposableStack',configurable:true});
define(DisposableStack.prototype,Symbol.dispose,{
    value:DisposableStack.prototype.dispose,writable:true,configurable:true
});

// Promise records live in private, collector-visible object slots. The host
// owns the queue and its execution limits. No source is evaluated at runtime.
const enqueue=queueMicrotask;
const species=Symbol.species;
function capability(C) {
    let resolve,reject;
    const promise=new C((yes,no)=>{
        if (resolve!==undefined||reject!==undefined) throw new TypeError('duplicate promise executor');
        resolve=yes;
        reject=no;
    });
    return {promise,resolve:callable(resolve),reject:callable(reject)};
}
function promiseSpecies(p) {
    const C=p.constructor;
    if (C===undefined) return Promise;
    return requireObject(C)[species]??Promise;
}
function react(record,reaction) {
    enqueue(()=>{
        const fulfilled=record.status===1;
        const handler=fulfilled?reaction.yes:reaction.no;
        const {resolve,reject}=reaction.next;
        if (typeof handler!=='function') {
            if (fulfilled) resolve(record.value);
            else reject(record.value);
            return;
        }
        let value;
        try { value=handler(record.value); }
        catch (error) { reject(error); return; }
        resolve(value);
    });
}
function settle(p,status,value) {
    const record=__promiseState(p);
    record.status=status;
    record.value=value;
    const waiting=record.waiting;
    record.waiting=undefined;
    for (let index=0;index<waiting.length;++index) react(record,waiting[index]);
}
function resolving(p) {
    // Each thenable gets a fresh pair. Its caller's pair is already spent,
    // even while we are waiting for it to call us back.
    let done=false;
    const reject=reason=>{
        if (done) return;
        done=true;
        settle(p,2,reason);
    };
    const resolve=value=>{
        if (done) return;
        done=true;
        if (value===p) {
            settle(p,2,new TypeError('promise cannot resolve itself'));
            return;
        }
        if (value!==null&&(typeof value==='object'||typeof value==='function')) {
            let then;
            try { then=value.then; }
            catch (error) { settle(p,2,error); return; }
            if (typeof then==='function') {
                enqueue(()=>{
                    const pair=resolving(p);
                    try { apply(then,value,[pair.resolve,pair.reject]); }
                    catch (error) { pair.reject(error); }
                });
                return;
            }
        }
        settle(p,1,value);
    };
    return {resolve,reject};
}
function resolveFor(C,value) {
    requireObject(C);
    if (__promiseState(value)&&value.constructor===C) return value;
    const {promise,resolve}=capability(C);
    resolve(value);
    return promise;
}
function combine(C,input,mode) {
    const {promise,resolve,reject}=capability(C);
    try {
        const resolveOne=callable(C.resolve);
        const results=[];
        // One reservation for the iterator in case a custom constructor's
        // then() calls either callback synchronously during enumeration.
        let pending=1;
        const finish=()=>{
            if (--pending!==0) return;
            if (mode==='any') reject(new AggregateError(results,'All promises were rejected'));
            else resolve(results);
        };
        for (const entry of input) {
            const item=apply(resolveOne,C,[entry]);
            if (mode==='race') {
                item.then(resolve,reject);
                continue;
            }
            const index=results.length;
            results[index]=undefined;
            ++pending;
            let called=false;
            const store=value=>{
                if (called) return;
                called=true;
                results[index]=value;
                finish();
            };
            if (mode==='all') item.then(store,reject);
            else if (mode==='any') item.then(resolve,store);
            else item.then(value=>store({status:'fulfilled',value}),reason=>store({status:'rejected',reason}));
        }
        if (mode!=='race') finish();
    } catch (error) { reject(error); }
    return promise;
}
export class Promise {
    constructor(executor) {
        callable(executor);
        __promiseState(this,{status:0,value:undefined,waiting:[]});
        const {resolve,reject}=resolving(this);
        try { executor(resolve,reject); }
        catch (error) { reject(error); }
    }
    static get [Symbol.species]() { return this; }
    static resolve(value) { return resolveFor(this,value); }
    static reject(reason) {
        const {promise,reject}=capability(this);
        reject(reason);
        return promise;
    }
    static withResolvers() { return capability(this); }
    static try(fn,...args) {
        const {promise,resolve,reject}=capability(this);
        let value;
        try { value=apply(fn,undefined,args); }
        catch (error) { reject(error); return promise; }
        resolve(value);
        return promise;
    }
    static all(input) { return combine(this,input,'all'); }
    static race(input) { return combine(this,input,'race'); }
    static any(input) { return combine(this,input,'any'); }
    static allSettled(input) { return combine(this,input,'settled'); }
    then(yes,no) {
        const record=__promiseState(this);
        if (!record) throw new TypeError('invalid promise receiver');
        const next=capability(promiseSpecies(this));
        const reaction={yes,no,next};
        if (record.status) react(record,reaction);
        else record.waiting[record.waiting.length]=reaction;
        return next.promise;
    }
    catch(no) { return this.then(undefined,no); }
    finally(callback) {
        const C=promiseSpecies(requireObject(this));
        if (typeof callback!=='function') return this.then(callback,callback);
        return this.then(value=>resolveFor(C,callback()).then(()=>value),
            reason=>resolveFor(C,callback()).then(()=>{throw reason;}));
    }
}
define(Promise.prototype,tag,{value:'Promise',configurable:true});

// Lowered async functions use the same native suspension frames as generators.
// Start immediately. Only a continuation following await enters the queue.
const promiseThen=Promise.prototype.then;
// Private checkpoint check. Read the native record without invoking a
// user-supplied then, species constructor or Promise prototype method.
export function checkAsyncTask(promise) {
    const record=__promiseState(promise);
    if (!record||!record.status) throw new TypeError('queueAsyncTask did not settle at checkpoint');
    if (record.status===2) throw record.value;
}
export function rejectAsync(reason) {
    return new Promise((resolve,reject)=>reject(reason));
}
// A for-await result must be an object, even if its promise fulfilled
// with a primitive. Validate it on the original continuation to avoid an
// extra reaction that would change observable microtask order.
class IteratorStep {
    #result;
    constructor(result) { this.#result=result; }
    static wait(input,pass,fail) {
        const check=input!==null&&(typeof input==='object'||typeof input==='function')&&#result in input;
        const pending=resolveFor(Promise,check?input.#result:input);
        apply(promiseThen,pending,[check?result=>{
            if (result===null||(typeof result!=='object'&&typeof result!=='function'))
                fail(new TypeError('invalid asynchronous iterator result'));
            else pass(result);
        }:pass,fail]);
    }
}
export function awaiter(receiver,args,unused,body) {
    return new Promise((resolve,reject)=>{
        const stream=apply(body,receiver,args??[]);
        function resume(method,value) {
            try {
                const step=stream[method](value);
                if (step.done) resolve(step.value);
                else IteratorStep.wait(step.value,result=>resume('next',result),error=>resume('throw',error));
            } catch (error) { reject(error); }
        }
        resume('next',undefined);
    });
}

// The suspension pass calls this helper once on entry to a for-await loop.
// Capture next at acquisition. Look up return only on an abrupt exit.
// A synchronous source must also unwrap promises carried in its values.
export function asyncValues(input) {
    const method=input[Symbol.asyncIterator];
    const sync=method==null;
    const source=requireObject(apply(sync?input[iterator]:method,input,[]));
    const next=source.next;
    function advance(fn,args) {
        const step=requireObject(apply(fn,source,args));
        const done=!!step.done;
        return apply(promiseThen,resolveFor(Promise,step.value),[value=>({value,done})]);
    }
    function send(fn,args) {
        return sync?advance(fn,args):new IteratorStep(apply(fn,source,args));
    }
    return {
        next(...args) { return send(next,args); },
        get return() {
            const close=source.return;
            if (close==null) return undefined;
            return (...args)=>send(close,args);
        },
        get throw() {
            const raise=source.throw;
            return raise==null?undefined:(...args)=>send(raise,args);
        },
        [Symbol.asyncIterator]() { return this; }
    };
}

// An async generator owns a suspended native frame and an ordered list
// of requests. A private marker distinguishes suspension at await from a
// value yielded to the caller. Only the head request may drive the frame.
class AwaitMarker {
    #value;
    #returning;
    constructor(value,returning=false) { this.#value=value; this.#returning=returning; }
    static is(value) { return value!==null&&(typeof value==='object'||typeof value==='function')&&#value in value; }
    static resume(marker,state) {
        // A delegated return must still be a return after the await. A
        // final result otherwise falls through into code after yield*.
        const method=marker.#returning?'return':'next';
        IteratorStep.wait(marker.#value,result=>continueRequest(state,method,result),
            failure=>continueRequest(state,'throw',failure));
    }
}
export function suspendValue(value) { return new AwaitMarker(value); }
function enqueueRequest(state,method,value,resolve,reject) {
    const request={method,value,resolve,reject,next:undefined};
    if (state.tail) state.tail.next=request;
    else state.head=request;
    state.tail=request;
    if (state.head===request) drive(state);
}
function drive(state) {
    // A batch of next() calls may still be pending after the final return.
    // Consume synchronous completions iteratively to bound the native stack.
    while (state.head) {
        const request=state.head;
        if (request.method==='return') {
            try {
                apply(promiseThen,resolveFor(Promise,request.value),[
                    value=>continueRequest(state,'return',value),
                    error=>continueRequest(state,'throw',error)
                ]);
                return;
            } catch (error) {
                if (!advanceRequest(state,'throw',error)) return;
            }
        } else if (!advanceRequest(state,request.method,request.value)) return;
    }
}
function continueRequest(state,method,value) {
    if (advanceRequest(state,method,value)) drive(state);
}
function advanceRequest(state,method,value) {
    const request=state.head;
    const {resolve,reject}=request;
    try {
        const step=state.stream[method](value);
        if (!step.done&&AwaitMarker.is(step.value)) {
            AwaitMarker.resume(step.value,state);
            return false;
        }
        resolve({value:step.value,done:!!step.done});
    } catch (error) { reject(error); }
    state.head=request.next;
    if (!state.head) state.tail=undefined;
    return true;
}
const asyncIteratorPrototype={
    [Symbol.asyncIterator]() { return this; },
    [Symbol.asyncDispose]() {
        // The close hook is looked up at disposal, even for borrowed calls.
        // Convert lookup/call failures to rejections and discard the result.
        try {
            const close=this.return;
            if (close==null) return resolveFor(Promise,undefined);
            const pending=resolveFor(Promise,apply(close,this,[]));
            return apply(promiseThen,pending,[()=>undefined]);
        } catch (error) {
            return new Promise((_,reject)=>reject(error));
        }
    }
};
define(asyncIteratorPrototype,Symbol.asyncIterator,{enumerable:false});
define(asyncIteratorPrototype,Symbol.asyncDispose,{enumerable:false});
export class AsyncSequence {
    #state;
    constructor(stream) { this.#state={stream,head:undefined,tail:undefined}; }
    next(value) { return new Promise((yes,no)=>enqueueRequest(this.#state,'next',value,yes,no)); }
    throw(error) { return new Promise((yes,no)=>enqueueRequest(this.#state,'throw',error,yes,no)); }
    return(value) { return new Promise((yes,no)=>enqueueRequest(this.#state,'return',value,yes,no)); }
}
Object.setPrototypeOf(AsyncSequence.prototype,asyncIteratorPrototype);
export function asyncGenerator(receiver,args,body) {
    return new AsyncSequence(apply(body,receiver,args));
}

// yield* delegates one request at a time. The synchronous suspension frame
// alternates between issuing a request and receiving its awaited result.
export function asyncDelegator(source) {
    let waiting=false;
    function dispatch(key,value) {
        if (waiting) {
            waiting=false;
            if (key==='throw') throw value;
            return requireObject(value);
        }
        const fn=source[key];
        if (fn==null) {
            if (key==='return') return {value,done:true};
            const close=source.return;
            if (close==null) throw new TypeError('iterator has no throw method');
            const closed=apply(close,source,[]);
            waiting=true;
            return {value:suspendValue(new Promise((yes,no)=>{
                IteratorStep.wait(closed,()=>no(new TypeError('iterator has no throw method')),no);
            })),done:false};
        }
        const result=apply(fn,source,[value]);
        waiting=true;
        return {value:new AwaitMarker(result,key==='return'),done:false};
    }
    return {
        next(value){return dispatch('next',value);},
        throw(value){return dispatch('throw',value);},
        return(value){return dispatch('return',value);},
        [iterator](){return this;}
    };
}

// Asynchronous resources capture the disposer once, on acquisition. A
// synchronous fallback ignores its return value, including thenables.
async function disposeAsyncResources(stack,hasError=false,error=undefined) {
    let needsAwait=false,hasAwaited=false;
    while (stack.length) {
        const {method,receiver,args,sync,empty,immediate}=stack.pop();
        // DisposeResources only needs a separate suspension for empty
        // entries before synchronous cleanup or at the end of the scope.
        if (empty) { needsAwait=true; continue; }
        if (immediate&&needsAwait&&!hasAwaited) {
            await undefined;
            needsAwait=false;
        }
        try {
            const result=apply(method,receiver,args);
            if (!immediate) {
                hasAwaited=true;
                await (sync?undefined:result);
            }
        } catch (failure) {
            error=hasError?new SuppressedError(failure,error):failure;
            hasError=true;
        }
    }
    if (needsAwait&&!hasAwaited) await undefined;
    if (hasError) throw error;
}
function addAsync(stack,value) {
    if (value!=null) {
        const asyncMethod=requireObject(value)[Symbol.asyncDispose];
        const sync=asyncMethod==null;
        const method=callable(sync?value[Symbol.dispose]:asyncMethod);
        stack.push({method,receiver:value,args:[],sync});
    }
    return value;
}
export class AsyncDisposableStack {
    #stack=[];
    get disposed() { return this.#stack===undefined; }
    use(value) { return addAsync(active(this.#stack),value); }
    defer(method) {
        active(this.#stack).push({method:callable(method),receiver:undefined,args:[]});
    }
    adopt(value,method) {
        active(this.#stack).push({method:callable(method),receiver:undefined,args:[value]});
        return value;
    }
    move() {
        const result=new AsyncDisposableStack();
        result.#stack=active(this.#stack);
        this.#stack=undefined;
        return result;
    }
    disposeAsync() {
        try {
            const stack=this.#stack;
            this.#stack=undefined;
            return disposeAsyncResources(stack??[]);
        } catch (error) { return rejectAsync(error); }
    }
}
define(AsyncDisposableStack.prototype,tag,{value:'AsyncDisposableStack',configurable:true});
define(AsyncDisposableStack.prototype,Symbol.asyncDispose,{
    value:AsyncDisposableStack.prototype.disposeAsync,writable:true,configurable:true
});

// LengthOfArrayLike is an internal conversion. User replacements of
// Math methods must not affect it.
const truncateArrayLength=Math.trunc;

// Keep array-like reads and iterator steps sequential. A native async
// iterator owns its values. A synchronous iterator unwraps each promise.
async function arrayFromAsync(C,input,map,that) {
    if (map!==undefined) callable(map);
    const asyncMethod=input[Symbol.asyncIterator];
    const sync=asyncMethod==null;
    const method=sync?input[iterator]:asyncMethod;
    const construct=__constructible(C);
    if (method==null) {
        const size=+input.length;
        const maxLength=9007199254740991;
        const length=size>0?(size>=maxLength?maxLength:truncateArrayLength(size)):0;
        const out=construct?new C(length):new Array(length);
        for (let index=0;index<length;++index) {
            let value=await input[index];
            if (map!==undefined) value=await apply(map,that,[value,index]);
            define(out,index,{value,writable:true,enumerable:true,configurable:true});
        }
        out.length=length;
        return out;
    }
    callable(method);
    const out=construct?new C():[];
    const source=requireObject(apply(method,input,[]));
    const next=source.next;
    let index=0;
    while (true) {
        const result=apply(next,source,[]);
        const step=requireObject(sync?result:await result);
        const done=step.done;
        let value;
        if (sync) value=await step.value;
        // Normal exhaustion is complete. Only abrupt mapping or
        // property creation below closes the iterator.
        if (done) break;
        if (!sync) value=step.value;
        try {
            if (map!==undefined) value=await apply(map,that,[value,index]);
            define(out,index,{value,writable:true,enumerable:true,configurable:true});
            ++index;
        } catch (error) {
            try {
                const stop=source.return;
                if (stop!=null) {
                    const last=apply(stop,source,[]);
                    if (sync) await requireObject(last).value;
                    else await last;
                }
            } catch (_) {}
            throw error;
        }
    }
    out.length=index;
    return out;
}
methods(Array,{fromAsync(input,...rest){return arrayFromAsync(this,input,rest[0],rest[1]);}});

// Small, generic prototype methods share the same property and receiver
// rules as gameplay code. Keep internal references stable across overrides.
const ownDescriptor=Object.getOwnPropertyDescriptor;
const getPrototype=Object.getPrototypeOf;
const box=Object;
const quote=String.prototype.replaceAll;
function receiver(object) {
    if (object==null) throw new TypeError('invalid receiver');
    return box(object);
}
function lookup(object,key,side) {
    let current=receiver(object);
    key=Reflect.ownKeys({[key]:true})[0];
    while (current!==null) {
        const d=ownDescriptor(current,key);
        if (d) return d[side];
        current=getPrototype(current);
    }
}
function methods(target,source) {
    for (const key of Object.keys(source))
        define(target,key,{value:source[key],configurable:true,writable:true});
}
methods(Object.prototype,{
    toLocaleString(){return this.toString();},
    __defineGetter__(key,fn) {
        define(receiver(this),key,{get:callable(fn),configurable:true,enumerable:true});
    },
    __defineSetter__(key,fn) {
        define(receiver(this),key,{set:callable(fn),configurable:true,enumerable:true});
    },
    __lookupGetter__(key){return lookup(this,key,'get');},
    __lookupSetter__(key){return lookup(this,key,'set');}
});

function textTag(self,tag,attribute,value) {
    if (self==null) throw new TypeError('invalid string receiver');
    const body=domString(self);
    const part=attribute?' '+attribute+'="'+apply(quote,domString(value),['"','&quot;'])+'"':'';
    return '<'+tag+part+'>'+body+'</'+tag+'>';
}
methods(String.prototype,{
    anchor(name){return textTag(this,'a','name',name);},
    big(){return textTag(this,'big');},
    blink(){return textTag(this,'blink');},
    bold(){return textTag(this,'b');},
    fixed(){return textTag(this,'tt');},
    fontcolor(color){return textTag(this,'font','color',color);},
    fontsize(size){return textTag(this,'font','size',size);},
    italics(){return textTag(this,'i');},
    link(url){return textTag(this,'a','href',url);},
    small(){return textTag(this,'small');},
    strike(){return textTag(this,'strike');},
    sub(){return textTag(this,'sub');},
    sup(){return textTag(this,'sup');},
    trimLeft:String.prototype.trimStart,
    trimRight:String.prototype.trimEnd
});

const unscopables=Object.create(null);
for (const key of ['at','copyWithin','entries','fill','find','findIndex','findLast','findLastIndex',
                    'flat','flatMap','includes','keys','toReversed','toSorted','toSpliced','values'])
    unscopables[key]=true;
define(Array.prototype,Symbol.unscopables,{value:unscopables,configurable:true});
