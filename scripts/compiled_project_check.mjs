// Verify complete generated translation units independently of launcher results.
// Extra games are reported separately and never affect the bundled denominator.
import fs from 'node:fs';
import path from 'node:path';
import {createHash} from 'node:crypto';
import {execFileSync} from 'node:child_process';
import {compileLibrary,compileObjects,compileExamples} from './native_objects.mjs';
const [exporter,out,...extra]=process.argv.slice(2);
if (!out) throw Error('usage: node scripts/compiled_project_check.mjs BUILD/judas_export report.json [PROJECT...]');
const projects=fs.readdirSync('projects',{withFileTypes:true}).filter(e=>e.isDirectory()).flatMap(e=>{
    const dir=path.join('projects',e.name);
    return fs.readdirSync(dir).filter(f=>f.endsWith('.judasproj')).map(f=>path.join(dir,f));
}).sort();
if (!projects.length) throw Error('no bundled projects');
function verify(source) {
    execFileSync(process.env.CXX||'c++',['-std=c++17','-Isrc','-x','c++','-fsyntax-only','-'],
        {input:source,stdio:['pipe','ignore','pipe']});
    return createHash('sha256').update(source).digest('hex');
}
const profile={library:verify(compileLibrary()),registered:0,accepted:0,complete:0,bundled:[],extra:[]};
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
        record.diagnostic=String(e.stderr||e.message).slice(0,8192);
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
    profile.examples={compiled:verify(source),modules};
    console.log('PASS',modules.length,'documentation examples, syntax only');
} catch (e) {
    profile.examples={diagnostic:String(e.stderr||e.message).slice(0,8192)};
    console.error('BLOCKED docs',profile.examples.diagnostic.slice(0,400));
    process.exitCode=1;
}
fs.writeFileSync(out,JSON.stringify(profile,null,2)+'\n');
console.log(profile.accepted+'/'+profile.registered+' modules, '+profile.complete+'/'+projects.length+
    ' complete bundled C++ translation units');
