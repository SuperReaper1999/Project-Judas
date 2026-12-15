// A separate, short-lived V8 process evaluates only the authored source,
// never a generated library or an observation read from a report. Like
// compiling a replay, running it requires a trusted local test fixture.
import {readFileSync} from 'node:fs';
import {createContext, SourceTextModule, runInContext} from 'node:vm';

async function observe(source) {
    const context=createContext(Object.create(null),{
        codeGeneration:{strings:false,wasm:false},microtaskMode:'afterEvaluate'
    });
    // vm contexts have no host queueMicrotask. Schedule on this realm's
    // promise queue without exposing a callback from the host.
    runInContext('globalThis.queueMicrotask=f=>{Promise.resolve().then(f)}',context);
    const module=new SourceTextModule(source,{context});
    await module.link(()=>{throw Error('generated tests must be self-contained');});
    // Awaiting a promise from another realm can run the observer on the
    // wrong queue. Drain that realm at each boundary, as the player does.
    const options={timeout:1000};
    module.evaluate(options);
    if (module.status==='errored') throw module.error;
    context.__run=module.namespace.run;
    runInContext('globalThis.__out=(0,__run)()',context,options);
    const result=runInContext('JSON.stringify(__out)',context,options);
    if (typeof result!=='string') throw Error('generated test must return JSON');
    return result;
}

for (const source of JSON.parse(readFileSync(0,'utf8')))
    console.log(await observe(source));
