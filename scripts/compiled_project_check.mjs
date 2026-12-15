// Verify complete generated translation units independently of launcher results.
// Extra games are reported separately and never affect the bundled denominator.
import fs from 'node:fs';
import path from 'node:path';
import {parseArgs} from 'node:util';
import {createHash} from 'node:crypto';
import {execFileSync} from 'node:child_process';
import {compileLibrary,compileStandardLibrary,compileObjects,compileExamples} from './native_objects.mjs';
const {values,positionals:[exporter,out,...extra]}=parseArgs({
    allowPositionals:true,options:{emsdk:{type:'string'},ndk:{type:'string'}}
});
if (!out) throw Error('usage: node scripts/compiled_project_check.mjs BUILD/judas_export report.json [--emsdk DIR] [--ndk DIR] [PROJECT...]');
const projects=fs.readdirSync('projects',{withFileTypes:true}).filter(e=>e.isDirectory()).flatMap(e=>{
    const dir=path.join('projects',e.name);
    return fs.readdirSync(dir).filter(f=>f.endsWith('.judasproj')).map(f=>path.join(dir,f));
}).sort();
if (!projects.length) throw Error('no bundled projects');
// An SDK selects object compilation in place of host syntax checks. Compile
// each distinct unit once per target. Never reuse objects across invocations.
const targets=[];
if (values.emsdk!==undefined) {
    const root=path.resolve(values.emsdk);
    targets.push({name:'wasm',compiler:path.join(root,'upstream/emscripten/em++'),
        nm:path.join(root,'upstream/bin/llvm-nm'),flags:['-pthread'],env:{EM_CONFIG:path.join(root,'.emscripten')}});
}
if (values.ndk!==undefined) {
    const bin=path.resolve(values.ndk,'toolchains/llvm/prebuilt/linux-x86_64/bin');
    for (const [name,triple,machine] of [['arm64-v8a','aarch64',183],['x86_64','x86_64',62]])
        targets.push({name,machine,compiler:path.join(bin,triple+'-linux-android26-clang++'),
            nm:path.join(bin,'llvm-nm'),flags:[]});
}
const sha=data=>createHash('sha256').update(data).digest('hex');
const cross={compilers:{},objects:{}};
const diagnostic=error=>(String(error.stderr||'').trim()||String(error.message||error)).slice(0,8192);
for (const {name,compiler,nm,env} of targets) {
    fs.accessSync(nm,fs.constants.X_OK);
    cross.compilers[name]=execFileSync(compiler,['--version'],{
        env:{...process.env,...env},encoding:'utf8',timeout:30000
    }).split('\n')[0];
}
function compileObject(source,target,symbol) {
    const dir=fs.mkdtempSync(path.join(path.dirname(path.resolve(out)),'.judas-object-'));
    const file=path.join(dir,'unit.o');
    try {
        execFileSync(target.compiler,[...target.flags,'-std=c++17','-fno-fast-math','-ffp-contract=off',
            '-fexceptions','-Isrc','-O0','-x','c++','-c','-','-o',file],{
            input:source,env:{...process.env,...target.env},timeout:210000,stdio:['pipe','ignore','pipe']
        });
        const bytes=fs.readFileSync(file);
        // ELF64, little endian, relocatable and the selected e_machine, or Wasm v1.
        const valid=target.machine
            ? bytes.length>=64 && bytes.toString('latin1',0,6)==='\x7fELF\x02\x01' &&
                bytes.readUInt16LE(16)===1 && bytes.readUInt16LE(18)===target.machine
            : bytes.toString('latin1',0,8)==='\0asm\x01\0\0\0';
        if (!valid) throw Error('unexpected object format or architecture');
        const symbols=execFileSync(target.nm,['--defined-only','--extern-only','--demangle',file],
            {encoding:'utf8',maxBuffer:16*1024*1024,timeout:30000});
        if (!symbols.includes(' T JudasCompiled::'+symbol+'(')) throw Error('missing definition of '+symbol);
        return {sha256:sha(bytes),bytes:bytes.length};
    } finally {
        fs.rmSync(dir,{recursive:true,force:true});
    }
}
function verify(source,symbol='projectModules') {
    const digest=sha(source);
    if (!targets.length) {
        execFileSync(process.env.CXX||'c++',['-std=c++17','-Isrc','-x','c++','-fsyntax-only','-'],
            {input:source,stdio:['pipe','ignore','pipe']});
        return digest;
    }
    const objects=cross.objects[digest] ??= {};
    const errors=[];
    for (const target of targets) {
        try {
            objects[target.name] ??= compileObject(source,target,symbol);
        } catch(e) {
            objects[target.name]={diagnostic:diagnostic(e)};
        }
        if (objects[target.name].diagnostic!==undefined)
            errors.push(target.name+': '+objects[target.name].diagnostic);
    }
    if (errors.length) {
        const error=Error(errors.join('\n'));
        error.sourceDigest=digest;
        throw error;
    }
    return digest;
}
const profile={registered:0,accepted:0,complete:0,bundled:[],extra:[]};
if (targets.length) {
    profile.cross=cross;
    console.log('Checking objects for',Object.keys(cross.compilers).join(', '));
}
for (const [name,emit,symbol] of [['library',compileLibrary,'buildLibrary'],
                               ['standardLibrary',compileStandardLibrary,'buildStandardLibrary']]) {
    try {
        profile[name]=verify(emit(),symbol);
    } catch(e) {
        profile[name+'Diagnostic']=diagnostic(e);
        console.error('BLOCKED',name,profile[name+'Diagnostic'].slice(0,400));
        process.exitCode=1;
    }
}
for (const [i,file] of [...projects,...extra].entries()) {
    const bundled=i<projects.length;
    const record={project:file,registered:0};
    try {
        const index=JSON.parse(execFileSync(exporter,['--script-index',file],{encoding:'utf8'}));
        record.registered=index.length;
        if (bundled) profile.registered+=index.length;
        const {source,modules}=compileObjects(file,exporter);
        if (modules.length!==index.length || modules.some((m,i)=>m.path!==index[i].path)) throw Error('registry changed');
        record.compiled=verify(source);
        record.modules=modules;
        if (bundled) {
            profile.accepted+=modules.length;
            ++profile.complete;
        }
        console.log('PASS',file,modules.length);
    } catch (e) {
        record.diagnostic=diagnostic(e);
        if (e.sourceDigest) record.source=e.sourceDigest;
        console.log('BLOCKED',file,record.diagnostic.slice(0,400));
        if (bundled) process.exitCode=1;
    }
    (bundled?profile.bundled:profile.extra).push(record);
}
function examplesUnder(dir) {
    return fs.readdirSync(dir,{withFileTypes:true}).flatMap(file=>{
        const name=path.join(dir,file.name);
        return file.isDirectory()?examplesUnder(name):(file.name.endsWith('.js')?[name]:[]);
    }).sort();
}
const examples=examplesUnder('docs/judasjs/examples');
try {
    if (!examples.length) throw Error('no documentation examples');
    const {source,modules}=compileExamples(examples);
    if (modules.length!==examples.length) throw Error('incomplete documentation examples');
    profile.examples={compiled:verify(source),modules};
    console.log('PASS',modules.length,'documentation examples,',targets.length?'objects only':'syntax only');
} catch (e) {
    profile.examples={diagnostic:diagnostic(e)};
    console.error('BLOCKED docs',profile.examples.diagnostic.slice(0,400));
    process.exitCode=1;
}
fs.writeFileSync(out,JSON.stringify(profile,null,2)+'\n');
console.log(profile.accepted+'/'+profile.registered+' modules, '+profile.complete+'/'+projects.length+
    ' complete bundled C++ translation units');
