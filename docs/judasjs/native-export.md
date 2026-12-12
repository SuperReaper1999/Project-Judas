# Experimental native JudasJS export on Linux

A desktop Release player can link multiple integer and floating-point functions
from the same game module. The script stays in the package and remains authoritative. The
ordinary editor, player, unmarked modules and unsupported functions use
QuickJS. Compilation requires explicit opt-in at both definition and
call site. It does not compile general JavaScript or load native plugins.

## Write a self-contained function

```js
// @judas-native i32
function gather(live, output) {
    let n = 0;
    for (let i = 0; i < live.length; i++) {
        if (live[i] === 1) {
            output[n] = i;
            n++;
        }
    }
    return n;
}

function collect(live, output) {
    return globalThis.__judasNativeI32?.(gather.toString(), live, output)
        ?? gather(live, output);
}
```

Use the same arguments for both routes. Evaluate arguments with side effects
once before this expression. The experimental global is installed only in
the opted-in player. Its first argument is the exact function source, including
whitespace. A changed body or unavailable fast path falls back via `??`,
including after a guard fails. A native result of zero is a success.

The compiler parses the module with the TypeScript syntax parser. It emits
C++ from an allowlist of syntax nodes without evaluating the script. It
accepts up to 16 marked top-level, non-exported functions per numeric type, up
to 8,192 source characters each. Supply one to eight distinct typed arrays.
Use initialized `let` locals, decimal constants, array indices and lengths,
addition, postfix increments, braced `for` loops, braced `if` checks with
`<` or `===`, array stores and a final numeric return. Integer functions
use Int32Array views. General calls, closures and arbitrary object access
remain outside the subset. Unsupported syntax in one function leaves
other functions eligible. Duplicate marked names within a numeric type
are skipped. Exceeding the function limit disables that numeric type.
Dispatch compares the full source even for functions with the same arity. Invalid JavaScript still fails normally when loaded.

## Floating-point vectors

Use `// @judas-native f64` and separate Float64Array views for flat vectors.
In addition to the shared syntax, this path accepts decimal fractions,
parentheses, unary minus, subtraction, multiplication, division, conditional
expressions, single-argument `Math.sin` and `Math.cos`, and two-argument
`Math.hypot` and `Math.atan2`. These are
intrinsics. Only opt in code using the standard unmodified global Math,
without shadowing or monkey-patching it. Generated code uses double
precision with fast math and fused multiply-add contraction disabled on
GNU and Clang. Trigonometric results are tested against QuickJS on the
same Linux host. Bit identity on other platforms is unverified.

```js
// @judas-native f64
function rotateXZ(input, output) {
    let x = input[0];
    let z = input[1];
    let s = Math.sin(input[2]);
    let c = Math.cos(input[2]);
    output[0] = c*x + s*z;
    output[1] = c*z - s*x;
    return 2;
}

const source = rotateXZ.toString();
function rotate(input, output) {
    return globalThis.__judasNativeF64?.(source, input, output)
        ?? rotateXZ(input, output);
}
```

Reuse buffers across ticks. Non-finite operands and results, fractional
indices and mismatched view types fall back. Set `JUDAS_DISABLE_NATIVE_F64=1`
to compare the floating-point path alone while leaving integer execution
enabled. The trace option identifies which entry actually ran.

Use ordinary, attached, writable, separate buffers with at most 256 KiB
per view (65,536 integer or 32,768 double elements). The adapter copies each view into scratch space and
commits modified views only after a successful return. Bounds errors,
integer overflow, an unsupported buffer layout or more than 65,536 total
loop iterations select QuickJS without publishing partial writes. VM
exceptions such as detached views or allocation failure can still propagate.
These limits bound native execution independently of interpreter polling.

## Build and export

Use a source checkout and a configured desktop Release build. The optional
generator needs Node and the same TypeScript package as the API checker
(`npm ci --prefix tools/verification` if missing). Set the source path
explicitly on the player's CMake build. Keep generated output inside it.

```sh
python3 tools/workspace_storage.py run -- cmake -S . -B build -DCMAKE_BUILD_TYPE=Release -DJUDAS_NATIVE_JS=/absolute/path/Game/Assets/Scripts/example.js
python3 tools/workspace_storage.py run -- cmake --build build --target judas judas_export
python3 tools/workspace_storage.py run -- ./build/judas_export /absolute/path/Game/Game.judasproj /absolute/path/Package ./build/judas
JUDAS_TRACE_NATIVE_JS=1 /absolute/path/Package/judas
JUDAS_DISABLE_NATIVE_JS=1 /absolute/path/Package/judas
python3 tools/workspace_storage.py run -- node tests/NativeJudasJSTests.mjs build
```

The first run logs successful native calls. The second runs the same
package with the entry disabled. Omit tracing when timing. Measure the
caller including buffer preparation, dispatch and consumption. Compare
the same game ticks and outputs. See the [Carnage measurements](../CARNAGE_PERFORMANCE.md).
Rebuild and re-export after editing the function. Clear the cached option
with `-DJUDAS_NATIVE_JS=` and rebuild the player before ordinary exports.
The standalone package needs neither Node nor a C++ compiler.
