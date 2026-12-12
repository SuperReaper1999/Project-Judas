# Experimental native JudasJS export on Linux

A desktop Release player can link one small integer function from a game
module. The script stays in the package and remains authoritative. The
ordinary editor, player, unmarked modules and unsupported functions use
QuickJS. This first slice requires explicit opt-in at both definition and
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
accepts one marked top-level, non-exported function up to 8,192 source
characters with one to eight distinct Int32Array buffers. Use initialized
integer `let` locals, decimal constants, array indices and lengths, addition,
postfix increments, braced `for` loops, braced `if` checks with `<` or
`===`, array stores and a final numeric return. Calls, closures, aliases,
object access, floating-point literals and general control flow are outside
the slice. Unsupported syntax generates an empty translation unit with a
diagnostic. Invalid JavaScript still fails normally when loaded.

Use ordinary, attached, writable, separate buffers with at most 65,536
elements per view. The adapter copies each view into scratch space and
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
