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
    assert.match(emit(fixture), /return run<2>/);
    fs.writeFileSync(path.join(temp, 'test.cpp'), `#include "scripting/NativeI32.h"
#include <cstdio>
#include <cstring>
int main() {
    JSRuntime* rt=JS_NewRuntime();
    JSContext* ctx=JS_NewContext(rt);
    auto global=JS_GetGlobalObject(ctx);
    JS_SetPropertyStr(ctx,global,"native",JS_NewCFunction(ctx,JudasNativeI32::entry,"native",1));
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
    execFileSync(process.env.CXX || 'c++', ['-std=c++17','-O2','-I'+path.join(root,'src'),
        '-I'+path.join(root,'third_party/quickjs'),cpp,path.join(temp,'test.cpp'),
        path.join(build,'libjudas_quickjs.a'),'-pthread','-ldl','-lm','-o',binary], {stdio:'inherit'});
    execFileSync(binary, [], {stdio:'inherit'});
    console.log('Native JudasJS differential and fallback tests passed');
} finally {
    fs.rmSync(temp, {recursive:true, force:true});
}
