// Run the authored fixture in Node and the generated kernels in a C++ process.
import {runInNewContext} from 'node:vm';
import assert from 'node:assert/strict';
import {execFileSync} from 'node:child_process';
import fs from 'node:fs';
import path from 'node:path';
import {fileURLToPath} from 'node:url';

const root = fileURLToPath(new URL('../', import.meta.url));
const build = path.resolve(process.argv[2]);
const temp = fs.mkdtempSync(path.join(build, 'native-js-test-'));
const source = path.join(temp, 'input.js');
const cpp = path.join(temp, 'generated.cpp');
const fixture = `// @judas-native i32
function pick(src, out) {
    let n = 0;
    for (let i = 0; i < src.length; i++) {
        if (src[i] < 5) {
            out[n] = src[i] + 2;
            n++;
        }
    }
    return n;
}`;
const pose = `// @judas-native f64
function transform(input, out) {
    let angle = input[0] / 2;
    let s = Math.sin(angle);
    let c = Math.cos(angle);
    for (let i = 0; i < 2; i++) {
        let x = input[1 + i * 2];
        let z = input[2 + i * 2];
        out[i * 2] = c*x + s*z;
        out[i * 2 + 1] = c*z - s*x;
    }
    out[4] = input[5] === 0 ? -0.0 : -.25;
    return out[input[5]];
}`;
function emit(code) {
    fs.writeFileSync(source, code);
    execFileSync(process.execPath, [path.join(root, 'scripts/compile_judasjs.mjs'), source, cpp]);
    return fs.readFileSync(cpp, 'utf8');
}
try {
    for (const bad of [fixture.split('\n').slice(1).join('\n'), fixture.replace('5', 'globalThis.x'),
        fixture.replace('n++;', 'foo();'), fixture.replace('n++;', 'while(true) {}'),
        fixture.replace('let n', 'const n'), fixture.replace('n++;', 'src.x = 1;')]) {
        assert.match(emit(bad), /No eligible native kernel/);
    }
    for (const bad of [pose.replace('Math.sin', 'Math.random'), pose.replace('Math.cos', 'instance.cos'),
        'const Math = {};\n' + pose, 'Math.sin = other;\n' + pose,
        pose.replace('input, out', 'Math, out'), pose.replace('s*z', 's**z'), pose + '\n' + pose]) {
        assert.match(emit(bad), /No eligible native kernel/);
    }
    const partial = emit(fixture + '\n' + pose.replace('Math.sin', 'custom'));
    assert.match(partial, /return run<2>/);
    assert.doesNotMatch(partial, /invokeF64/);
    const direction = `// @judas-native f64
function direction(input, out) {
    out[0] = Math.hypot(input[0], input[1]);
    out[1] = Math.atan2(input[0], input[1]);
    return 2;
}`;
    for (const bad of ['Math.hypot()', 'Math.atan2(input[0])', 'Math.sin(1, 2)', 'Math.hypot(1, 2, 3)']) {
        assert.match(emit(direction.replace('Math.hypot(input[0], input[1])', bad)), /No eligible/);
    }
    const many = Array.from({length:17}, (_, i) => direction.replace('direction', 'dir' + i));
    assert.equal(emit(many.slice(0,16).join('\n')).match(/static Result kernelf64_/g).length, 16);
    assert.match(emit(many.join('\n')), /No eligible/);
    const mixed = [fixture, pose, direction, direction.replace('direction', 'other').replace('atan2', 'unknown')];
    const both = emit(mixed.join('\n'));
    assert.equal(both.match(/static Result kernelf64_/g).length, 2);
    assert.match(both, /return run<2>/);
    assert.match(both, /return run<2, double>/);
    const {pick, transform, vector} = runInNewContext(
        [fixture,pose,direction,'({pick,transform,vector:direction})'].join('\n'));
    fs.writeFileSync(path.join(temp,'test.cpp'), `#include "generated.cpp"
#include <cassert>
#include <iostream>
#include <iomanip>
using namespace JudasNativeI32;
int main() {
    std::cout << std::setprecision(17);
    std::string_view picker=R"TEST(${pick.toString()})TEST";
    std::string_view vector=R"TEST(${vector.toString()})TEST";
    std::string_view pose=R"TEST(${transform.toString()})TEST";
    for(int n=0;n<128;n++) {
        int32_t in[128]{}, out[130]{};
        for(int i=0;i<n;i++) in[i]=i%17-3;
        auto value=invoke(picker,{Buffer::slice(in,128,0,n),Buffer::slice(out,130,1,n)});
        assert(value && !out[0] && !out[n+1]);
        std::cout<<*value;
        for(int i=1;i<=n;i++) std::cout<<" "<<out[i];
        std::cout<<"\\n";
    }
    int32_t a[]={1,2}, b[]={55};
    float wrong[5]{};
    assert(!invoke(picker,{Buffer::all(a),Buffer::all(b)}) && b[0]==55);
    assert(!invoke(picker,{Buffer::all(a),Buffer::all(a)}));
    assert(!invoke(picker,{Buffer::all(wrong),Buffer::all(b)}));
    assert(!invoke(std::string(picker)+" ",{Buffer::all(a),Buffer::all(b)}));
    assert(!invoke(picker,{Buffer::all(a)}));
    assert(!invoke(picker,{Buffer::all(a),Buffer::slice(a,2,1,1)}));
    assert(!invoke(picker,{Buffer::all(a),Buffer::slice(b,1,1,2)}));
    for(double x:{-3.,-0.,0.,4.}) for(double z:{-4.,-0.,0.,3.}){
        double input[]={x,z}, out[2]{};
        auto value=invokeF64(vector,{Buffer::all(input),Buffer::all(out)});
        assert(value);
        std::cout<<*value<<" "<<out[0]<<" "<<out[1]<<"\\n";
        assert(!invokeF64("different",{Buffer::all(input),Buffer::all(out)}));
    }
    for(int i=-64;i<=64;i++){
        double v[]={i*.17,-0.,0.,1./3.,-double(i),double(std::abs(i)%5)}, buf[7]{};
        auto value=invokeF64(pose,{Buffer::all(v),Buffer::slice(buf,7,1,5)});
        assert(value && buf[0]==0 && buf[6]==0);
        std::cout<<*value;
        for(int j=1;j<=5;j++) std::cout<<" "<<buf[j];
        std::cout<<"\\n";
    }
    for(double index:{-1.,.5,5.,double(NAN),double(INFINITY)}){
        double v[]={0.,1.,2.,3.,4.,index}, out[]={123.,123.,123.,123.,123.};
        assert(!invokeF64(pose,{Buffer::all(v),Buffer::all(out)}));
        for(double x:out) assert(x==123.);
    }
    double val[]={1.,2.,3.,4.,5.,0.}, out[5]{};
    assert(!invokeF64(pose,{Buffer::all(val),Buffer::all(val)}));
    assert(!invokeF64(pose,{Buffer::all(val),Buffer::all(wrong)}));
    assert(!invokeF64(std::string(pose)+" ",{Buffer::all(val),Buffer::all(out)}));
    val[3]=INFINITY;
    assert(!invokeF64(pose,{Buffer::all(val),Buffer::all(out)}));
    for(double x:out) assert(x==0.);
}
`);
    const binary=path.join(temp,'test');
    execFileSync(process.env.CXX || 'c++', ['-std=c++17','-O2','-fno-fast-math','-ffp-contract=off',
        '-I'+path.join(root,'src'),path.join(temp,'test.cpp'),'-o',binary], {stdio:'inherit'});
    const actual=execFileSync(binary,{encoding:'utf8'}).trim().split('\n').map(line=>line.split(' ').map(Number));
    const samples=[];
    for(let n=0;n<128;n++){
        const input=Int32Array.from({length:n},(_,i)=>i%17-3), out=new Int32Array(n);
        samples.push([pick(input,out),...out]);
    }
    for(const x of [-3,-0,0,4]) for(const z of [-4,-0,0,3]){
        const input=new Float64Array([x,z]), out=new Float64Array(2);
        samples.push([vector(input,out),...out]);
    }
    for(let i=-64;i<=64;i++){
        const v=new Float64Array([i*.17,-0,0,1/3,-i,Math.abs(i)%5]), out=new Float64Array(5);
        samples.push([transform(v,out),...out]);
    }
    // glibc and V8 round a few transcendental results differently. Preserve
    // the exact pre-retirement expectations for these nine output cells
    // (126231ea), including the two scalar results. No epsilon for other cells.
    const reference = [
        [131,1,4.242640687119285], [159,4,-25.787143871573473],
        [185,0,-8.311850214216129], [185,4,-8.311850214216129],
        [202,3,-2.638148645415528], [214,3,-2.638148645415528],
        [231,0,8.311850214216129], [231,4,8.311850214216129], [257,4,25.787143871573473]
    ];
    for (const [row,column,value] of reference) {
        assert.ok(Math.abs(samples[row][column]-value) <= Math.abs(value)*Number.EPSILON*2);
        samples[row][column]=value;
    }
    assert.equal(actual.length,samples.length);
    samples.forEach((expected,i)=>assert.deepEqual(actual[i],expected,'numeric sample '+i));
    console.log('PASS native numeric kernels, transactional guards and independent samples',samples.length);
} finally {
    fs.rmSync(temp, {recursive:true, force:true});
}
