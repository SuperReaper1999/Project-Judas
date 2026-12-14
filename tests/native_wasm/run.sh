#!/bin/sh
set -eu
root=$(CDPATH= cd -- "$(dirname -- "$0")/../.." && pwd)
cd "$root"
# Run this script under the workspace storage guard.
out=.cache/native-wasm-i32-smoke
mkdir -p "$out"
: "${WASM_CXX:=clang++}"
command -v "$WASM_CXX" >/dev/null || {
    echo "Set WASM_CXX to clang++ with wasm32 support and a sibling wasm-ld" >&2
    exit 2
}
node scripts/compile_judasjs.mjs tests/native_wasm/Fixture.js "$out/Fixture.generated.inc" --wasm-i32-smoke-body
# Never silently compile an asynchronous return or a loop without a budget.
reject() {
    printf '// @judas-native i32\n%s\n' "$1" > "$out/rejected.js"
    if node scripts/compile_judasjs.mjs "$out/rejected.js" "$out/rejected.inc" --wasm-i32-smoke-body 2>"$out/rejected.log"; then
        echo "Unexpectedly compiled $1" >&2
        exit 1
    fi
    grep -F "rejected.js:2:1: native-only: $2" "$out/rejected.log" >/dev/null || {
        cat "$out/rejected.log" >&2
        exit 1
    }
}
reject 'async function bad(a,b) { return a[0]; }' 'expected one annotated i32 function'
reject 'function bad(a,b) { while (a[0]) {} return 0; }' 'loop budget exceptions'
"$WASM_CXX" --target=wasm32-unknown-unknown -std=c++17 -O2 -nostdlib -ffreestanding \
    -fno-exceptions -fno-rtti -fno-fast-math -ffp-contract=off -I"$out" \
    -Wl,--no-entry,--export=input_ptr,--export=output_ptr,--export=run,--export-memory \
    tests/native_wasm/Fixture.cpp -o "$out/fixture.wasm"
node tests/native_wasm/Run.mjs "$out/fixture.wasm" tests/native_wasm/Fixture.js
