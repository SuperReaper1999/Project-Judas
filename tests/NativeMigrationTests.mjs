// Run from the engine root with a mixed build and a fresh native_parity report.
import {createHash} from 'node:crypto';
import fs from 'node:fs';
import path from 'node:path';
import assert from 'node:assert/strict';
import {execFileSync} from 'node:child_process';
import {rankMigration,compareMigration} from '../scripts/native_migration.mjs';

const build = path.resolve(process.argv[2]);
const report = JSON.parse(fs.readFileSync(process.argv[3]));
const bundled = report.projects.slice(0, report.summary.bundledProjects);
assert.deepEqual(rankMigration(bundled),report.migration);
assert.equal(report.migration.blocked,report.summary.registered-report.summary.accepted);
const sample = {status:'blocked',sha256:'same',diagnostic:'file:1:1: native-only: test',
    findings:[{feature:'a'},{feature:'a'},{feature:'b'}]};
const grouped = rankMigration([{project:'one',modules:[sample,sample]}]);
assert.equal(grouped.duplicates[0].modules,2);
assert.equal(grouped.firstErrors[0].distinctSources,1);
assert.deepEqual(grouped.review.map(g=>g.modules),[2,2]);

// A newly supported file must not mask another file regressing.
const snapshot = modules => ({summary:{bundledProjects:1}, projects:[
    {project:'game',modules}, {project:'external',modules:[]}
]});
const good = path => ({path,status:'supported'});
const bad = path => ({path,status:'blocked',diagnostic:'blocked'});
const changes = compareMigration(snapshot([good('a'),bad('b'),bad('old'),bad('d')]),
    snapshot([good('b'),bad('a'),bad('new'),{...bad('d'),diagnostic:'next'}]));
for (const [kind,name] of Object.entries({accepted:'b',regressions:'a',added:'new',removed:'old',changedDiagnostics:'d'}))
    assert.deepEqual(changes[kind].map(m => m.path),[name]);
assert.equal(compareMigration(report,report).regressions.length,0);

const copies = ['graffiti_workshop','particle_v2_lab','physics_stress_lab','renderer_v2_lab'];
const originals = copies.map(folder => {
    const base = 'projects/'+folder;
    const asset = 'Assets/scripts/math.js';
    const mod = bundled.find(p=>path.dirname(p.project)===base).modules.find(m=>m.path===asset);
    assert.equal(mod.status,'supported');
    assert.ok(mod.findings.some(f=>f.feature==='indexed assignment' && f.line>0 && f.column>0));
    return fs.readFileSync(path.join(base,asset),'utf8');
});
assert.equal(new Set(originals).size,1);
const work = fs.mkdtempSync(path.join(build,'migration-test-'));
try {
    // A failed class and a complete project must not leak state into one
    // another. Repeating the first project also checks ordering and isolation.
    const manifest = path.join(work,'batch.json'), output = path.join(work,'coverage.json');
    const compiler = 'scripts/compile_judasjs.mjs', exporter = path.join(build,'judas_export');
    function coverage(input,mode) {
        execFileSync(process.execPath,[compiler,input,output,mode,exporter]);
        return JSON.parse(fs.readFileSync(output,'utf8'));
    }
    const partial = 'projects/animation_studio/animation_studio.judasproj';
    const complete = 'projects/native_delivery/Delivery.judasproj';
    const requests = [partial,complete,partial];
    fs.writeFileSync(manifest,JSON.stringify(requests.map(project => ({project,checkCpp:false}))));
    const batch = coverage(manifest,'--coverage-batch');
    const a = coverage(partial,'--coverage'), b = coverage(complete,'--coverage');
    assert.deepEqual(batch,[a,b,a]);
    console.log('PASS batch and isolated project coverage agree');

    const entry = path.join(work,'driver.js'), helper = path.join(work,'math.js');
    fs.writeFileSync(entry,`// @judas-standalone
import {look} from './math.js';
export default class {
 constructor({entity}) {this.owner=entity;this.state={sample:0};}
 fixedUpdate(dt) {
    const q=look({x:dt,y:0,z:-1},{x:0,y:1,z:0});
    this.state.sample=q.w;
 }
}`);
    const compile = () => execFileSync(process.execPath,['scripts/compile_judasjs.mjs',entry,path.join(work,'generated.cpp')],{stdio:'pipe'});
    const source = originals[0];
    fs.writeFileSync(helper,source);
    compile();
    assert.equal(createHash('sha256').update(source).digest('hex'),
        '917b3312426e9a2649001604963af3dcef410c64bc0f7e75b7fc00ede9aca9ba',
        'Review changed helper source before executing the reference');
    function compareRotations(source, camera) {
        const js = source.replaceAll('export ','') + `
    function reference(x,y,z,u,v,w) {
     const q=${camera ? 'camera({x,y,z},{x:u,y:v,z:w}).rotation' : 'look({x,y,z},{x:u,y:v,z:w})'};
     return [q.w,q.x,q.y,q.z].join(' ');
    }`;
        const cpp = path.join(work,'compare.cpp');
        fs.writeFileSync(cpp,`#include "generated.cpp"
    #include "quickjs.h"
    #include <cassert>
    #include <sstream>
    #include <iostream>
    int main(){
     auto *rt=JS_NewRuntime();
     auto *ctx=JS_NewContext(rt);
     auto eval=[&](std::string code){
        auto result=JS_Eval(ctx,code.data(),code.size(),"reference.js",JS_EVAL_TYPE_GLOBAL);
        assert(!JS_IsException(result));
        const char *p=JS_ToCString(ctx,result);
        assert(p);
        std::string text(p);
        JS_FreeCString(ctx,p);
        JS_FreeValue(ctx,result);
        return text;
     };
     eval(${JSON.stringify(js)});
     int cases=0;
     for(int x=-2;x<=2;x++) for(int y=-2;y<=2;y++) for(int z=-2;z<=2;z++)
     for(int sign : {-1,1}){
        if(!x && !z) continue;
        auto q=JudasFixed::math0_${camera ? 7 : 8}({double(x),double(y),double(z)},{0,double(sign),0})${camera ? '.rotation' : ''};
        std::ostringstream code;
        code<<"reference("<<x<<","<<y<<","<<z<<",0,"<<sign<<",0)";
        std::istringstream expected(eval(code.str()));
        for(double actual : {q.w,q.x,q.y,q.z}){
            double ref;
            assert(expected>>ref);
            assert(std::abs(actual-ref)<1e-12);
        }
        ++cases;
     }
     JS_FreeContext(ctx);
     JS_FreeRuntime(rt);
     std::cout<<"PASS "<<cases<<" QuickJS/native ${camera ? "camera" : "look"} rotations"<<std::endl;
    }`);
        const bin = path.join(work,'compare');
        execFileSync(process.env.CXX || 'c++',['-std=c++17','-O1','-Isrc','-Ithird_party/quickjs',cpp,
            path.join(build,'libjudas_quickjs.a'),'-pthread','-ldl','-lm','-o',bin],{stdio:'inherit'});
        execFileSync(bin,[],{stdio:'inherit'});
    }
    compareRotations(source,false);
    for(const bad of ['m[0]=2','i+=2','i=unknown']){
        assert.ok(source.includes('i=2;'));
        fs.writeFileSync(helper,source.replace('i=2;',bad+';'));
        assert.throws(compile,/math\.js:\d+:\d+: native-only:/);
    }
    const camera = fs.readFileSync('projects/connected_workshop/Assets/scripts/math.js','utf8');
    assert.equal(camera,fs.readFileSync('projects/core_scramble/Assets/scripts/math.js','utf8'));
    assert.equal(createHash('sha256').update(camera).digest('hex'),
        '561208f143b4ff4755d64ab8cff3af20aa246788cf12708de446dc88b877030b');
    fs.writeFileSync(entry,fs.readFileSync(entry,'utf8').replaceAll('look','camera').replace('q.w','q.rotation.w'));
    fs.writeFileSync(helper,camera);
    compile();
    compareRotations(camera,true);
    for (const bad of ['', 'w=qx;', 'outer=3;']) {
        fs.writeFileSync(helper,camera.replace('w=s/4;',bad));
        assert.throws(compile,/math\.js:\d+:\d+: native-only:/);
    }
    console.log('PASS migration groups, six unchanged modules and branch diagnostics');
} finally { fs.rmSync(work,{recursive:true,force:true}); }
