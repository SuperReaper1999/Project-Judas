import assert from 'node:assert/strict';
import {readFileSync} from 'node:fs';
import {runInNewContext} from 'node:vm';

const [wasmPath, sourcePath] = process.argv.slice(2);
const authored = readFileSync(sourcePath, 'utf8');
const js = runInNewContext(authored+'\nupdateSnapshot');
const module = await WebAssembly.compile(readFileSync(wasmPath));
assert.deepEqual(WebAssembly.Module.imports(module), [], 'fixture needs no host runtime');
const {exports} = await WebAssembly.instantiate(module, {});
const input = new Int32Array(exports.memory.buffer, exports.input_ptr(), 4);
const output = new Int32Array(exports.memory.buffer, exports.output_ptr(), 4);
for (let i = -190; i <= 190; ++i) {
    const jsInput = Int32Array.of(i, i * 2 - 1, -i * 3, 2);
    const jsOutput = Int32Array.of(111, 222, 333, 444);
    input.set(jsInput);
    output.set(jsOutput);
    assert.equal(exports.run(), js(jsInput, jsOutput), 'return value at '+i);
    assert.deepEqual(input, jsInput, 'input view at '+i);
    assert.deepEqual(output, jsOutput, 'output view at '+i);
}
// The native path deliberately rejects out-of-subset arithmetic. The first
// write must not reach the output if the later write overflows.
input.set([1, 2, 0x7fffffff, 1]);
output.set([111, 222, 333, 444]);
assert.throws(() => exports.run(), WebAssembly.RuntimeError, 'reject overflow');
assert.deepEqual([...output], [111, 222, 333, 444], 'reject without partial writes');
console.log('WASM: 381 native/V8 parity cases; guarded overflow left output unchanged; zero Wasm imports');
