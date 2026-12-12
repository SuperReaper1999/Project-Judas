// node tests/NativeBufferTests.mjs BUILD [CARNAGE_SCRIPTS]
// Only this differential driver links QuickJS. The project player never does.
import assert from 'node:assert/strict';
import {execFileSync} from 'node:child_process';
import fs from 'node:fs';
import path from 'node:path';
import {fileURLToPath} from 'node:url';
const root = fileURLToPath(new URL('../',import.meta.url));
const build = path.resolve(process.argv[2]);
const scripts = process.argv[3];
const work = fs.mkdtempSync(path.join(build,'buffer-test-'));
try {
    const game = path.join(work,'game');
    fs.cpSync(path.join(root,'projects/native_delivery'),game,{recursive:true});
    const entry = path.join(game,'Assets/delivery.js');
    const guide = path.join(game,'Assets/guide.js');
    const source = fs.readFileSync(entry,'utf8');
    const controller = fs.readFileSync(guide,'utf8');
    const cpp = path.join(work,'project.cpp');
    function compile() {
        execFileSync(process.execPath,[path.join(root,'scripts/compile_judasjs.mjs'),
            path.join(game,'Delivery.judasproj'),cpp,'--project',path.join(build,'judas_export')],{stdio:'pipe'});
        return fs.readFileSync(cpp,'utf8');
    }
    const generated = compile();
    const walk = generated.match(/static double (buffer\d+)\(unsigned &budget/)[1];
    const pedals = generated.match(/std::array<double,2> (math\d+_\d+)\(double&/)[1];
    function original(file, name) {
        const signature = 'function ' + name + '(';
        const start = source.indexOf(signature);
        assert.ok(start > 0);
        const fn = source.slice(start,source.indexOf('\n}',start)+2);
        if (scripts) assert.ok(fs.readFileSync(path.join(scripts,file),'utf8').includes(fn),name+' changed');
        return fn;
    }
    const graph = original('workshop.js','walkSupports');
    const pedal = original('vehicle-driver.js','resolveVehiclePedals');
    const yard = scripts ? JSON.parse(fs.readFileSync(path.join(scripts,'yard.js'),'utf8')
        .trim().replace(/^export const yard=/,'').replace(/;$/,'')) :
        [{id:1,parents:[],need:1},{id:2,parents:[1],need:1},{id:3,parents:[2],need:1}];
    const ids = new Map(yard.map((item,i)=>[item.id,i]));
    const starts = [0], parents = [], need = [];
    assert.equal(ids.size, yard.length);
    for (const item of yard) {
        assert.ok(Number.isInteger(item.need) && item.need >= 0 && item.need <= 2147483647);
        for (const id of item.parents) {
            assert.ok(ids.has(id));
            parents.push(ids.get(id));
        }
        starts.push(parents.length);
        need.push(item.need);
    }
    const N = yard.length;
    const js = `${graph}
${pedal}
const starts=new Int32Array([${starts}]),parents=new Int32Array([${parents}]),need=new Int32Array([${need}]);
const live=new Int32Array(${N}),dropped=new Int32Array(${N});
function test(index) {
    live.fill(1); dropped.fill(-1);
    if(index>=0)live[index]=0;
    const n=walkSupports(live,starts,parents,need,dropped);
    return [n,live.join(','),dropped.join(',')].join('|');
}
const state={brakingDirection:0};
function drive(throttle,speed,held) {
    const r=resolveVehiclePedals(state,throttle,speed,held);
    return [state.brakingDirection,r.drive,r.brake].join(',');
}`;
    const driver = path.join(work,'compare.cpp');
    fs.writeFileSync(driver,`#include "project.cpp"
#include "quickjs.h"
#include <cassert>
#include <iostream>
#include <sstream>
#include <vector>
using namespace JudasFixed;
int main() {
    auto *rt = JS_NewRuntime();
    auto *ctx = JS_NewContext(rt);
    auto run = [&](const std::string &code) {
        auto result = JS_Eval(ctx,code.c_str(),code.size(),"reference.js",JS_EVAL_TYPE_GLOBAL);
        assert(!JS_IsException(result));
        const char *p = JS_ToCString(ctx,result);
        assert(p);
        std::string text(p);
        JS_FreeCString(ctx,p);
        JS_FreeValue(ctx,result);
        return text;
    };
    run(${JSON.stringify(js)});
    std::vector<int32_t> live(${N}), starts{${starts}}, parents{${parents}}, need{${need}}, dropped(${N});
    auto view = [](auto &v) { return IntBuffer{v.data(),v.size()}; };
    std::array<IntBuffer,5> buffers{view(live),view(starts),view(parents),view(need),view(dropped)};
    unsigned affected=0,total=0;
    for(int i=-1;i<${N};++i) {
        std::fill(live.begin(),live.end(),1);
        std::fill(dropped.begin(),dropped.end(),-1);
        if(i>=0)live[i]=0;
        unsigned budget=65536;
        const double n=${walk}(budget,buffers);
        affected += n>0;
        total += unsigned(n);
        std::ostringstream actual;
        actual<<n;
        for(const auto *v : {&live,&dropped}) {
            const char *sep="|";
            for(auto x:*v) { actual<<sep<<x; sep=","; }
        }
        assert(run("test("+std::to_string(i)+")")==actual.str());
    }
    unsigned budget=0;
    try { ${walk}(budget,buffers); assert(false); } catch(Retry &) {}
    buffers[1].count=0;
    budget=65536;
    try { ${walk}(budget,buffers); assert(false); } catch(Retry &) {}
    buffers[0].set(0,4294967295.);
    assert(live[0]==-1);
    buffers[0].set(0,-2.8);
    assert(live[0]==-2);
    double state=0;
    int cases=0;
    for(bool held:{false,true}) for(double throttle:{0.,.05,.5,1.,-1.,-.5,-.05,0.})
        for(double speed:{-10.,-.2,0.,.2,10.}) {
            auto output=${pedals}(state,throttle,speed,held);
            std::ostringstream input, actual;
            input<<"drive("<<throttle<<","<<speed<<","<<(held?"true":"false")<<")";
            actual<<state<<","<<output[0]<<","<<output[1];
            assert(run(input.str())==actual.str());
            ++cases;
        }
    JS_FreeContext(ctx);
    JS_FreeRuntime(rt);
    std::cout<<"PASS ${N+1} support cases, "<<affected<<" with drops, "<<total
             <<" total drops, "<<cases<<" pedal samples and array guards\\n";
}`);
    const binary = path.join(work,'compare');
    execFileSync(process.env.CXX || 'c++',['-std=c++17','-O1','-I'+path.join(root,'src'),
        '-I'+path.join(root,'third_party/quickjs'),driver,path.join(build,'libjudas_quickjs.a'),
        '-pthread','-ldl','-lm','-o',binary],{stdio:'inherit'});
    execFileSync(binary,[],{stdio:'inherit'});
    for (const [from,to] of [
        ['Int32Array(3)','Int32Array(dt)'], ['Int32Array(3)','Int32Array(8193)'],
        ['starts, parents, need, dropped);','starts, parents, need, dt);'],
        ['pedals.drive','pedals.unknown'], ['this.state.pedals, controls','this.state.other, controls']
    ]) {
        assert.ok(controller.includes(from));
        fs.writeFileSync(guide,controller.replace(from,to));
        assert.throws(compile,/guide\.js:\d+:\d+: native-only:/);
    }
    for (const [statement,diagnostic] of [
        ['let x; if (dt < 1) x = 1; const y = x;', /local may be uninitialized/],
        ['let x; x += 2;', /local may be uninitialized/],
        ['let x; for (const item of stops) x = 1; const y = x;', /local may be uninitialized/],
        ['let x; if (dt < 1) x = 1; else x = {x:0,y:0,z:0};', /incompatible local assignment/],
        ['const x = 1; x = 2;', /expected mutable local/],
        ['for (const [item] of stops) {}', /unsupported binding or shadowing/],
        ['for (const item of dt) {}', /expected imported array or Int32Array/],
        ['for (const item of stops) { item++; }', /cannot increment a const binding/],
        ['if (dt < 1) {} else { unknown(); }', /expected local/]
    ]) {
        fs.writeFileSync(guide,controller.replace('fixedUpdate(dt) {','fixedUpdate(dt) { '+statement));
        assert.throws(compile,diagnostic);
    }
    const route = path.join(game,'Assets/route.js');
    const data = fs.readFileSync(route,'utf8');
    fs.writeFileSync(guide,"import missing from './route.js';\n"+controller.replace(
        "import {stops, profiles, controls, rig} from './route.js';",''));
    assert.throws(compile,/missing or duplicate default data import/);
    fs.writeFileSync(guide,controller);
    for (const [extra,diagnostic] of [
        ['export default {}; export default {};', /expected one default data export/],
        ['export default run();', /expected finite numeric literal/]
    ]) {
        fs.writeFileSync(route,data+'\n'+extra);
        assert.throws(compile,diagnostic);
    }
    fs.writeFileSync(route,data);
    console.log('PASS loop, branch and default export diagnostics');
    fs.writeFileSync(entry,source.replace('export function walkSupports','function walkSupports'));
    assert.throws(compile,/missing or duplicate imported function walkSupports/);
    fs.writeFileSync(entry, "import {other} from './guide.js';\n" + source);
    fs.writeFileSync(guide, controller + '\nexport function other(x) {return x + 1;}');
    assert.throws(compile,/cyclic class module imports/);
    console.log('PASS private helper visibility, cycle, buffer bounds, argument and state diagnostics');
    const calibration = path.join(root,'projects/developer_lab/Assets/scripts/calibration.js');
    fs.copyFileSync(calibration,path.join(work,'calibration.js'));
    const probe = path.join(work,'probe.js');
    fs.writeFileSync(probe,`// @judas-standalone
import {calibratedDistance} from './calibration.js';
export default class {
    constructor({entity}) { this.entity = entity; this.state = {ticks:0}; }
    fixedUpdate(dt) {
        const distance = calibratedDistance(dt);
        this.entity.velocity = {x:distance,y:0,z:0};
    }
}`);
    execFileSync(process.execPath,[path.join(root,'scripts/compile_judasjs.mjs'),probe,cpp]);
    fs.writeFileSync(driver,`#include "project.cpp"
int main() {
    using namespace JudasFixed;
    Motion motion{};
    ModuleState shared;
    motion.shared = &shared;
    State state{}, properties{};
    try {
        (void)update(state, properties, motion, 1.0);
    } catch (const std::runtime_error &error) {
        return std::string_view(error.what()).find("Calibration gain must be positive") == 0 ? 0 : 2;
    }
    return 1;
}`);
    execFileSync(process.env.CXX || 'c++',['-std=c++17','-I'+path.join(root,'src'),driver,'-o',binary],
        {stdio:'inherit'});
    execFileSync(binary);
    console.log('PASS unmodified Developer Lab zero-gain guard');
} finally {
    fs.rmSync(work,{recursive:true,force:true});
}
