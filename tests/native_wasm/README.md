# First native JudasJS WebAssembly smoke

Run from repository root on a host with Node, the pinned TypeScript parser,
and LLVM clang++ with the wasm32 code generator and wasm-ld:

```sh
export WASM_CXX=/path/to/clang++
python3 tools/workspace_storage.py run -- tests/native_wasm/run.sh
```

An existing LLVM installation is enough; this freestanding check does not
need libc++, an Emscripten sysroot, browser dependencies, or a device. You
can use the clang++ driver shipped in Android NDK r27d, which includes the
WebAssembly backend and linker as well as the Android backend. The test
explicitly selects `wasm32-unknown-unknown`, not any of the Android targets.
For parser setup use `npm ci --prefix tools/verification` or point
`JUDAS_TYPESCRIPT` to the exact pinned installation already on the host.

`scripts/compile_judasjs.mjs` lowers the original annotated JudasJS function
via the existing restricted numeric body emitter. A test-only C++ adapter
supplies the fixed array views. Node instantiates the resulting actual
WebAssembly module with no imports, and V8 separately evaluates the authored
source as a reference. The check compares the return value and both arrays
over 381 inputs and verifies overflow traps without publishing partial writes.

The limited, test-only body output rejects loops (the freestanding adapter does
not provide the native runtime's budget exception machinery). It is not the
full native object-value runtime, an Emscripten game export, proof of browser
gameplay, or a claim that the existing browser player no longer needs QuickJS.
Nothing in the existing player/export path changes. The next integration step
is to link the object emitter, native values, and the existing cross-built ICU
under the pinned Emscripten toolchain, then route a real browser export through
that player with a QuickJS-free link audit and an actual browser run.
