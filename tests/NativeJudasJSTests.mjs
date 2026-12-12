// Linux developer test. Pass the Release build directory containing libjudas_quickjs.a.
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
    assert.doesNotMatch(partial, /entryF64/);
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
    assert.equal(emit(many.slice(0,16).join('\n')).match(/static JSValue kernelf64_/g).length, 16);
    assert.match(emit(many.join('\n')), /No eligible/);
    const mixed = [fixture, pose, direction, direction.replace('direction', 'other').replace('atan2', 'unknown')];
    const both = emit(mixed.join('\n'));
    assert.equal(both.match(/static JSValue kernelf64_/g).length, 2);
    assert.match(both, /return run<2>/);
    assert.match(both, /return run<2, double>/);
    fs.writeFileSync(path.join(temp, 'test.cpp'), `#include "scripting/NativeI32.h"
#include <cstdio>
#include <cstring>
int main() {
    JSRuntime* rt=JS_NewRuntime();
    JSContext* ctx=JS_NewContext(rt);
    auto global=JS_GetGlobalObject(ctx);
    JS_SetPropertyStr(ctx,global,"native",JS_NewCFunction(ctx,JudasNativeI32::entry,"native",1));
    JS_SetPropertyStr(ctx,global,"nativeF",JS_NewCFunction(ctx,JudasNativeI32::entryF64,"nativeF",1));
    JS_FreeValue(ctx,global);
    const char* test=R"TEST(
${fixture}
const source=pick.toString();
function check(ok){ if(!ok)throw Error('native equivalence'); }
for(let n=0;n<128;n++){
    const input=Int32Array.from({length:n},(_,i)=>i%17-3);
    const js=new Int32Array(n), result=new Int32Array(n+2).subarray(1,n+1);
    check(native(source,input,result)===pick(input,js));
    check(result.join(',')===js.join(','));
}
const a=new Int32Array([1,2]), b=new Int32Array([55]);
check(native(source,a,b)===undefined && b[0]===55);
check(native(source,a,a)===undefined);
check(native(source,new Float32Array(2),b)===undefined);
check(native(source+' ',a,b)===undefined);
check(native(source,a)===undefined);
check(native(source,a,a.subarray(1))===undefined);
${direction}
for(const x of [-3, -0, 0, 4]){
    for(const z of [-4, -0, 0, 3]){
        const input=new Float64Array([x,z]), out=new Float64Array(2), ref=new Float64Array(2);
        check(nativeF(direction.toString(),input,out)===direction(input,ref));
        check(out.every((v,i)=>Object.is(v,ref[i])));
        check(nativeF(direction.toString().replace('direction','different'),input,out)===undefined);
    }
}
${pose}
const code=transform.toString();
for(let i=-64;i<=64;i++){
    const v=new Float64Array([i*.17, -0, 0, 1/3, -i, Math.abs(i)%5]);
    const r=new Float64Array(5), buf=new Float64Array(7);
    const actual=buf.subarray(1,6);
    check(Object.is(nativeF(code,v,actual),transform(v,r)));
    check(actual.every((x,j)=>Object.is(x,r[j])) && buf[0]===0 && buf[6]===0);
}
for(const index of [-1, 0.5, 5, NaN, Infinity]){
    const v=new Float64Array([0, 1, 2, 3, 4, index]), out=new Float64Array(5).fill(123);
    check(nativeF(code,v,out)===undefined && out.every(x=>x===123));
}
const val=new Float64Array([1,2,3,4,5,0]), out=new Float64Array(5);
check(nativeF(code,val,val)===undefined);
check(nativeF(code,val,new Float32Array(5))===undefined);
check(nativeF(code+' ',val,out)===undefined);
val[3]=Infinity;
check(nativeF(code,val,out)===undefined && out.every(x=>x===0));
)TEST";
    JSValue result=JS_Eval(ctx,test,std::strlen(test),"fixture.js",JS_EVAL_TYPE_GLOBAL);
    bool ok=!JS_IsException(result);
    if(!ok) {
        auto error=JS_GetException(ctx);
        const char* text=JS_ToCString(ctx,error);
        std::fprintf(stderr,"%s\\n",text);
        JS_FreeCString(ctx,text);
        JS_FreeValue(ctx,error);
    }
    JS_FreeValue(ctx,result);
    JS_FreeContext(ctx);
    JS_FreeRuntime(rt);
    return ok?0:1;
}
`);
    const binary=path.join(temp,'test');
    execFileSync(process.env.CXX || 'c++', ['-std=c++17','-O2','-fno-fast-math','-ffp-contract=off','-I'+path.join(root,'src'),
        '-I'+path.join(root,'third_party/quickjs'),cpp,path.join(temp,'test.cpp'),
        path.join(build,'libjudas_quickjs.a'),'-pthread','-ldl','-lm','-o',binary], {stdio:'inherit'});
    execFileSync(binary, [], {stdio:'inherit'});
    console.log('Native JudasJS differential and fallback tests passed');
} finally {
    fs.rmSync(temp, {recursive:true, force:true});
}
