# Compile a whole JudasJS project for Editor Play and desktop Export
<!-- judas-feature: 2.2.0-alpha.1 | Included | Compile JudasJS to C++ for Play and Export -->

The Linux desktop compiles registered scripts to C++ for
Editor Play, Run Project, dedicated servers and standalone games. Keep
writing ordinary JudasJS.
The compiler reads the project registry, follows imports and compiles the
engine's own JudasJS library too. It needs no function annotations, generated
game sources in your project, edits to your calls or hand-written C++ gameplay.

For full-world saves, [check setup needed on load](../SCRIPT_DEBUGGING.md#check-a-full-world-save-before-playing)
before exporting. For runtime choices, [use a table of compiled functions](#runtime-rules-and-eval).

## Launching an installed Linux SDK

Editor Play and Linux Export need Node.js even when opened from the desktop.
The SDK checks an explicit absolute `JUDAS_NODE` executable first, then
absolute PATH directories, NVM_BIN and a user installation under NVM_DIR
(default `~/.nvm`). A numeric NVM default such as `20` selects the newest
matching installed version. With several versions and no numeric default,
set `JUDAS_NODE` in your desktop session and restart the editor. For a
one-off launch from a terminal where Node works, use
`JUDAS_NODE="$(command -v node)" ./judas_editor`.
No shell profile or project .nvmrc is sourced. No downloads run automatically.

## Prepare the authoring build

Use a Linux Release build with the usual engine dependencies, CMake 3.21+,
Ninja, Python 3.11+, Node.js and the pinned parser. The automated comparisons
use Node 24. Install the parser before configuring. Keep the compiler and
engine libraries available on the authoring machine. Players exported with
a fixed registry run independently of the build tools.

```sh
b=build
npm ci --ignore-scripts --prefix tools/verification
python3 tools/workspace_storage.py check
python3 tools/workspace_storage.py run -- cmake -S . -B "$b" -G Ninja -DCMAKE_BUILD_TYPE=Release \
  -DJUDAS_BUILD_CHANNEL=Experimental -DJUDAS_VULKAN=OFF
python3 tools/workspace_storage.py run -- cmake --build "$b" -j2 --target judas_desktop_tools
```

All Linux tools in the SDK inventory use the same compiled engine.
Build `judas_editor` for the editor with its player and exporter. Run
`judas_script_check` with a `.judasproj` to compile and link a project
without running its scripts. Reconfigure older build trees before use and
remove any previous `JUDAS_NATIVE_JS` override. Older installed tools keep
their original behaviour until you replace the installation.

## Full Linux SDK

Keep the staged SDK together. Copy example projects to writable directories.
Use the staged tools from the installation root. Use `JUDAS_SDK_RELEASE=ON`
for a candidate from a clean Release checkout with known provenance.

For a system Vulkan build on Debian or Ubuntu, use compiler notices from the
packages you actually link. For OpenGL alone, set `JUDAS_VULKAN=OFF` and
omit both the notices command and the metadata argument.

```sh
npm ci --ignore-scripts --prefix tools/verification
b=build
notices="$PWD/.cache/test-sdk-notices"
python3 tools/vulkan/debian_compiler_notices.py "$notices"
python3 tools/workspace_storage.py run -- cmake -S . -B "$b" -G Ninja \
  -DCMAKE_BUILD_TYPE=Release -DJUDAS_BUILD_CHANNEL=Experimental \
  -DJUDAS_VULKAN=ON -DJUDAS_VULKAN_PACKAGE_METADATA="$notices"
python3 tools/workspace_storage.py run -- cmake --build "$b" -j2 --target judas_linux_sdk
sdk="$b/linux-vulkan-sdk"  # linux-sdk for OpenGL only
python3 "$sdk/tools/package_sdk.py" verify "$sdk"
python3 "$sdk/tools/inspect_sdk.py" "$sdk" --host-check --output .cache/native-test-host.json
```

Staging verifies the inventory and records `desktop-audit.json` and
`player-link.json` under the build directory. The audit reads the Ninja
build graph, engine archive, public binaries and actual player link inputs.

The authoring dependencies are the same as the compact kit below. Inspect
`share/judas/player/link.json` for the compiler path and system libraries.
The Ubuntu 24.04 check uses Node 24, the system C++ compiler, SDL2 and Vulkan
development packages, binutils and working graphics drivers. Games export
with a fixed registry. No Node or C++ compiler is needed to play them.

```sh
"$sdk/judas_editor" /path/to/game.judasproj
"$sdk/judas_export" /path/to/game.judasproj /path/to/new-package
```

Use the same portable authoring test below for either installation. On a full
SDK it also compiles and links the registered scripts in each shipped project
without executing them. Run `scripts/qualify_sdk.py` as described in
[distribution](../DISTRIBUTION.md). The compiled player must match the
export receipt and SDK build, contain the fixed registry and exclude the
interactive script host.

At `cfea88fe`, the [Ubuntu 24.04 installation test](https://github.com/SuperReaper1999/Project-Judas/actions/runs/49554995012)
relocated the read-only SDK to a second runner without a checkout. It checked
the 15 public tools, compiler and system dependencies, compiled and linked
42 registered scripts across 17 projects, and exercised Play, Export and
standalone save/reload. The project count measures compilation coverage.
See the [Carnage continuation check](../CARNAGE_PERFORMANCE.md#clean-desktop-and-installed-sdk-repeat)
for gameplay evidence from a separate local installation.

## Relocatable Linux script checker

The experimental `JudasScriptCompiler` component installs a standalone
project checker from a native desktop build. Install the pinned parser
with `npm ci --prefix tools/verification` before staging. Choose a new
prefix for each build. The entire directory can move together.

```sh
prefix="$PWD/.cache/script-check-sdk"
python3 tools/workspace_storage.py run -- cmake --build "$b" --target judas_sdk_script_check -j2
python3 tools/workspace_storage.py run -- cmake --install "$b" --component JudasScriptCompiler --prefix "$prefix"
python3 tools/workspace_storage.py run -- "$prefix/bin/judas_sdk_script_check" projects/native_delivery/Delivery.judasproj
```

The checker locates its compiler beside the installed executable under
`share/judas/compiler`. It includes the project's TypeScript parser and
notices, uses Node on PATH and requires the compatible C++ toolchain at
the configured compiler path and the Linux runtime libraries. It reads
trusted projects and compiles and links their scripts without executing
gameplay. It uses an owner-only `judas/editor-play` directory under
`XDG_CACHE_HOME` or `~/.cache`. Run the relocation and stale-header check
with an existing writable scratch directory.

```sh
python3 tools/workspace_storage.py run -- python3 -B projects/native_delivery/Tests/prove_installed_compiler.py "$b" .cache
```

## Relocatable Linux Editor Play and Export

The Experimental native authoring kit contains the editor, source player,
checker, exporter, mod tool, parser and fixed-player link inputs.
See [native scripted mods](../MODDING.md#native-linux-standalone-games)
for preparing trusted replacements after export. Build on Linux with
CMake 3.21 or later, Ninja, a C++ compiler and the pinned parser.
Use a fresh destination. For Vulkan, supply compiler provenance and licence
files matching the actual glslang and SPIR-V Tools build. For system Debian
packages, `tools/vulkan/debian_compiler_notices.py` can collect these.
Omit the notices option for an OpenGL-only build.

```sh
sdk="$PWD/.cache/native-authoring"
python3 tools/workspace_storage.py run -- cmake --build "$b" -j2 --target judas_native_authoring
python3 tools/workspace_storage.py run -- python3 -B tools/stage_native_authoring.py "$b" "$sdk" --vulkan-notices "$notices"
```

Move the directory intact. On a compatible Linux host, put Node and
Python 3.11+ on PATH and provide the configured C++ compiler, compatible
standard library and system link libraries at the paths recorded in
`share/judas/player/link.json`. This development kit assumes a trusted
toolchain and projects. It does not include CMake, engine sources for a
rebuild, or the Android and web SDKs. The installation can be read-only.

```sh
"$sdk/bin/judas_editor" /path/to/game.judasproj
"$sdk/bin/judas_export" /path/to/game.judasproj /path/to/new-package
```

Use Play and Stop normally. Desktop Export compiles the staged scripts and
links the fixed player in a temporary directory. The game runs without the
authoring kit or compiler. Rebuild and restage after engine changes.
To test on a Vulkan desktop with Bubblewrap, provide a launcher that runs
`./Impact/judas` relative to itself. This test hides the checkout, moves
the kit to a read-only path and uses disposable projects and saves.

```sh
python3 tools/workspace_storage.py run -- python3 -B projects/native_delivery/Tests/prove_portable_authoring.py "$sdk" "$launcher" .cache
```

## Runtime and compatibility

Editor Play and the desktop source player compile the saved project modules.
A desktop export links them into the game. [Android](../ANDROID.md) and
[browser](../BROWSER_SUPPORT.md) exports compile the validated project and
audit their player link maps. Compiler errors stop the operation. There is
no interpreter fallback. The [Android ARM64 link check](../../tests/android_native_smoke/README.md)
and [freestanding Wasm comparison](../../tests/native_wasm/README.md)
exercise smaller compiler profiles separately.

### Android and browser compatibility

The three development exports at `4de15c43` used the same generated script
registry per game across WebAssembly, Android ARM64 and Android x86-64.
All nine player link maps identified the compiled registry and native
engine without QuickJS inputs. An unsupported `eval` stopped both exporters
with a script path, line and column in a separate negative check.

| Project | Automated checks |
| --- | --- |
| Delivery | Approach, dock, pause, retry and dock again. Android also covered touch, background return and an update over the earlier ARM64 build. |
| Browser Player Lab | Move, save in third person, restart, restore the camera and exact position, then move again. |
| Tilemap Workshop | Move from Trail to Village, save, restart in Trail, restore Village, move and return to Trail. |

These checks ran in Firefox 157 and Chromium 156 on Linux and on an
Android API 36 x86-64 emulator. Direct SwiftShader 4 used the x86-64 APK
libraries. ARM64 ran through translation with host OpenGL. This leaves
physical-device testing of this build, sustained frame times, thermal
behaviour and broader browser and GPU coverage open.

Browser Player Lab also loaded a save across a same-origin browser
upgrade from `e22e0b6d` to `4de15c43`. Lab and Tilemap retained their
save files across replacement Android installs. On the API 36 emulator,
two early launches of the older Lab APK lost the window during an Android
resource change before writing a save. The upgrade test passed after boot
settled. Changing the display cutout during play also stopped the updated
Lab activity at `4de15c43`.

Separate migration checks transferred a Browser Player Lab save from the
published Linux 2.1 QuickJS player to native Linux, Android x86-64 and
both browsers at `e22e0b6d`. At `5d553468`, a Village save went from
translated Android ARM64 through Chromium and Firefox and back to
Android. Each receiving player loaded the file, moved and saved again.
The harness copied the files between isolated stores. To test other
projects at compile time, use the
[cross-platform object check](#cross-platform-script-objects).

## Experimental multicore scripting

Native Linux exports automatically consider eligible numeric maps during
fixed updates. No script annotations are needed. Set `JUDAS_PARALLEL_MAP=0`
for a serial control or `1` to request workers whenever available.
Set `JUDAS_TRACE_MAP=1` to log row counts, worker participation, elapsed
nanoseconds and the learned preference. Editor debugger callbacks stay serial.

The compiler recognises dense numeric expressions such as
`Math.min(...samples.map(x => Math.hypot(x + offset, 1 + Math.sin(x))))`.
Only independent transforms with numeric captures qualify. The owner
snapshots inputs, waits for workers, charges the script budget and reduces
results in array order. Indexed reads from captured arrays, custom
callbacks and engine calls stay serial. The experimental window is 1,024
to 8,192 entries for Math.min, Math.max and Math.hypot reductions.

The same policy covers indexed loops in closed numeric functions, for example

```js
function nearest(xs, ys, distances, z) {
    let best = 10000;
    for (let i = 0; i < xs.length; ++i) {
        distances[i] = Math.hypot(xs[i] - z, ys[i]);
        best = Math.min(best, distances[i]);
    }
    return best;
}
```

Use non-shared Float32Array, Float64Array or Int32Array inputs. The loop
must start at zero and advance by one. Array accesses must use the loop
index directly. Each iteration can compute local values, write its own
output row and optionally contribute to a final sum, minimum or maximum.
The owner combines results in index order. Overlapping writable views,
custom lengths and failed bounds checks retain ordinary script semantics.
Workers never access live scene entities. Loop timings cover the loop and ordered fold,
excluding function-level view staging and commit.

For a dense array of ordinary Entity handles, a fixed update can also use

```js
const nearest = Math.min(...targets.map(e =>
    Math.hypot(e.transform.position.x - x, e.transform.position.z - z)));
```

The owner resolves each handle once per expression and snapshots x, y and z
before scoring. No packed input or opt-in is required. This uses the same
numeric map reductions and supports up to 8,192 entries. Only unconditional
position component reads with pure arithmetic qualify. The normal expression
handles custom getters, stale handles, network clients and dependent code.
A new expression reads the world again. Only the arithmetic can run on
workers. Ordered reduction and snapshot time count towards the decision.
For comparison, set `JUDAS_DISABLE_POSITION_BATCH=1` to exercise the original
getters. With batching enabled, `JUDAS_PARALLEL_MAP=0` measures serial scoring.
The snapshot trace is included in loop time. Do not add those times together.

Fixed updates can also broadcast one velocity to 2–256 Character handles.
With local variables, write `for (const motor of motors) motor.velocity = intent;`.
The owner validates the dense array, standard setters and plain numeric x/y/z
fields before applying writes in order. Custom accessors, invalid handles and
dependent computations use the ordinary loop so earlier writes remain visible
if a later iteration throws. This saves binding calls without moving world
writes onto workers. Set `JUDAS_DISABLE_VELOCITY_BATCH=1` for the original loop.

Each generated transform learns separately per thread and size band
(starting at 1,024, 2,048, 4,096 and 8,192). Five ordinary serial calls
establish a median. At 45 microseconds or above, up to five subsequent
calls try workers. A median saving of at least 15% including copying,
waiting and reduction selects parallel execution for the next 240 calls.
The policy then samples again, sooner if a preferred worker path stalls
or loses workers. A queued or saturated pool leaves the work on the owner.
Timing never adds an extra invocation of the transform.

The [worker prototype](native-worker-kernel.md) tests the underlying
scheduling model separately. To test gameplay, export a disposable copy
of Browser Player Lab with a numeric speed limiter and compare it through
the Vulkan launcher. Use a new evidence directory.

```sh
python3 tools/workspace_storage.py run -- python3 -B projects/native_delivery/Tests/prove_parallel_map.py "$b" "$launcher" .cache/map-proof
python3 tools/workspace_storage.py run -- python3 -B projects/native_delivery/Tests/prove_parallel_map.py "$b" "$launcher" .cache/loop-proof --loops
python3 tools/workspace_storage.py run -- python3 -B projects/native_delivery/Tests/prove_parallel_map.py "$b" "$launcher" .cache/position-proof --spatial
python3 tools/workspace_storage.py run -- python3 -B projects/native_delivery/Tests/prove_parallel_map.py "$b" "$launcher" .cache/velocity-proof --velocity
```

## Play in the editor

Open the project with the prepared `judas_editor`. Save script edits to disk
and press **Play** or **F5**. Play uses the scene currently open in the editor,
including unsaved scene edits. It compiles the saved, registered scripts and
shows progress while the editor continues to render. **Cancel** leaves the
document in Edit mode. Script-free projects can start without a compiler job.

The status bar reports the number of modules compiled and reused and the
time spent preparing code. Scene loading and the first rendered frame are
separate. The first Play on a large project can take several seconds. The
Inspector reads script metadata when you expand **Script settings**. This
inspection and **Check project sources** can also populate the cache.

A parse or import error stops Play. Open **Scripting** to see the source
location. If a script changes while the compiler works, press Play again.
The editor checks the saved bytes before loading any module. A failed build
never starts an older version or falls back to QuickJS.

Each session holds its code until the last played world has shut down.
A scene transition reuses the code with fresh instances. **Stop** unloads the
project modules and returns to the authored document. During Play use
**Reload scripts** to compile saved changes and optionally keep the live
JSON state. See [debugging and reload](../SCRIPT_DEBUGGING.md) for breakpoints,
stepping, exceptions, console and state limitations. Source positions and
lexical slot maps are generated for Play only. The fixed export emitter
keeps error locations without interactive hooks.

### Incremental compilation

The editor uses the same emitter and module linker as Linux Export. Play
compiles individual shared objects with optimization disabled to reduce
iteration time. Export still builds the optimized standalone game unit.
**Run project** launches the sibling player with the saved project.
The native desktop player, dedicated server, metadata queries and project
checker share the Play cache. Starting a source game waits for compilation
before the first world starts. Loading a save or changing scenes keeps the
same code and constructs new instances. Export validates the source registry,
then compiles the staged package separately for the standalone player.

- An exact match of the saved registry and compiler inputs skips parsing,
  C++ compilation and linking, including after reopening the editor.
- A changed registry goes through the whole import and export check. Generated
  C++ includes the asset identity, path, source, resolved exports and imports.
  A change to a re-export can rebuild a dependent with unchanged source.
- Cache keys include generated bytes, build flags, compiler and parser identity,
  header and generator signatures. Rebuild the editor after changing these
  engine sources. Damaged entries are recompiled. A second editor can retry
  once the first compiler releases its lock.
- The private, owner-only `.cache/editor-play` in the authoring checkout
  contains generated modules with the original script text. Keep it local.
  The 256 MiB cache budget allows additional modules to run from temporary
  staging when full. The editor removes its own staging on completion or
  cancellation. It never purges earlier modules automatically.

Scripts in the same runtime can share ordinary properties on `globalThis`.
For example, a cleanup callback can increment a counter that another
instance reads on its next fixed update. Treat this as transient state.
Use the documented save hooks for values that must survive a new world.
Use imports from `judas` for engine services. The native player keeps the
private dispatcher outside the script global object.

## Build a game

Use **Export desktop game**. Choose the saved version or save edits first.
The editor runs its sibling `judas_export` to compile the full project.
The corresponding command line for a new output directory is

```sh
python3 tools/workspace_storage.py run -- "$b/judas_export" \
  projects/browser_player_lab/Browser_Player_Lab.judasproj "$destination"
```

The optional `--native` spelling still works. The exporter rejects
`--mixed` and caller-supplied players. A failed compile stops the export. Read the source
path, line, column and diagnostic and fix the script or report the missing
language feature. The previous package stays in place. Once exported, rebuild
after changing scripts. The player checks the packaged asset IDs, paths and
source bytes against its compiled registry.

## What runs

The TypeScript parser builds the syntax tree on the authoring machine. The
generator emits C++ functions, expressions, control flow, lexical environments
and a closed module table. A serialized build step compiles the game unit and
links a separate player against the engine, the compiled JudasJS library and
the same C++ service implementations as the ordinary player. The generated
player contains neither an evaluator nor the QuickJS archive. It does keep
dynamic values, method lookup, closures and managed object lifetimes.

Linux Export automatically specialises closed numeric functions, including
counted loops over numbers and Int32Array, Float32Array or Float64Array
views. The compiler can keep a local object’s numeric fields in C++ variables
when no other code can observe the object. It can also combine small
module-level arithmetic helpers, such as a subtraction followed by a vector
length calculation. These checks also run on entry to eligible helpers
so imports and function references can use them. Repeated reads of the
same ordinary data field can share one lookup. Constructor calls reuse
the caller's argument list unless they need to prepend bound arguments.
They read the current prototype for each call. Assignments such as
`this.x = x` keep inherited setters and read-only checks.
A spread into a temporary record requires plain data, including any fields
the expression overwrites.
A returned object still has its own identity and writable fields. An immediate numeric array mapping spread into `Math.min`, `Math.max` or
`Math.hypot` can reuse stable inputs without allocating a callback or a result
array. These optimisations require no annotations or [migration bridge](native-export.md).

A local arrow assigned to a `const` can retain just the constants it uses
from the enclosing scope. An object reference still points to the same
object, so changes to its fields remain visible. Mutable bindings, forward
references and recursive functions continue to use their shared scope.

The compiler retains the general C++ implementation. For example, a custom
getter, a changed Math method, a proxy or overlapping writable views can
select that implementation. The guards check the actual function and data
at the time of use. Optimised calls and loop iterations still count against
the execution budget. The numeric path stages the bytes of each writable view
(up to 64 KiB) until the calculation completes. An unexpected index or an
exhausted instruction budget discards the staged result and runs the general
code once with the original inputs. This preserves the order of writes and
errors. Source-host Play uses the general implementation for stepping.

Engine operations that accept numeric or text conversions use the object's
`Symbol.toPrimitive`, `valueOf` and `toString` methods in the same order
as other script expressions. An API that explicitly requires a primitive
type still validates it before conversion.

The project registry is the unit of compilation. A script outside the starting
scene still needs to compile. Only imported or attached modules initialize at
runtime. The build helper locks generation through the staging copy so that two
exports cannot replace each other's game unit. Separate simultaneous exports
still need different destinations.

## Scope and limits

Use classes, ordinary and async helper functions, ES module imports and exports,
mutable module state, objects, arrays, maps, sets, typed array views, common
string and number operations, and the engine API. The normal script system
drives lifecycle, scene, UI, save and physics callbacks. The compiler does not
guarantee all ECMAScript semantics. The compiler handles function-scoped
`var`, block-scoped `let` and `const`, `switch` with fallthrough, labelled
branches, `do...while`, `for...in`, `for...of`, and nested array and object
patterns with defaults and rest bindings. It links registered modules before
running initializers in dependency order. Named and star re-exports keep live
bindings, including across cycles. Reading a lexical binding before its
initializer runs raises a `ReferenceError`. A default expression captures its
value when evaluated. On first use, a named import from another project
module retains the export getter in the importing module's frame. Each
subsequent read sees the current value. An edit that only reorders the
exporter's private variables leaves compiled importers reusable. Scene
reload creates fresh bindings.

`Proxy` and `Proxy.revocable` support property, enumeration, prototype,
extensibility, function and constructor traps. Proxy targets and handlers
belong to the running context. Keep them in temporary fields. Use plain data
in persisted `state`. The inspector never invokes a proxy to enumerate it.
Array methods that construct derived results consult `Symbol.species`.
The comparison cases include proxy forwarding, incompatible traps on frozen
targets, revocation and custom result constructors. `Array.from` and
`Array.of` also work with a subclass or an explicitly supplied constructor.
For iterable input, `Array.from` constructs the result without a length
argument. For array-like input it passes the source length. In both cases
it defines the output properties in order, then sets the final length.

When `Reflect.set(target, "length", value, receiver)` writes through a
different object, a read-only length on the target, its prototype or the
receiving array can reject the write before conversion. A conversion can
itself freeze or resize the array. The final definition checks the new
length and flags.

One proxy case has different completion results. If a `defineProperty`
trap forwards a value-only descriptor to a writable array length, the
former QuickJS version can throw `TypeError` **after** changing the array.
Native returns true for this successful write, following the
[ECMAScript proxy definition rules](https://tc39.es/ecma262/multipage/ordinary-and-exotic-objects-behaviours.html#sec-proxy-object-internal-methods-and-internal-slots-defineownproperty-p-desc).
An omitted `writable` flag preserves the existing setting. Explicitly
reporting a locked length while leaving it writable still fails. Avoid
depending on a thrown error for rollback. See `forwardedArrayLength`
in `tests/compiled_language/reference_order.js`.

Native `Object.prototype.propertyIsEnumerable` converts the key before
validating the receiver, as [ECMAScript specifies](https://tc39.es/ecma262/multipage/fundamental-objects.html#sec-object.prototype.propertyisenumerable).
The former QuickJS rejects a nullish receiver before calling key
conversion. The `enumerableKeyBeforeReceiver` case checks both results.

Functions can capture `arguments` and `new.target` through arrows. Function
constructors, bound calls, class expressions, computed fields, static blocks
and derived initialization share the same call machinery. In a derived
constructor, a replacement object from `super()` receives the derived fields.
A script that reads `this` before calling `super()` gets a reference error.
Class and object methods resolve `super.x` against the current prototype of
the object that defined the method. Inherited reads, writes and calls pass
the actual receiver to getters, setters and proxy traps. Arrows within the
method keep the same receiver and home object.

Native `bind` captures the target's internal prototype before reading its
`length` and `name`, as required by
[ECMAScript](https://tc39.es/ecma262/multipage/fundamental-objects.html#sec-function.prototype.bind).
A proxy's `getPrototypeOf` trap therefore runs first and can stop the
operation. The former QuickJS instead uses the ordinary Function
prototype; `boundTargetPrototype` pins both results. This does not change
whether the function accepts `new` or give the bound function its own
`prototype` property. A generator's own `prototype` property still controls
new iterators; existing iterators retain the previous object.

Private instance and static fields, methods and accessor pairs belong to
the declaring class. A subclass with an identically spelled private name
gets a separate slot. Test the receiver with `#field in object` inside
the class. An inherited prototype or a proxy around a branded instance
does not grant access to that instance’s private members. Keep private
references out of persisted state. Like other temporary fields, they must
be reconstructed when restoring a saved game.

For a data property with a computed key, the bundled player evaluates
the key expression, evaluates the value and then converts the key to a
property name. The native path preserves that order, including when a
generator suspends in the middle of the definition.

For project functions, methods and classes, `Function.prototype.toString`
reads the original code from the module bytes embedded for package
verification. Authored classes and methods exported by `judas` expose their
wrapper source in the same way. This allows the [API discovery example](examples/surface.js)
to identify classes without constructing every exported function.
Bound functions and intrinsic built-ins use the native-code form.
`fileName`, `lineNumber` and `columnNumber` describe authored functions.
File paths and locations can differ between players, especially for implicit
constructors and generated helpers. Use them for diagnostics only.

Sparse arrays preserve missing slots through indexing, deletion and array
operations. For example, a callback passed to `map` skips those slots, while
spreading the array produces explicit `undefined` values. Like the bundled
runtime, `with`, `toSorted`, `toReversed` and `toSpliced` check whether a
property exists before reading it. A proxy can observe these checks.
Sorting is stable. The default order uses UTF-16 string keys, converting
each compared entry once. Supply a numeric comparator to order numbers.
Comparator call order can differ between runtimes. Avoid side effects in
the comparator. During writeback, `sort` skips defined entries that stayed
at their original positions.

Map and Set iterators and `forEach` track changes made while walking the
collection. Larger collections index key positions separately from their
insertion order. Deleting a key and inserting it again moves it to the end.
An active iterator keeps its place when deleted entries are compacted.
Once the iterator is exhausted, later insertions do not restart it.
The collection constructors respect inherited initializers. Maps support
`getOrInsert` and `getOrInsertComputed`. Set operations such as `union` and
`intersection` accept set-like operands with `size`, `has` and `keys`.
For grouping, the compiled player follows the former QuickJS behavior.
If the callback passed to `Map.groupBy` or `Object.groupBy` throws, neither
calls the underlying iterator's `return`. This differs from ECMAScript.
Keep required cleanup in the caller's `finally` block.

Use `WeakMap`, `WeakSet` and `WeakRef` with objects and unregistered symbols.
A weak map cannot keep its own key alive through a reference in the stored
value. As in ordinary JavaScript, collection timing is unspecified. Do not
make a simulation or save depend on when a weak reference expires.

`new FinalizationRegistry(cleanup)` tracks a target with
`register(target, holding, token)`. The optional token lets
`unregister(token)` cancel all matching registrations. The registry
keeps the holding alive. A holding that points back to the target can
therefore prevent collection. Keep the registry itself reachable while
it is needed. The collector only queues cleanup for a live registry.
It never calls script code while tracing objects. Queued callbacks run
at a job checkpoint with the holding as their sole argument.

Cleanup timing and order are unspecified. A world may end before a callback
runs. Use explicit disposal for gameplay state and resources that must be
released at a particular time.

Custom synchronous iterables can provide `[Symbol.iterator]()`. A loop
that exits early or a pattern that takes only part of a sequence calls the
iterator's `return` method if present. Symbol keys retain their identity
through reflection, object spread and rest. JSON serialization skips them.

Compiled `for...of` loops over ordinary arrays with the built-in iterator
read the live array directly. Appends, truncation, inherited entries and
getters remain visible. An early exit still supplies an advanced iterator
to a custom `return` method, even if the loop body installed it. Custom
iterators and overridden `next` methods use the general iterator protocol.

Iterator helpers work on array, typed array, string, map and set iterators,
generators and `Iterator.from` wrappers. Chain lazy `map`, `flatMap`, `filter`,
`drop`, `take`, `chunks` and `windows`. Consume the results with a loop, a
predicate, `reduce`, `join` or `toArray`. `Iterator.zip` and `Iterator.zipKeyed`
accept shortest, longest and strict modes. A failed zip rejects further
`next` and `return` calls in the bundled player and the compiled player.

These algorithms are written in [JudasJS](../../src/scripting/compiled/StandardLibrary.js)
and compiled to C++ with the gameplay emitter at engine build time.
Exported games require no JavaScript evaluator for this library.

Declare a synchronous resource with `using item = open()`. Its
`[Symbol.dispose]()` method runs on leaving the block, including on an
early return or exception. A `for (using item of items)` loop disposes
each item before advancing. Put a block around a resource declared in a
`switch` case. Use `DisposableStack` for a dynamic set of resources or to
transfer ownership with `move()`. Cleanup is in reverse order. A failure
during cleanup is combined with a pending failure in a `SuppressedError`.
Inside an async helper, `await using item = open()` waits for
`item[Symbol.asyncDispose]()` at scope exit. It also accepts a synchronous
`Symbol.dispose` method. The callback that starts the helper remains synchronous.

Errors support subclassing, an optional cause, `AggregateError`,
`SuppressedError` and `DOMException`. `Error.isError` distinguishes an actual
error from an object which inherited its prototype. Native stack information
comes from locations emitted by the compiler. The exact text, column and
number of frames can differ from the interpreter.

Use property descriptors, prototypes, object integrity checks and ordinary
`Reflect` operations for data objects and accessors. To match the bundled
QuickJS player, `Object.defineProperties` applies descriptors in order. A
malformed later descriptor leaves earlier definitions in place. This differs
from ECMAScript's all-descriptors-first validation rule.

A spread into a fresh object copies ordinary data fields directly. The
new fields are writable, configurable and enumerable even when the source
is frozen. Nested objects keep their identity. Spread, object rest and
`Object.assign` use the bundled player's snapshot of enumerable keys for
ordinary sources. For proxies they skip excluded keys before checking each
descriptor and reading its value. `Object.values` and `Object.entries`
check each key's current visibility when a getter can change later fields.

A computed property key is converted once before the right-hand side of an
assignment. Objects can supply `Symbol.toPrimitive`, `valueOf` or `toString`.
The native runtime also handles boxed numbers, strings and booleans, custom
`instanceof` checks and `Symbol.isConcatSpreadable`.

Strings use UTF-16 indexing and code point iteration. A slice or an escape can
produce a lone surrogate. JSON quotes it without silently replacing the unit.
Use tagged templates, `String.raw`, Unicode normalization, code point conversion
and the URI helpers as in the regular player. Template objects are frozen and
keep their identity at a particular site for the lifetime of the script world.

`JSON.parse` supplies a reviver with the original spelling of an unchanged
primitive in `context.source`. This lets a reviver recover a large integer
with `BigInt(context.source)`. Avoid duplicate property names. The last
value wins, but the bundled player associates the first source record for
objects with up to eight members and the last for larger objects. A value
that differs from the selected record has no source text.

`JSON.stringify` supports `toJSON`, replacer functions, lists of properties
and indentation. Use `JSON.rawJSON` to insert a validated JSON primitive
without losing its spelling. `JSON.isRawJSON` distinguishes a fragment from
a record that happens to have a `rawJSON` property. Keep fragments and
proxies out of save and session state. Store the digits of a large ID as
a string there and recreate its numeric representation after loading.

Use `Date` with millisecond timestamps or ISO input. Date-only ISO strings
use UTC. An ISO time without a zone uses the player's local timezone.
For compatibility the parser also accepts the player's calendar strings,
English month names, numeric month/day/year, AM/PM and common zone
abbreviations. In legacy numeric dates, two-digit years 00–49 select
2000–2049 and 50–99 select 1950–1999. Parsing stops at the first NUL
or 127 UTF-16 code units. Store a timestamp or an ISO string with an
explicit zone to avoid ambiguous local dates.

As in the legacy player, calendar field setters can return `NaN` after
a nonfinite argument without replacing the receiver's time. Check the
return value. Use simulation time for deterministic gameplay.

Use `DataView` to read and write unaligned integers and floating-point
values in either byte order. Views share their `ArrayBuffer` with typed
arrays. Slicing a buffer creates an independent copy. `Float16Array`,
`getFloat16`, `setFloat16` and `Math.f16round` round directly from Number
to binary16, including ties, signed zero and subnormal values.

Typed array constructors copy other typed views directly. Equal formats
preserve the backing bytes, including floating-point payloads. Both the
constructor and `TypedArray.from` consume an iterable once before writing
the output. With array-like inputs each read is followed by its conversion
and write, so later getters can observe earlier effects. `set` checks the
length before reading any entries. Borrowed Array methods observe the
public length, while typed built-ins use the live view bounds. A mapper
that shrinks or detaches the result of `TypedArray.from` or `map` can
prevent an element from being stored without suppressing a Number or
BigInt conversion error.

For an in-range typed element the bundled runtime distinguishes property
definitions from assignment. `Reflect.defineProperty` returns false if
converting the element fails. An exception from reading the descriptor
itself still propagates. `Object.defineProperty` propagates conversion
errors and rejects a view invalidated by that conversion. An immutable
view still converts a supplied value, even though its bytes cannot change.

For overlapping views of the same format, `set` and `copyWithin` preserve
the original range. The bundled player and native path convert *different*
formats in increasing index order. An earlier write can then change a
later read on a shared allocation. Use an independent copy when converting
between overlapping formats. A custom `slice` species returning an
overlapping view can also observe earlier writes.

Pass `{maxByteLength: n}` to `ArrayBuffer` to allow `resize`. A view with
no explicit length tracks the remaining buffer. A fixed view keeps its
original range and can become valid again after growth. Transferring
detaches all previous views. Use `transferToFixedLength` to prevent future
growth. `sliceToImmutable` and `transferToImmutable` create read-only data.
As in the bundled player, an indexed assignment to an immutable view has no
effect. Its mutating methods throw. The world motion service rejects an
immutable output buffer before writing any row. Typed array subclasses may
select their slice, subarray, map and filter result constructors with
`Symbol.species`. The compiled limits are 8 MiB per buffer and 1,048,576
elements per typed view.

A `SharedArrayBuffer` has fixed storage in Judas. Setting `maxByteLength`
above its initial length raises a `TypeError`, just as it does in the
legacy QuickJS host without a worker allocator. Use a resizable
`ArrayBuffer` for tracking views that need to grow. `Atomics` operations
accept integer typed arrays and perform input conversions before committing
a change. Each world has a single synchronous script agent. Buffers stay
in that world. There are no workers or inter-thread transfers, `notify` has
no waiters to wake and `wait` raises a `TypeError` on the game thread.
The same size limits apply to shared and ordinary buffers. The packed
[motion and pose bindings](entities.md#motion-rows) require ordinary buffers
and reject views of shared storage before changing any rows.

For hex and Base64 payloads, use `Uint8Array.fromHex`, `fromBase64`,
`toHex` and `toBase64`. The in-place `setFromHex` and `setFromBase64`
return the number of characters read and bytes written. The Base64
operations support the URL alphabet and strict or partial final groups.
The older `atob` and `btoa` helpers convert byte strings. Encode Unicode
text into bytes separately.

The number library includes `parseInt`, `parseFloat`, numeric constants,
common radix and precision formatting and the standard Math functions.
Integer text with many digits is rounded once when converted to a Number.
Use `BigInt` to preserve the exact integer. `parseInt(text, base)` accepts
a digit prefix in bases 2 through 36. `Number(text)` requires a complete
number, including for `0x`, `0o` and `0b` inputs. For other bases,
`x.toString(base)` chooses digits that round back to the same Number.
The conversion checks cover halfway cases, subnormal values and overflow.

Use `Math.sumPrecise(iterable)` to accumulate finite numbers exactly
before rounding the total. It rejects non-numeric elements and closes
the iterator on that error. Decimal text at binary exponent boundaries
follows the bundled player's precision selection.
Use a project-owned seeded sequence where a replay needs the same random
values. `Math.random()` only promises a value in the range [0, 1).

`BigInt` arithmetic, comparisons, signed shifts, width conversions and
bitwise operations preserve integer precision. Magnitudes are limited to
4,096 bits. A larger literal stops export at the source location. A computed
result beyond that limit stops script execution. Mixing integer and Number
arithmetic requires an explicit conversion.

Synchronous generators support `yield`, `yield*`, incoming values, exceptions
and early returns. A suspended generator can live on a temporary instance
field across ticks. Keep serializable progress separately in `this.state`.
The pinned build-host TypeScript emitter supplies suspension labels for
generator bodies. Judas compiles the labelled blocks to C++ with native
helper calls. There is no runtime TypeScript or tslib dependency.
Generator methods can call `super`, use private members and define inner
classes or objects with their own methods. The comparison cases cover
computed names, inherited accessors, private brands, cancellation and
nested suspension. Debug positions in lowered bodies are approximate.

Regular expressions support literals, runtime construction, `exec`, `test`,
`matchAll`, replacement callbacks and named captures with index pairs.
Use `RegExp.escape(text)` to match a string literally. String operations
respect an object pattern's `Symbol.match`, `Symbol.matchAll`, `Symbol.search`,
`Symbol.split` and `Symbol.replace` methods. As in the former QuickJS,
primitive separators bypass these hooks. Boxed strings can override them.
Literal searches and splits use UTF-16 code units, including individual
surrogates. Locale case conversions use the default Unicode mapping and
ignore locale arguments. The built-in regular expression methods observe
custom `exec` and species constructors. Use `compile` carefully, since it
replaces the pattern and resets the cursor of the existing object.

The `d g i m s u v y` flags are available. Unicode modes `u` and `v` are
mutually exclusive. Without either flag, matching advances by UTF-16
unit. Match iterators have independent cursors. In `v` mode a set can
include words (`\q{...}`), intersections and subtraction. The native
matcher tries longer matching words first and can backtrack to a shorter
one. It supports forward and unmatched references, scoped `i m s` flags,
repeated capture groups and variable-length lookbehind with captures.
A capture name can be reused in disjoint alternatives. Unicode property
classes and simple case pairs use pinned ICU data with a [Unicode 17
supplement](../../third_party/text/PROVENANCE.md) for regular expressions.

A pattern is limited to 2,048 UTF-16 units, 63 nested groups and 64 levels
of Unicode sets. The compiler checks literals at the source location.
Invalid patterns passed to `new RegExp` raise `SyntaxError`. Expanded sets,
backtracking and matching work have separate limits. Backtracking has a
1 MiB budget for saved alternatives and capture changes. A matcher has
4,194,304 work units plus eight per input unit. Exceeding a resource
limit stops the script operation. Avoid ambiguous nested repetitions
on long player-supplied text.

### Promises and async helpers

For initialization that must finish before the next callback, see
[`queueAsyncTask` and the startup example](lifecycle.md#dispatching-async-work-during-startup).
The lifecycle callback itself stays synchronous.

A helper can use `async` and `await` in a function, method or arrow.
The compiler emits a resumable C++ frame. Code runs immediately up to the
first suspension. A fulfilled value resumes through the microtask queue.
Rejection enters the helper's catch or finally block. An uncaught throw,
including in a default argument, rejects the returned promise.

```js
import {console} from 'judas';

async function total(values) {
    const numbers = await Array.fromAsync(values);
    return numbers.reduce((a, b) => a + b, 0);
}

export default class {
    start() {
        total([Promise.resolve(2), 3]).then(
            score => console.log('Score ' + score),
            error => console.log(String(error))
        );
    }
}
```

Use a synchronous entry method such as `start` or `fixedUpdate`.
Returning a promise from a lifecycle or event callback faults the slot.
See [microtask timing and limits](lifecycle.md#microtasks-within-a-callback).
`Array.fromAsync` accepts array-like inputs and both iterator protocols.
Native execution leaves an exhausted iterator alone. A failed mapping or
property write still closes it. The migration VM also calls `return()` on
normal exhaustion, so avoid relying on that call for cleanup.
An empty `await using` declaration can share the suspension of an async
disposer in native code. The migration VM waits separately for each empty
declaration. This can change when a cleanup callback runs relative to
queued work. The standalone and exported comparisons check both exact
sequences in `tests/compiled_language/migration_expectations.json`.
`AsyncDisposableStack` runs cleanup in reverse order. Call
`await stack.disposeAsync()` from an async helper.

An `async function*` produces a stream of promises for iterator results.
Its `next()`, `throw()` and `return()` requests run in order. A helper can
consume either iterator protocol with `for await...of`. Leaving early
waits for the iterator's `return()`, including a generator's `finally`.
When reading just one item manually, declare `await using stream = scores(ticket)`
inside an async helper. Leaving the scope calls the generator's `return()`
and waits for cleanup, including any awaited work in `finally`. An error
during cleanup rejects the disposal promise.

For example, a producer can yield a value that a later fixed update supplies.

```js
async function* scores(ticket) {
    yield await ticket;
}

async function showFirst(ticket) {
    for await (const value of scores(ticket)) {
        console.log('First score ' + value);
        break;
    }
}
```

Keep the stream in a temporary field. Saving a suspended activation is
unsupported. Top-level await and dynamic code evaluation remain unsupported.
Regular expressions, numeric conversions and built-in methods
have limited coverage. A dynamically selected method or
value type can still fail at runtime or give a different result. Keep a
reference replay for your game.

This profile is for desktop Linux. Browser and Android builds and untrusted
runtime source mods remain separate work. The native player requires an
exact packaged script registry. A successful compilation count measures
source coverage. It says nothing about gameplay branches, frame budgets or
human acceptance.

## Reproduce the checks

On a Linux desktop, choose a fresh evidence directory. This exercise uses
a disposable copy of Browser Player Lab and the real toolbar controls. It
checks repeated Play and Stop, an imported script edit, compile and link
failures, cancellation, recovery and a new process. Use `--backend opengl`
to repeat with OpenGL in another directory.

```sh
python3 tools/workspace_storage.py run -- python3 projects/native_delivery/Tests/prove_editor_play.py \
  "$b/judas_editor" "$evidence" --backend vulkan
```

The [live Inspector](../EDITOR_GUIDE.md#tune-a-running-script) check stages
two copies of the same scripted figure with a held prop and a Game HUD.
It uses the real toolbar, Inspector inputs, temporary lock and copy controls.
The test reads the simulated prop and solved palm, checks both HUDs and the
running instance tokens, then checks Stop, Undo, Redo and another Play.
It verifies that the on-disk script and scene stay byte-identical.

```sh
python3 tools/workspace_storage.py run -- python3 -B projects/native_delivery/Tests/prove_live_fields.py \
  --editor "$b/judas_editor" --evidence "$evidence/live-fields" --backend vulkan
```

Use a fresh evidence directory for each run. Add `--installed` to test a
relocated SDK without pointing the editor back at the checkout. With
`--stage-only` the command just creates the project and prints its path.
Open it and click **Play & tune**, then **Carrier A** in the Inspector.
Enter 999 for **Ammo** and press **Enter**. Watch the HUD and field return
to 30. Set **Held height** to 1.25 and **Off hand Y** to -0.18. The teal
grip and hand move while Carrier B stays independent. Click inside **Game**
to play Grip Match. Use W/S to line up the teal grip with the gold marks.
Press Space to score. Match all five heights before running out of ammo.
R resets the round. **Shift+F1** returns to [live tuning](../EDITOR_GUIDE.md#tune-a-running-script).

With all native desktop tools built, inspect the Ninja link inputs, shared
engine archive, executable identities, symbols and dynamic dependencies.
For the launcher check, point `launcher` at a shell script which starts
`./Impact/judas` from its own directory on Vulkan. Use disposable `scratch`
outside the project and build tree. The check compares direct launch with
Run Project and exercises the dedicated server and saved editor export.
It then breaks a source module, verifies the diagnostics, and runs the
previously exported game through save, fresh-process load and scene reset.

```sh
python3 projects/native_delivery/Tests/audit_desktop.py "$b" > "$evidence/desktop-links.json"
python3 tools/workspace_storage.py run -- python3 projects/native_delivery/Tests/prove_native_desktop.py \
  "$b" "$launcher" "$scratch" "$evidence/desktop"
```

For the full registered regression suite, start from the source desktop build
above with CMake 3.21 or newer. Use a fresh evidence directory and a working
OpenGL display. The Linux native test SDK workflow runs this check separately
under Xvfb with Mesa software rendering.

```sh
python3 tools/workspace_storage.py run -- cmake -S . -B "$b" -G Ninja \
  -DCMAKE_BUILD_TYPE=Release -DJUDAS_BUILD_CHANNEL=Experimental \
  -DJUDAS_ENABLE_VALIDATION=ON -DJUDAS_INCLUDE_KNOWN_FAILURES=OFF \
  -DJUDAS_VULKAN=ON -DJUDAS_EXPERIMENTAL_CHALLENGER=ON
python3 tools/workspace_storage.py run -- python3 -u projects/native_delivery/Tests/qualify_native_suite.py \
  "$b" .cache/native-suite --jobs 2 --batch-size 4 --temporary-binaries
```

The runner groups cases by executable and keeps cold-process variants
together. CTest uses the ordinary manifest, including release-only cases.
Native scripting tests share a resource lock because their source compiler
uses one exclusive Play cache. The manual detached-viewport case remains
separate. The runner checks the actual link commands, engine archive,
symbols, dynamic dependencies, JUnit results and per-test build receipts.
A skip, missing case or changed executable fails qualification.

`--temporary-binaries` removes each batch's newly created test executables
after checking their hashes and file identities. It preserves pre-existing
executables, objects, logs and evidence. Omit it to keep all executables if
they fit the [workspace limits](../WORKSPACE_STORAGE.md). The evidence
directory contains `links.json`, `results.json` and the batch JUnit files.
Keep the referenced `.cache/prealpha/validation` receipts with the report.

Exercise breakpoints, Step into, Step over, Step out, a rejected edit,
a successful incremental rebuild and Stop in a disposable copy of Browser
Player Lab. Use a fresh evidence directory per invocation. On Linux,
`--desktop /path/to/judas-editor.desktop` uses the installed shortcut
when it points to this editor. Repeat with `--backend opengl`.

```sh
python3 tools/workspace_storage.py run -- python3 -B projects/native_delivery/Tests/prove_editor_debug.py \
  "$b/judas_editor" "$evidence/debug-vulkan" --backend vulkan
```

For a fast check of generated C++ and source diagnostics, run
`python3 tools/workspace_storage.py run -- node tests/CompiledLanguageTests.mjs`.
Configure with `-DJUDAS_ENABLE_VALIDATION=ON` for the headless checker.
It compares independent functions in `tests/compiled_language` against
the recorded pre-retirement JSON values in `observations.json`. The
six intentional divergences have separate native and historical answers
in `migration_expectations.json`. The fixture runner and the example
players use Europe/London, the time zone of the original recorded run. The
standalone checker also compares the complete date module against separately
recorded UTC and America/New_York results. These settings are confined to
the test processes. The checker also exercises live and discarded object
graphs under allocation pressure. Use the exported player below to test
modules with imports.

```sh
python3 tools/workspace_storage.py run -- cmake --build "$b" --target judas_compiled_check -j2
python3 tools/workspace_storage.py run -- "$b/judas_compiled_check"
python3 tools/workspace_storage.py run -- python3 scripts/compiled_standard_library.py \
  "$b/judas_compiled_check" --require-synchronous --report "$b/standard-library.json"
```

For repeated language edits, keep the native editor build unchanged and
configure a separate, headless comparison directory once. Set
`desktop_build` to an existing Linux Judas build with its pinned ICU
installed. The checker reuses that installation read-only and needs no
graphics dependencies or external script interpreter at run time.

```sh
loop=.cache/judas-language-loop
python3 tools/workspace_storage.py run -- cmake -S . -B "$loop" -G Ninja \
  -DCMAKE_BUILD_TYPE=Release -DJUDAS_COMPILED_CHECK_ONLY=ON \
  -DJUDAS_COMPILED_CHECK_ICU_PREFIX="$desktop_build/unicode/icu"

# Repeat after editing the compiler, runtime or fixtures.
python3 tools/workspace_storage.py run -- cmake --build "$loop" --target judas_compiled_check -j2
python3 tools/workspace_storage.py run -- "$loop/judas_compiled_check"
```

For a single reproducer exporting `run()`, use
`node scripts/compiled_differential.mjs "$loop/judas_compiled_check" --replay repro.js`
under the same storage guard. This avoids regenerating the full fixture set.
Reserve editor and bundled-player runs for integration and the final
checkpoint; this loop cannot validate their behaviour or links.

The differential harness drains queued work before each example's result
is serialized. The exported player also checks constructor jobs, a promise
settled on a later tick and clean scene reload. It runs an async generator
across a fixed tick and checks the order of early close and async disposal
after reload. Use
`--module jobs --module async --module async_iteration --module async_generators --module finalization`
with `prove_language.py` for the focused subset. Run `prove_job_faults.py`
with the same four positional arguments to check a throwing job, a recursive
queue and an invalid callback return. The harness expects one named fault
on each affected frame and checks a healthy slot across three reloads.

The report compares names, value kinds, property flags and declared parameter
counts for shared built-ins. It lists missing entries separately, including
features outside the engine's synchronous script contract. CI uses
`--require-synchronous` to fail if a compiled entry goes missing. The only
deferred entry is `eval`. The report always lists actual gaps. An inherited
method can appear on several types. Counts describe this reflection check
only. They do not measure behavioral coverage.

### Runtime rules and `eval`

Keep full `eval` deferred. It would let a debugger evaluate an arbitrary
watch expression against a paused callback, or let a game run code written
after export. Neither use appeared in the scripts examined here.
An author can already choose an objective, dialogue condition or action by
name at runtime. Put the names in data and keep the
permitted operations in ordinary JudasJS. For example, a door can select a rule
from a level property.

```js
const objectives = new Map([
  ['both', flags => flags.has('north') && flags.has('south')],
  ['either', flags => flags.has('north') || flags.has('south')]
]);

export function eligible(rule, flags) {
  const test = objectives.get(rule);
  return test ? test(flags) : false;
}
```

Unknown keys, including `constructor`, return false. Use the
[Live Inspector](../EDITOR_GUIDE.md#tune-a-running-script) to tune exposed
values during Play. For new behaviours, use static imports or the
[trusted Linux scripting workflow](../MODDING.md#native-linux-standalone-games).

**What the 2.3 investigation found.** A syntax scan of 70 bundled scripts,
four documentation examples, 22 Threshold scripts and six Carnage scripts
found no explicit call to the global evaluator or the `Function` constructor.
Computed names can evade a scan. Threshold's `signals.eval` is a game method
that reads Boolean signal names with `!`, `&` and `|`. It treats an empty
expression as true. That convention belongs to the game.

The compiler rejected literal and runtime `eval`, an alias, `globalThis.eval`
and `new Function` at their source locations. A temporary Linux export
ran the table above and Threshold's signal code together. All 44 checks
passed across four flag combinations, including precedence and five unknown
table keys per combination. These checks cover that example only.

**What full support would require.** Direct `eval` can parse new program text
at runtime and access the caller's bindings, including private names where
applicable. Indirect calls use the global environment. The `Function`
constructor has separate parameter and body parsing rules. See
[ECMAScript PerformEval](https://tc39.es/ecma262/multipage/global-object.html#sec-performeval)
and [CreateDynamicFunction](https://tc39.es/ecma262/multipage/fundamental-objects.html#sec-createdynamicfunction).
Judas resolves names, local slots and captured variables while emitting C++.
An exported player has a fixed registry and no runtime source evaluator.
Arbitrary new code would require an execution engine on every target, access
to live bindings, and rules for faults, debugging, time budgets and which
inputs can author code. Precompiling a literal solves only that literal.

**Designer-authored rules.** For arithmetic and conditions supplied as
scene properties, use [scripts.rule](scripting-diagnostics.md#data-rules).
Pass only the facts the rule needs. Keep state changes and the choice of
what to do on failure in compiled gameplay code.

### Generated comparisons

The seeded campaign generates JudasJS modules, compiles batches using
the export emitter and compares fresh native contexts with isolated Node 24
V8 modules. For inputs where the previous runtime differed from V8,
`tests/GeneratedObservations.json` pins a digest of the result by the
SHA-256 of the complete generated source. Reviewed differences also have
explicit checks for the native result. Use the same seed when reproducing
a campaign. Treat new differences as failures until independently verified.
Only the comparison tool loads these private test batches. The negative control changes one emitted
literal, reduces the discrepancy and verifies that the original still passes.

```sh
python3 tools/workspace_storage.py run -- node scripts/compiled_differential.mjs \
  "$b/judas_compiled_check" --self-test --seed 939132 --count 4096 --batch 128 \
  --report "$evidence/generated.json"
```

Use `--suite lifecycle` for seeded queue mutation during dispatch, listener
addition and deletion during Map iteration, sparse JSON round trips, and
rollback followed by another update. These are language comparisons only.
Use `--suite receivers` to check grouped calls and optional chains, constructor
field order, revivers and coercion side effects. Use `--suite properties`
for indexed and inherited writes, prototype changes, proxies, deletion and
observable getters. Use `--suite descriptors` for length and element locks,
receiver accessors, proxy definitions, partial shrinks and changes made
by conversion hooks during a write. The generator's suite names and larger campaign sizes
live in `tests/GeneratedSuites.json`. A reproducer can use the saved suite,
seed and `--start` index with `--count 1`.

To run all of those sizes serially with a single seed, give the campaign
a fresh directory. It retains each suite's JSON report, checker and emitter
hashes, failing indices and per-family counts. Core and async also run the
deliberate mutation and invalid-program controls. Async additionally requires
the comparison tool to reject two unsettled results. For a forwarded proxy
write, both players must produce the exact expected array, trap log and
return or error. The receiver suite also checks property-key conversion on
a null receiver. Native converts the key before both methods throw. QuickJS
skips conversion for `propertyIsEnumerable`. The report verifies the exact
marker sequence for each runtime and counts these cases separately from
matching programs.
Standalone `--replay` still compares arbitrary source strictly.

```sh
python3 tools/workspace_storage.py run -- python3 projects/native_delivery/Tests/language_campaign.py \
  "$loop/judas_compiled_check" "$evidence/language" --seed 14122026
```

The default `--suite core` preserves the original seed sequence. Add
`--suite interactions` to combine coercion and mutation, custom receivers,
subclasses, iterators, replacement callbacks, buffer growth and integer
operations. Use `--suite compiler` to exercise numeric guards, class state,
suspension, iteration and Unicode patterns. For example, a reproducible
compiler comparison uses

```sh
python3 tools/workspace_storage.py run -- node scripts/compiled_differential.mjs \
  "$b/judas_compiled_check" --suite compiler --seed 953771 --count 2048 --batch 64 \
  --report "$evidence/compiler.json"
```

The `patterns` suite compares sixteen generated matches per script.
It varies flags, anchors, references, lookaround, sets, captures, input
and starting position. Run the CI sample with `--suite patterns --seed 5409
--count 64`. The `numbers` suite uses pairs of 32-bit words to construct
binary64 values and compares decimal and other radix conversions. Run
the CI sample with `--suite numbers --seed 230853 --count 64`.
The `helpers` suite checks module-level functions with direct calls,
function references, default parameters, spread and observable properties.
Run its CI sample with `--suite helpers --seed 7131 --count 40`.
The `arrays` suite runs twelve operations per script on sparse, sealed,
frozen, proxied and ordinary receivers. It checks returned values, holes,
changes to the original receiver and the order of observable property
accesses. Run its CI sample with `--suite arrays --seed 891257 --count 32
--batch 16`.

The async suite generates finite promise chains, concurrent requests on
a generator, delegation, both iterator protocols, resource cleanup and class
methods. It records results only after the job checkpoint. A pair of pending
results is a failure. Add `--observations` to retain the source hash and both
outputs for every case, including matches, for an independent check. This
increases the report size. CI checks 24 cases with the same seed. Run the
following command for twice that sample and the negative controls.

```sh
python3 tools/workspace_storage.py run -- node scripts/compiled_differential.mjs \
  "$b/judas_compiled_check" --suite async --seed 147219 --count 48 --batch 12 \
  --self-test --observations --report "$evidence/async.json"
```

For an independent check of the recorded reports, run the following with Node 24 or later.
The verifier regenerates the trusted async, descriptor and receiver cases locally
from the seed and checks their hashes. It compares all native results to
V8, then checks the recorded observations including the expected proxy
exception, trap effects and receiver conversion order. It accepts
complete generated reports only. It never executes source from a report.
The same command also runs every local export named in
[`migration_expectations.json`](../../tests/compiled_language/migration_expectations.json)
and compares its V8 result with the pinned native value. A missing export
or a changed result fails the check.
Use the same generator revision that produced the observations.

```sh
node scripts/verify_async_observations.mjs "$evidence/async.json"
# Alternatively, check all three full suites from the campaign.
node scripts/verify_async_observations.mjs "$evidence/language/async.json" \
  "$evidence/language/descriptors.json" \
  "$evidence/language/receivers.json"
```

The typed array suite rotates through all twelve element formats. Each
script compares sixteen operations, including source reads, iterator and
conversion order, borrowing, and resizing or transferring a buffer from
inside user code. Run the CI sample with `--suite typed --seed 892311
--count 24 --batch 12`.

Standalone fixtures also check that invalid numeric property names such as
`"-0"` and `"1.25"` cannot become ordinary properties on typed arrays.
Non-canonical spellings such as `"01"` and the former QuickJS atom
classifier's exception for `"NaN"` remain ordinary names.

Use `--start INDEX --count 1` with the same suite and seed to
replay one input. A failure record contains both outputs and the exact
source. By default, up to three
differences also get smaller reproductions. Pass `--shrink N` to adjust that
limit. To rerun a saved case, write its `source` or `reduced.source` to a
trusted file and use `--replay file.js`. Exit 1 indicates differing outputs.
Exit 2 indicates an interrupted run or a failed negative control. If a batch
fails to build or execute, the harness checks a known-good program and
bisects the batch. Check the report's `interrupted` field for an isolated
source, a batch-only failure or a failed control. Both runtimes bound
execution, and the host also applies a process timeout.

The recipes exercise finite synchronous expressions, control flow, captures,
classes, iteration, proxies, collections, binary data, text and regexes.
Comparison tags signed zero, nonfinite numbers and undefined values and
checks exception classes. This is bounded differential testing. It cannot
establish language completeness or prove that engine callbacks are correct.

For the project inventory, use the same authoring build and run

```sh
python3 tools/workspace_storage.py run -- node scripts/compiled_project_check.mjs \
  "$b/judas_export" "$b/compiled-projects.json"
```

Append other project paths for a separate report. This generates and checks
each complete C++ translation unit, including the engine library. The older
`scripts/native_parity.mjs` measures the narrower typed profile independently.

#### Cross-platform script objects

For a quicker Android and browser compatibility sweep on Linux x86-64,
point the same check at either installed toolchain or both. With SDK paths
it compiles objects for the selected targets in place of the host syntax
check. The NDK option covers both ARM64 and x86-64 at API 26.

```sh
python3 tools/workspace_storage.py run -- node scripts/compiled_project_check.mjs \
  "$b/judas_export" "$b/cross-projects.json" --emsdk "$HOME/Programs/emsdk" \
  --ndk "$ANDROID_HOME/ndk/28.2.13676358"
```

This checks the generated service and standard libraries, bundled projects
and documentation examples. Each distinct generated source is compiled
once per target at `-O0`. The checker verifies the object format and uses
the SDK's `llvm-nm` to confirm that the object defines the expected entry
point. It then removes the temporary object. Look up each `compiled`
SHA-256 or library hash in
`cross.objects` for the target digests, byte sizes and diagnostics.
Appended projects stay in `extra` and do not change the bundled pass count
or exit status. Check their diagnostics separately. A successful object
check still needs a real export and gameplay test for link, packaging and
runtime coverage.

#### Desktop player comparisons

On a Vulkan desktop, set `launcher` to a shell launcher that changes to its own
directory and starts `./Impact/judas` with Vulkan. Use a writable, disposable
`scratch` directory outside the project and build tree for temporary packages
and a fresh evidence path. The suite copies the launcher into each staging
directory, isolates player data, audits the actual link, launches both players
and compares logged frames across reload. Screenshot hashes are separate
observations because some sample HUDs display live timing data.

```sh
tests=projects/native_delivery/Tests
python3 tools/workspace_storage.py run -- python3 "$tests/compiled_matrix.py" \
  "$b" "$launcher" "$scratch" "$b/compiled-matrix"
python3 tools/workspace_storage.py run -- python3 "$tests/prove_authored.py" \
  "$b/judas_export" "$launcher" "$scratch" "$b"
python3 tools/workspace_storage.py run -- python3 "$tests/prove_language.py" \
  "$b" "$launcher" "$scratch" "$b/compiled-language"
```

The authorship test creates a disposable project with independent scripts,
runs the default exporter, compares closures, module state and data views,
then tries invalid changes and checks that the old executable survived. The
language suite stages independent scripts from `tests/compiled_language` and
compares the JSON values they produce in fresh and reloaded scenes. It also
checks a seven-tick generator against expected values on each scene load. The
matrix checks startup, a short fixed-step route and reload. Neither exercises
every script in every scene. Use longer targeted replays and inspect the
actual package before accepting a game.
For deeper checks, use fresh evidence directories under the guarded build.
The editor test uses the built-in saved-project export action on a disposable
copy. The surface test runs the API inventory script and checks the reflected
names alongside executable class and exception examples. It exports the same
temporary Browser Player Lab controller as a fixed game and runs the same content through
the desktop source player. Before and after reload it checks injected press, hold, release and
axis values, entity lookup and invalid handles, character velocity writes
and next-tick reads, UI visibility, Unicode text and layout exceptions,
ray and 2D box misses after invalid queries, and invalid save requests with
an isolated empty slot list. It checks explicit expected values as well as
agreement between players. Reflected names alone do not establish behaviour.
The query probes do not cover hit ordering or contact details.

```sh
python3 tools/workspace_storage.py run -- python3 "$tests/prove_surface.py" \
  "$b" "$launcher" "$scratch" "$b"
python3 tools/workspace_storage.py run -- python3 "$tests/prove_compiled_projects.py" \
  --editor "$b" "$launcher" "$scratch" "$b/compiled-lifecycle"
```

The second command includes two-way Browser Player Lab save exchange, a new
process for each reload, both water labs, and the Developer Lab intentional
fault. It compares the two executable paths while isolating user saves. A
successful interchange test covers the exercised state and schema only.

For a chained gameplay comparison, run the following with the same Release
build, scratch directory and Vulkan launcher. The test stages Delivery,
extends its guide subscriber and imports the Physics Stress Lab box prefab
and its tag definitions. The original contact callback drives the sequence.

```sh
python3 tools/workspace_storage.py run -- python3 "$tests/prove_chain.py" \
  "$b" "$launcher" "$scratch" "$b"
```

The rebound must deliver one signal, spawn two distinct objects and remove
one before saving. Both exports reload their own slot and the other export's
slot in fresh processes. Each must recover the contact state and surviving
object, then destroy it. The harness compares parcel trajectories and event
records. It uses disposable user directories and does not test older releases.

### Paired engine behaviour and language coverage

The [Linux comparison report](parity-coverage.json) records the clean
`e18c6f22` run. All 32 focused checks and 26 bundled replays passed.
The players agreed on 255,130 ordered gameplay dispatches each across
70 routes. All 369 registered operations and 18 callbacks returned normally
at least once. Of these, 80 operations and the `update` callback also threw
in the tests. Both players exposed the 548 documented names.

Of the 26 replay screenshots, 23 matched byte for byte. The differences
in the two terrain workshops and the water workshop were confined to
timing text. Live settings sessions varied in UI refresh counts across
builds, but the paired players agreed within each run.

The players matched on 303 of 307 exported examples across two scene loads
and 3,836 of 3,860 generated programs. The other four examples and 24
generated proxy cases met their separate expectations. An independent
Node 24 run agreed with native results on all 320 generated async and
descriptor programs and the four examples with distinct expectations.

The narrower `4a190ffa` rerun includes the bound-function prototype case.
Of 308 examples before and after scene reload, 303 matched and five
met separate expectations. Node 24 agreed with native on all five and
on a fresh 128 async and 192 descriptor programs (seed 14122026).
A subsequent language-only run (seed 15122026) matched 3,816 of 3,860
generated programs. All 24 proxy and 20 property-key cases met both
expectations. Node 24 agreed with native on all 580 async, descriptor and
receiver programs and the six pinned examples. The archived player report
above still describes the earlier full run.

Use a Linux Release build with Vulkan, OpenGL and
`JUDAS_ENABLE_VALIDATION=ON`. When testing an installed SDK set
`JUDAS_TEST_TOOLS` to the matching source build for fixture generators.
The mechanical damage
test stages two small scenes with its ordinary cooked assets. The other
behaviour tests use temporary project copies. The unmodified short replays
exercise the bundled games separately from those instrumented copies.

Run the generated campaign above first. Keep `launcher` pointing to a script
that changes to its own directory, sets `JUDAS_GRAPHICS=vulkan` and executes
`./Impact/judas`. Choose a new output directory under the storage guard.

```sh
tests=projects/native_delivery/Tests
python3 tools/workspace_storage.py run -- cmake --build "$b" -j2 \
  --target judas judas_export judas_mechanical_damage_script_tests
python3 tools/workspace_storage.py run -- python3 -Bu "$tests/parity_report.py" \
  "$b" "$launcher" "$scratch" "$evidence/paired" --matrix --examples \
  --language "$evidence/language" --checker "$loop/judas_compiled_check"
python3 -B "$tests/parity_snapshot.py" "$evidence/paired"
```

For a short run, replace the options after the output path with
`--cases chain motion matrix:browser_player_lab`. Use `--help` to list cases.
Runs are serial. A loopback test launches a host and client from the same
export, uses an ephemeral IPv4 port on 127.0.0.1 and waits for the first
snapshot and acknowledged input. Only the client contributes to ordered
call counts. The settings test uses fresh local preferences. It tests
window preview, confirmation and rollback through the launcher. A separate
process runs that same binary without the launcher's graphics override
to exercise switching backends and switching back. Audio uses a dummy device.
Touch, tilt and haptics use synthetic input.

The runner writes `coverage.json` atomically as each check finishes.
Only a successful pair with distinct executables and the expected routes
contributes to coverage. Native link audits run on the packaged player.
The source player compiles the same content at launch. Both players use
the native language implementation. To catch shared regressions the runner
also checks the pre-retirement observations in `gameplay_observations.json`
from `e18c6f22`. These cover ordered dispatch, simulation and gameplay
output, alongside explicit assertions in the individual tests. Set `JUDAS_TRACE_BINDINGS=1` to reproduce the runner's stderr
trace of operation and callback completions. It records booleans directly,
other return categories and throws. It never reads an argument or invokes
a script getter to gather evidence. Gameplay order must match exactly.
Service waits can issue different numbers of zero-clock UI callbacks.
Those frames are counted separately and earn no gameplay coverage.

The snapshot command requires a clean checkout and all checks. It re-reads
the traces, verifies the screenshot hashes and uses Pillow for differences.
For unequal images it retains the mismatch and records changed pixel counts
and bounds (left and top inclusive, right and bottom exclusive) or both
dimensions if the sizes differ. It emits `parity-coverage.json` next to the raw report, with
one example case per observed outcome. Look at `exceptionsOnly`,
`unobserved`, `falseOnly`, `trueOnly`, `nullOnly` and the generated suite gaps before
interpreting a return count. A name in `witnesses` means both players
made that dispatch. Consult the case assertions for values and side effects.
The operation count differs from the number of public library symbols.
Multiple methods can share an operation, and some helpers run entirely in
JudasJS. The surface test checks names against the inventory as well as
the other runtime, so a shared omission fails. A one-sided boolean result
can be a useful test lead. Some operations throw on failure or always
return a constant on success. Neither a return nor a matching image covers every argument,
failure mode, game, platform or frame budget. The separate contracts cover
three asynchronous cleanup cases, a proxy write, a bound function's
prototype and property-key conversion on a null receiver.

### Compare another game

To check another developer's game, use a fixed-frame route with
`@OUTPUT@` as the directory for its screenshots. For example, with a local
Threshold project and the repository's traversal route, run

```sh
python3 tools/workspace_storage.py run -- python3 "$tests/compiled_replay.py" \
  "$b" "$project" tests/ThresholdTraversal.txt "$scratch" "$b/compiled-traversal"
```

This starts each exported executable directly with OpenGL at 1024 × 768.
Use `--size 1920x1080 --graphics vulkan --launcher "$launcher"` for a route
that expects that display and launcher. Each run keeps the input, identities,
build reports, diagnostics, gameplay log, screenshots and exact comparisons.
A fresh native link is audited while its map still belongs to that game.
The [test harness](../TEST_HARNESS.md) describes the difference between
fixed simulation ticks, captures and continuous presentation.

For frame timing, remove the screenshot commands and add `PRESENT_ALL` to the
same route. With GNU time installed, append `--timing-from 120 --trials 3` to
the command above. Set the first measured frame to suit your loading sequence.
The runner exports once per player and alternates which player launches first.
Each launch has its own save and settings directories. The comparison checks
script hashes, messages, telemetry and the per-frame presentation workload.
`intervals.json` reports startup and gameplay separately with nearest-rank
percentiles, budget misses, peak process RSS and discarded simulation time.
Frame zero has no preceding interval. Use the raw `[HarnessPresent]` lines to
compare the same simulation event in each trial. A single hitch can disappear
from p99. These intervals include presentation and waiting, so use a separate
profiler run to attribute CPU work.

For CPU attribution repeat with `--profile-depth 4 --trials 3` in place
of `--timing-from 120 --trials 3`. Place the event near the end of the
route, within the profiler's 120 retained frames. This records a separate
`profile.json` per launch with both per-asset and per-slot timers disabled.
An instrumented lookup for every slot can distort comparisons when many
slots have no matching callback. The runner checks for those timers and
the configured depth, and rejects dropped or truncated data.
Align the same fixed step IDs and events before comparing scope durations.
The main-thread `JavaScript fixedUpdate` scope includes work called through
engine bindings on both paths. Nested scopes overlap their parents.

### Threshold checkpoint and save exchange

Use a matching Linux Release build, the reconstructed Threshold
project and fresh evidence and scratch directories outside that project.
The [checkpoint check](../../projects/native_delivery/Tests/prove_threshold.py)
uses a temporary project copy and disposable exported players. Run it under
the workspace storage guard.

```sh
python3 tools/workspace_storage.py run -- python3 -Bu "$tests/prove_threshold.py" \
  "$b" "$project" "$scratch" "$evidence/threshold-checkpoint"
```

The check runs the [960-frame traversal](../../tests/ThresholdTraversal.txt)
before writing a new slot with each player at frame 410. It starts a fresh
process per load, first for each player's own slot, then for each exchange.
It checks the copied bytes before and after use. Read `summary.json` for
each outcome. A successful load boundary can still precede a failed first
callback. Successful continuations must match the uninterrupted player and
object telemetry, chamber event and four overlapping screenshots. A separate
run omits Use to check that the cube stays put.

At `33c43e49` on Linux OpenGL, both exports of the unchanged reconstruction
matched all 960 samples and six captures. They crossed the portal at 254 and
reached Test 01 at 896. **All four restarts failed** after restoring the
checkpoint pose. The first fixed update used unbound portal slots (entity 10)
and missing indicator transforms (126 and 176). The scripts had no
`restore()` callbacks. Modern [slot loading](saves.md#load-aware-lifecycle)
installs saved state and skips new-game startup in both players.

A separate diagnostic project rebound temporary references and applied saved
yaw and pitch. All four combinations then carried the cube to the plate and
reached Test 01, but CANTOR's subtitle differed in three captures. Persisting
the current line, timer, queue and cue progress in that copy also matched
all four captures and all 550 continuation samples. Each diagnostic version
used its own fresh saves. Changed scripts changed the content fingerprint,
and the original saves were rejected before world replacement. This leaves
the original game's restore support, existing-slot migration, spoken audio
timing and other checkpoints unqualified.

### Carnage checkpoint and save exchange

Use the same Linux Release build with the private Impact project and
its `PlayVulkan.sh` launcher. Supply the project file, the launcher, a
scratch directory outside the game and a fresh evidence directory.
The [checkpoint check](../../projects/native_delivery/Tests/prove_carnage.py)
copies the project and launcher and gives each process its own save root.

```sh
python3 tools/workspace_storage.py run -- python3 -Bu "$tests/prove_carnage.py" \
  "$b" "$project" "$launcher" "$scratch" "$evidence/carnage-checkpoint"
```

The [450-frame drive](../../tests/CarnageDrive.txt) selects the vehicle in
the garage. Both players must agree on the uninterrupted drive. The default
cut is frame 165. Select a fresh evidence directory for each repeat with
`--checkpoint 190`, `--checkpoint 235` or `--checkpoint 337`. The first two
cuts precede the collapse. Frame 235 catches both falling debris and the
transient particle burst. Frame 337 catches debris after the burst clears.

The check compares verified payloads separately from timestamped slot files.
It starts four new processes, first with each player's own save, then with
the other player's. It checks the copied bytes before and after use. Each
checkpoint maps the original seven moving bodies by entity ID. A save after
the collapse must also contain the four active pool bodies and all 15
released parts in the controller's recorded order. The input that caused
the collapse runs once, on the appropriate side of the checkpoint.

Read `summary.json` even on failure. `boundary` records the restored pose,
camera and velocities before the next input. `gameplay` requires matching
restarts, advances beyond the coasting controls and the expected release
sequence. `exactSimulation` compares every overlapping sample and timed
script message against uninterrupted play. `exactContinuation` additionally
requires every remaining screenshot to match. The command exits unsuccessfully
if any check fails. Frame 235 is a diagnostic where a mismatch is expected
while the original particle burst is still visible. The report includes live
and resumed particle counts without exempting those images from comparison.
The focused CI job runs the [asset-free controls](../../projects/native_delivery/Tests/test_carnage_checkpoint.py)
for route splitting, slot integrity, event timing and detection of late
drift. The full drive requires the private project.

With Carnage `716a31bd` and engine `4a190ffa`, both players matched all
450 samples, 29 messages and seven captures. They saved identical payloads
with 369 script states. **All four unmodified restarts failed** after the
correct boundary. The workshop controller binds its vehicle in `start()`
only. Its first `uiUpdate` after load reads `fracture` on the missing owner
(entity 1000, slot 1). [Loaded scripts](saves.md#load-aware-lifecycle)
must reacquire temporary handles without repeating new-game effects.

A separate project copy saved controller and crowd state and rebound
temporary references in `restore()`. With fresh slots the four restarts
agreed on every sample, message and image. At frame 209 the powered
vehicle had travelled 4.282 m farther than either coasting control.
The first collapse released the same objects on schedule. Compared with
uninterrupted play, motion diverged on the next step after loading.
The [contact and ordering controls](../CARNAGE_PERFORMANCE.md#checkpoint-continuation-controls)
isolate this second difference. Carnage `d8c552a` now captures durable
workshop state and rebinds handles, and the engine saves
[contact history](../PERSISTENCE.md). The changed project still rejects
older workshop content identities. Backward compatibility of the physics
record applies within the same game content.
