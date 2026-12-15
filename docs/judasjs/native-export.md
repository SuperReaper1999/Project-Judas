# Experimental native JudasJS export on Linux

> **Historical prototype.** The opt-in functions, manual runtime switches and
> old export commands below describe the original experiments. Use the
> [whole-project compiler](compiled-projects.md) for current builds and tests.

For automatic compilation of ordinary scripts on desktop Export, start with
[Compile a whole JudasJS project](compiled-projects.md). The earlier opt-in
numeric paths and typed project profile are documented below.

## Opt-in numeric functions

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

## Engine-scheduled fixed instances

One module can additionally mark one two-argument function with
`// @judas-fixed body=42`, substituting the decimal entity ID of a
dynamic or kinematic body. Use the floating-point subset above. For
example, this script accumulates time spent moving.

```js
// @judas-fixed body=42
function movingTime(body, state) {
    if (.2 < body[3]) {
        state[0] = state[0] + body[0];
    }
    return 1;
}
```

Each matched slot owns four zero-initialized doubles. At each fixed
step after start and before the existing fixedUpdate callback the
engine supplies a fresh row of delta seconds, position X, position Z
and linear speed. The second row is persistent state. Store results
in that row. Return a finite number. The engine discards the return
value and commits the entire row only on success. The body row is
scratch. No JS calls or handles exist in the generated step.

For this migration ABI, keep a JS fallback and a save-compatible
snapshot in the attached class. When available, `this.__judasFixed`
is an output ArrayBuffer containing four doubles in a separate copy.
Read it with a Float64Array. Edits to the copy never feed the next
native step. Do not detach, replace or transfer that buffer. If the
property is absent or undefined, execute the original function using
the last public state. The native scheduler runs independently of
early returns inside the JS callback. Only use it for logic that can
advance independently each fixed step. Retiring the slot destroys the
instance. Save restoration selects JS, including for an already running
slot. A new slot starts fresh.

The module must match the compiled UTF-8 source byte for byte and be
at most 128 KiB. Missing bodies, network clients, unsupported code and
the environment switch `JUDAS_DISABLE_FIXED=1` select the fallback.
A failed numeric guard retires the native instance. The switch
`JUDAS_DISABLE_NATIVE_JS=1` also disables these instances.
`JUDAS_TRACE_FIXED=1` logs lifecycle and committed state for diagnosis.
Keep tracing off for timings.

Run `node tests/NativeFixedTests.mjs BUILD_DIRECTORY` for a standalone
test. The compiler option `--fixed-only` after the output path emits
the fixed translation unit without any QuickJS adapter. This is a
test target. Normal game exports still load the module, construct its
class and dispatch remaining callbacks in QuickJS. The next dependency
is a native slot manifest and loader that can create a fully converted
slot before VM module loading. Save schemas and remaining VM services
must also migrate before the player can drop the interpreter.

## Standalone fixed-slot export on Linux

### Project export

For a strict project build, point `JUDAS_NATIVE_JS` at the project
file. No per-script marker or list of entry functions is needed.
The [delivery project](../../projects/native_delivery/README.md) has
two independently scheduled classes sharing one steering module.

```sh
B=build/native-delivery
python3 tools/workspace_storage.py run -- cmake -S . -B "$B" -DCMAKE_BUILD_TYPE=Release -DJUDAS_NATIVE_JS="$PWD/projects/native_delivery/Delivery.judasproj"
python3 tools/workspace_storage.py run -- cmake --build "$B" -j2 --target judas_native_export
```

The target packages to `$B/native-package` by default. Set
`JUDAS_NATIVE_PACKAGE` to choose another destination. Clear the cached
project setting when returning to mixed builds. The host compiler uses
`judas_export --script-index PROJECT` to scan the real asset registry
on every build. Unregistered files are ignored. Every registered script,
including one without a scene slot, must be supported. An unchanged
translation unit retains its timestamp. The exporter runs from the
engine root to find its bundled fonts and other engine data.

Each class is compiled in its own namespace. Named scalar and vector helpers are
compiled once per registered module and shared by all importers.
At startup the player checks registered IDs, project-relative paths and
source bytes. Scene slots resolve by asset ID. A helper cannot serve as
a slot entry. Each instance uses its own property schema, state width
and program digest for save and restore. This is a Linux CMake workflow.
The editor's ordinary Export and Play actions still use the mixed path.

Single-file compatibility builds still take a JS filename. In that mode
the first line `// @judas-standalone` selects a native class or the
older fixed function profile. Unmarked JS files select mixed execution.

### Authored class

The same [delivery class](../../projects/native_delivery/Assets/delivery.js)
runs as an ordinary QuickJS module and as a compiled standalone program.
Each entry module contains
one default-exported class and can declare properties and named imports. The compiler checks its members and reports
unsupported forms at the source location.

- In `constructor({entity})`, assign the owner to one instance field and
  initialize `this.state` with up to 16 fields. Numeric leaves can span
  four object levels including the root. Top-level fields can also hold
  booleans. Use named fields
  and finite literal initializers. Each slot gets its
  own copy. A class that only initializes state can use `constructor()`
  without binding an entity or declaring properties.
- A constructor can also assign temporary numbers and booleans directly
  to the instance, for example `this.immersion = 0`. Fixed, frame and UI
  callbacks on that instance share the value. Only `this.state` persists.
  Restoring a save reinstates constructor defaults for temporary fields,
  including when the same machine is reused. The 16 slots include both
  kinds of fields, with at least four reserved for the saved row. Text,
  objects and entity handles are outside this numeric profile.
- Optional `start()` sets a literal velocity on the owner. Fresh instances
  run it once. Restored instances retain saved motion and state.
- `fixedUpdate(dt)` or `fixedUpdate()` can update numeric state and shared
  fields on an object without a physics body. Reading owner velocity requires
  a dynamic or kinematic body. Writing velocity requires a local dynamic
  body and one final assignment. Kinematic motion and transform writes
  have their own restrictions below.
  A failed calculation leaves the previous state and velocity intact.

#### Inherited fixed controllers and sprite animation

Project exports support one level of inheritance from a default class
imported from a registered sibling. The base must stand alone without
other sibling dependencies or UI callbacks. Re-export its properties
from the same file if it declares them. The derived constructor forwards
its parameter to `super(context)` before adding distinct numeric state
fields. The derived `fixedUpdate(dt)` begins with `super.fixedUpdate(dt)`.
Both methods operate on the same instance in that order. The base and
derived methods resolve imports separately. Neither may assign velocity
directly in this form. Other overrides and arbitrary prototype chains
are unsupported.

See the [Sprite Animation Workshop player](../../projects/sprite_animation_workshop/Assets/game.js).
The player reads the previous completed animation sample from
`this.entity.spriteAnimation`. Check the snapshot before reading its
`error`, `ready`, `clip`, `playing` or `finished` fields. Iterate its
`events` with a const loop variable and read each event's `name`.
Use `this.entity.sprite.flipX` for facing. The supported playback write
is a statement with all four fields, for example
`this.entity.setSpriteAnimation({clip:'idle',time:0,playing:true,loop:true})`.
Sheet replacement, arbitrary event data and partial options are unsupported.

#### Frame input and camera presentation

Classes with or without UI handlers can define `update(dt)` and
`presentationUpdate(dt)` with zero or one parameter. These hooks use the
player's variable and presentation phases, respectively. They read frame
input, including pressed and released edges, even on frames without a
fixed step. They can update numeric state. Neither callback increments
the fixed counter. Physics writes stay in fixedUpdate.
An update that directly uses the UI service runs through the UI frame
handler exactly once. Other updates and presentation callbacks use the
numeric frame handlers. Classes with nullable save requests still require
UI-only frame callbacks. A standalone `world.clearView()` in destroy
can clean up a camera owned by a class with UI handlers.

Up to four temporary entity references can be initialized to null in the
constructor or directly in a UI class's start method. Use a validity guard
such as `if (this.held?.valid)` so the compiler can distinguish these fields
from document handles. Assign an entity result such as `world.entity('30')`
in a numeric frame or fixed callback. UI code can test validity and clear
the reference. Each instance stores full 64-bit IDs, checks the current
world and clears references on restore. Temporary references do not
provide generic object storage.

#### Character movement and swimming

Read the owner's live motor with `const motor = this.entity.character`
and guard a missing component with `if (!motor) return;`. A local copy
of `motor.state` holds a snapshot. Individual reads such as `motor.up`,
`motor.velocity` and `motor.supported` query the current motor. Only a
fixed callback may assign a velocity vector or call `motor.accelerate(v)`.
Use `world.fluidSample(point, up, halfHeight, radius, tangent)` for
immersion, density, velocity and acceleration. This uses RuntimeWorld's
water query. It does not expose the grid water control API.

A one-argument camera helper ending in `world.setView` may accept the
authoritative transform at startup and the presented transform in
presentationUpdate. The UI destroy callback may release pointer capture,
restore render visibility and clear the view. A constructor can initialize
a saved scalar or boolean from a declared property. Loading a save keeps
its value even when an override differs.

For the unchanged Basic Water Lab export, run
`python3 projects/native_delivery/Tests/prove_swim.py EVIDENCE STRICT_LAUNCHER MIXED_LAUNCHER`
with two exported Linux launchers and a scratch directory. The harness
walks into the pool, saves, loads in a fresh process, swims up, pauses,
resets and jumps. It checks all 324 logged frame rows and five PNGs
between backends. The isolated saves stay within each backend. This
does not test save interchange or qualify performance. The local
`build/carnage23/swim` evidence includes the link audit and paired
`native-43zwi6hm` and `mixed-pkwo_9mm` runs at 1280×720.

Use `world.entity('30')` with `if (handle?.valid)` to guard a lookup.
A final fixed statement can write a live handle's transform as a literal
with Vec3 position and quaternion rotation. The engine retains the existing
scale. Simple guarded expressions and braced guards work. Read
`this.entity.presentedTransform` in presentationUpdate for the interpolated
pose. The ordinary transform uses the current simulation pose.

A final `world.setView(pose, fov, options)` in presentationUpdate accepts a
literal pose with position and rotation. FOV and options are optional.
Supported options are near, far, projection (perspective or orthographic)
and height. A non-UI `destroy()` may call `world.clearView()` as its only
statement. See the [complete showcase](../../projects/hair_fur_lab/Assets/scripts/showcase.js)
and [three-clock test](../../projects/native_delivery/Tests/frames.js).
The player still rejects arbitrary lifecycle methods and camera options.
Declare top-level boolean state with true or false. Frame and fixed callbacks
can share these flags, test them and assign conditions such as
`this.state.moving = this.state.ticks < 100 && !this.state.reverse`.
Numeric assignments and compound arithmetic on flags fail strict export.
Numeric expressions now include remainder, Math.exp and state multiplication
assignment. A held, pressed or released input can be captured in a local.

#### Properties and imports

Use `constructor({entity, properties})` when the module declares
`export const properties`. Bind the properties object to an instance field
and read it in `fixedUpdate`. A scene slot can override individual defaults.
Unknown names, wrong override types and unsupported schemas are rejected.
Use up to 16 numeric or boolean fields. For example, the delivery scene
overrides stiffness to 9 and uses the declared damping of 6.

```js
import {steer} from './steering.js';

export const properties = {
    stiffness: {type: 'number', default: 4},
    damping: {type: 'number', default: 6}
};
```

Register each imported file as a script asset in the same directory.
The compiler accepts up to 16 distinct sibling modules. Ordinary scalar
helpers can use 1–8 scalar parameters, initialized numeric `const` locals
and a final numeric return expression. Aliased imports work. A helper
can read numeric fields of an earlier exported record in the same module.
It sees the current shared value, including changes made by the caller.
A guard such as `if (gain <= 0) throw new RangeError("Invalid gain");`
reports the authored error type, message and helper source location in
project exports. In update and presentationUpdate the player faults the
offending instance. Required save capture returns an invalid record for
that slot, and a fresh scene reload recreates it. Other callbacks retain
their existing error behaviour. The compiler does not generate a full
JavaScript stack, exception objects or catch handlers.

#### Developer Lab and observing another slot

An update can bind a snapshot with
`const worker = entity('30').scriptState(1)`. Use a literal entity ID and
positive slot number. A missing or faulted slot returns null. Test the
snapshot before reading it. A local snapshot copies the numeric row,
excludes temporary fields and supports top-level truth tests, integer
interpolation and numeric `toFixed(2)` in HUD templates. This subset does
not expose arbitrary JSON. UI callbacks can share up to eight boolean
flags assigned in uiUpdate and log literal strings with `console.log`.
An update ending in an owner transform write can supply only position
and retain the current rotation and scale.

Export the unmodified `projects/developer_lab/developer_lab.judasproj`
with strict and mixed players. Compare the two launchers using
`python3 projects/native_delivery/Tests/prove_repair.py EVIDENCE STRICT_LAUNCHER MIXED_LAUNCHER`.
This exercises the intentional calibration failure, modal pause and resume,
and fresh reload. The test does not cover editor debugging or hot reload.

#### Vector and quaternion helpers

A pure maths module can declare `export const` arrow functions, ordinary
functions and vector constants. The compiler infers a single signature per
helper and orders calls across the module. A controller can also define
local helpers. Use the [guide](../../projects/native_delivery/Assets/guide.js)
and [vectors](../../projects/native_delivery/Assets/vectors.js) as examples.

Supported maths shapes include xyz vectors, wxyz quaternions and rigid
transforms with position and rotation. Helpers can construct quaternions
with either `{w: scalar, ...vector}` or `{...vector, w: scalar}`. A trailing
spread requires a Vec3 to avoid overwriting w. Helpers can use trailing defaults,
local arithmetic, components, dot and cross products expressed in JudasJS,
conditional expressions, exhaustive local assignments and early returns.
Numeric scratch arrays have 1–64 elements and checked indices. Helpers
can also return fixed numeric arrays of the same sizes. A helper reading
a transform's scale requires a scaled input with explicit position, rotation
and scale. A rigid pose alone cannot supply it. Component division with
`/=` is supported on a fresh local vector or quaternion in the function
body. The compiler rejects mutation through parameters and aliases. Results
are values. Object identity, arbitrary mutation, loops inside vector helpers, dynamic dispatch
and recursive calls are outside this profile. Template formatting covers
numeric `toFixed(2)` substitutions only. Controllers can call the numeric
and vector helpers, keep typed results in locals and read their components.

Run the small fixture through the guard with
`python3 tools/workspace_storage.py run -- node tests/NativeMathTests.mjs BUILD`.
The fixture also checks the unchanged Animation Studio maths module against
JavaScript over 25 array, scaled point and pose interpolation cases. These
checks exercise the generated helpers independently of the Studio controller.
For the game comparison, append paths to Threshold's `math.js` and Carnage's
`vehicle-driver.js` beside `workshop.js`. The test checks the source hashes
before running the JavaScript reference. It compares all 23 Threshold
exports and seven vehicle helpers with the generated C++ over 150 cases
and separately checks the workshop quaternion rotation. Numeric tolerance
is 1e-12 absolute and formatted strings must match exactly. This tests the
maths independently of the gameplay and physics bindings.

#### Named exports and callback-local arrays

Project builds can resolve named functions from a sibling module that
also defines its own default class. Only the exported helpers are visible
to the caller. Importing a helper does not instantiate the other class.
The project compiler resolves the helper declarations before binding slots
and rejects class import cycles. See [delivery.js](../../projects/native_delivery/Assets/delivery.js)
and [guide.js](../../projects/native_delivery/Assets/guide.js).

Class fixedUpdate accepts ordered `let` or `const` declaration lists.
A numeric, vector or quaternion `let` can be assigned after declaration.
Every path must assign the same type before a read. An exhaustive
`if/else` can establish this guarantee. A loop alone cannot, since it
may run zero times. Numeric locals also accept `+=`, `-=`, `*=` and `/=`.
See the [branch and calibration example](../../projects/native_delivery/Tests/flow.js).

Initialize buffers at declaration with
`new Int32Array(3)` or `new Int32Array([0, 1, 2])`. The length is static,
with up to 8192 elements total per callback. The arrays are initialized
on each execution. Buffers pass by reference to an ordinary helper that
indexes its parameters. Call it in its own local declaration. Checked
reads and writes, lengths, braced nested for loops, guards, increments
and a numeric return cover Carnage's support walk. Loop iterations share
the callback budget of 65536. Failed bounds and nonfinite writes abort
the callback. Dynamic allocation and persisting typed arrays in slot
state remain unsupported.

Helpers can also update one numeric field per mutable parameter bound
to existing slot state, take a boolean with a literal default and return
a record of up to 16 named numeric fields. Bind the result to a local
before reading it. These writes use the callback's staged state.

Run `node tests/NativeBufferTests.mjs BUILD [CARNAGE_SCRIPT_DIRECTORY]`
through the storage guard. The differential test alone links QuickJS.
With the game folder it verifies both authored functions against the
source, loads the complete yard and compares the count, live flags,
drop order and remaining output slots on every run.

#### Data and services

Sibling modules may export named `const` data and one default literal
using `export default {...}` or `export default [...]`. A sibling can
import both in a single statement. Arrays
and records can contain numbers, strings, booleans, null and nested data.
See `projects/native_delivery/Assets/guide.js` for indexed access,
field reads, array length and ordered `find` and `findIndex` searches
with expression predicates. Missing matches yield −1 for `findIndex`.
Invalid dereferences and exhausted search budgets abort the tick before
writes commit. Holes and spread are unsupported.

Fixed callbacks support `if / else if / else` with numeric comparisons
and bounded `for (const item of collection)` iteration over imported arrays
and local `Int32Array` buffers. Each iteration consumes the callback's loop
budget. The compiler evaluates the collection once and reads elements in
order, including changes to upcoming buffer elements. Destructuring,
arbitrary iterators and asynchronous iteration remain unsupported.
The [control flow fixture](../../projects/native_delivery/Tests/flow.js)
reads unchanged data from AI Workshop, Willow Town and the planet workshop
in the exported comparison campaign.

Fixed-update classes can import `{input}` from `judas` with an optional
alias. Use `input.axis('move_x')` in numeric expressions and `held`,
`pressed` or `released` in conditions. Action names must be string literals.
The player reads the same fixed action snapshot as the mixed runtime.

#### Generated body properties

The native compiler reads `mass` and `centerOfMass` on dynamic bodies,
`angularVelocity` on dynamic or kinematic bodies and `sleeping` through the
engine's sleep query. Use the owner or a live entity handle. Assigning
`this.entity.angularVelocity` takes a Vec3 and requires a local dynamic
owner and the final top-level statement of fixedUpdate. See
[spin.js](../../projects/native_delivery/Tests/spin.js).

Run `node scripts/native_bindings.mjs` from the repository root to regenerate
the compiler table and C++ interface and implementation in
`scripts/native_body_access.mjs` and `src/scripting/NativeBodyAccess.inc`.
Commit these outputs alongside changes to the generator. The parity scan
runs `node scripts/native_bindings.mjs --check` and fails on stale outputs.
Use `node tests/NativeBindingTests.mjs` to exercise metadata drift.

The generator reads Entity property declarations, the API inventory and
PhysicsBodies registrations. The policy table maps reviewed operations
to engine methods and body restrictions. Add a row only after checking
the mixed implementation and testing both paths. The generator supports
direct number, boolean and Vec3 reads and Vec3 writes. Other nullable records,
callbacks and operations requiring additional conversions need separate
handling. The existing linear velocity path retains its staged write.

The first generated structured property is `Entity.body2D`. Store it in a
local and test it before reading fields. The snapshot is absent for a
non-planar body. Its kind supports strict comparison with a literal string.
Read radius, lockRotation, oneWay, normal, vertices.length and indexed
vertex x and y. Vertex reads check bounds and reject fractional indices.
A direct normal read skips copying the vertex list. The generator checks
the nullable declaration and the six fields against Body2DInfo. See
[planar.js](../../projects/native_delivery/Tests/planar.js) for a guard
using `if (condition) throw new Error('literal message')`. This subset
does not implement catch blocks or recovery from an invalid collider.

#### Spatial queries and kinematic motion

Import `physics` from `judas` in a class. In fixedUpdate, call
`physics.gravity(point)`, `physics.raycast(origin, direction, distance, options)`
or `physics.sphereCast(origin, radius, direction, distance, options)`.
Vectors can be computed literals with three named components. The casts
use the same shape validation and geometry calls as the mixed player.
The last options argument is optional. Use a literal object containing
literal `includeSensors`, arrays of layer or tag names in `includeLayers`,
`excludeLayers`, `requiredTags`, `excludedTags` and an `ignored` array of
entity handles. Omitting includeLayers uses the engine default. An empty
includeLayers matches nothing.

Test the local hit for truth before reading `entity`, `point`, `normal`,
`distance`, `fraction` or `initialOverlap`. A miss has no readable fields.
For planar circle and capsule sweeps, use a literal shape and a unit-scale entity
transform. The same filter options apply.

```js
const hit = physics.cast2D({kind:'capsule', radius:body.radius, halfHeight},
    pose, down, .12, {ignored:[this.entity]});
const ground = hit && hit.entity ? hit.entity.pointVelocity(hit.point) : {x:0,y:0,z:0};
```

For a circle use `{kind:'circle', radius:.2}`. A live dynamic hit entity
can receive `hit.entity.applyImpulse(vector)` in a fixed callback.
The native player uses the engine's planar collider validation and
`CastPlanar` query. The distance must be finite and between 0 and 1000000.
Other planar shapes, batch calls and dynamic option objects remain unsupported.
See [queries.js](../../projects/native_delivery/Tests/queries.js).

Numeric state supports `+=` and `-=`. A kinematic owner can receive
`this.entity.setKinematicVelocity(linear, angular)` as the final top-level
statement. Omitted angular velocity defaults to zero. The engine checks
authority, body type and the motion command at runtime. The same command
drives [Beacon Grove's patrol](../../projects/beacon_grove/Assets/patrol.js)
in its planar world. The Sprite Animation Workshop platform also uses
`this.entity.transform.rotation` and `this.entity.body2D.normal`. Reading
the normal requires a planar body. Numeric and boolean properties share a
16-field schema. Supply a default of the declared type. Slot JSON must
match the type, including for boolean overrides. Use boolean properties
in conditions, not numeric expressions.

#### Direct body commands

A dynamic owner can call `this.entity.applyForce(vector)`,
`this.entity.applyImpulse(vector)` or `this.entity.applyTorque(vector)` as
the final statement of `fixedUpdate`. A force or torque can also precede
a final, optionally conditional `this.entity.setSprite({flipX:condition})`
statement. The sprite result cannot be consumed. Impulses can occur
inside a branch before later calculations. Velocity reads then query the
live body, while locals sampled before the impulse keep their values.
The native path checks authority and body type. Point variants need additional validation and
remain unsupported.

Run the Linux comparison from the repository root with an unused output
directory, a configured mixed Release build and a launcher that runs
`./Impact/judas` from its directory. Use a dedicated development build.
The command temporarily reconfigures it, then restores the mixed player
and exporter in a finally block. Do not interrupt it during reconfiguration.

```sh
python3 tools/workspace_storage.py run -- node scripts/native_campaign.mjs --all "$NEW_OUTPUT" "$BUILD" "$LAUNCHER"
```

The campaign discovers direct one-vector operations in the reviewed
dynamic dispatch block, checks declarations, inventory, registrations and
wrappers, and regenerates the tracked C++ and compiler tables. Review
changes to the dispatch block before updating its SHA-256 in
`scripts/native_bindings.mjs`. The digest includes whitespace. This
limited recognizer does not parse arbitrary C++.

Inspect `discovery.json` for skipped apply methods. Generated scripts and
player logs live under the output directory. The link audit runs before
restoring the mixed configuration. Each command must move or tilt a box
and match all recorded rows against QuickJS. These checks cover valid
dynamic bodies only. For separate packaging use `--generate OUTPUT` and
`--verify OUTPUT NATIVE_LAUNCHER MIXED_LAUNCHER`. Separate verification
checks the traces and sources only, so run the link audit independently.

#### Shared records

Classes can assign existing numeric fields directly on imported records
such as `controls.lane`. Each script system owns its values. Successful
callbacks publish to subsequent slots in execution order. Failed callbacks
discard their writes. Numeric locals retain their sampled values.
Module values clear on script system stop and are transient across process
restarts. Save durable fields in instance state. Arrays, nested writes,
new keys and general object methods remain unsupported.

In fixed updates, `world.entity('4003').velocity.z` reads one component
of a live body's linear velocity. Entity references accept positive decimal
IDs from string literals or compiled data. Keep references and child lists
local to the callback. Both runtimes enumerate live direct children in
ascending entity ID order. A wheel's chassis link does not imply parenting.
`chassis.children.filter(child=>child.wheel)` keeps disabled wheels too.
Filtering supports wheel and powertrain presence or absence with a simple
arrow predicate. The compiler also supports indexed access, length, rotation,
velocity, wheel mounts and the optional mount minimum used in axles and
guide. Arbitrary callbacks and powertrain state and commands remain open.

#### UI frame and events

See [Beacon Grove’s pause class](../../projects/beacon_grove/Assets/pause.js)
and [Delivery’s frame observer](../../projects/native_delivery/Assets/menu-status.js).
In the interactive player, the world starts or restores a slot once, calls
`uiUpdate(dt)` before input routing, then broadcasts each queued `onUI(event)`
in event order to live slots in script order. Gameplay fixed callbacks can
run zero or more times per outer frame. Modal pause leaves UI updates live.
UI labels can interpolate rounded numeric values such as
`Math.round(this.immersion * 100)` in a template string.
Retiring a slot calls its UI `destroy()`. Reacquire documents in restore.
Only instance state is saved. Handles are local to the current scene.

Element visibility and enabled flags support reads and boolean writes.
A single-level `for (const id of ['main','pause'])` loop can address
elements by ID, for example `this.hud.get(id).visible = false`.
Use 1–64 nonempty literal IDs. The loop preserves order and duplicates.
Modal flags apply to documents only.

The UI subset accepts named imports, literal `ui.get` lookups in const locals
or up to eight instance fields initialized to null or first bound in
`start()`, document visible/enabled/modal
flags, focus, literal element text assignments, `input.pressed` using frame input,
pointer capture writes, `scenes.reload()` and `ui.quit()`. Use strict comparisons
against literal event document, element or type names. UI helpers take zero
arguments or one boolean. UI classes support flat boolean state.
Numeric frame counters and elapsed time can share state with fixedUpdate.
An `update` callback that looks up UI documents uses the UI subset at the
variable frame phase. It can share state with `onTriggerEnter` and append
safe integer state fields to text labels. Block-local document handles and
status records expire at the end of their block.
Only the UI subset is available in start and restore on a class with UI methods.

General label expressions, richer event payloads, dynamic document loading,
arbitrary UI methods, and combined UI and signal handlers still need lowering.
Use strict export diagnostics for the exact unsupported source location.

#### Save requests from UI callbacks

The strict Linux player uses the [project save service](saves.md). A named
`saves` import supports `busy`, `save`, `load` and `status` inside the UI
subset. Check busy before requesting, then poll the returned token in
later frames. Busy includes scene transitions. The service validates the slot
and captures at a safe boundary. Worker completion can take multiple frames.
A missing slot produces a failed request with an error string. Use a literal
slot ID, optional literal save name and JSON metadata, or a boolean load
migration option. The migration option uses the existing content migration
policy. It cannot translate script state between backends.

Use a numeric request field or a top-level null-initialized field on a UI-only
class. The latter represents no request with zero internally and supports
truth checks, status queries, assignment from a request and clearing to null.
Local const tokens and detached status records are supported. Check that a
record exists before reading its operation, slot, state, error or waitingFor
in text or string comparisons. Request records are session-local. An ID
saved in script state can refer to a different operation after restart.
Do not rely on it as a persistent identifier. See the [Traversal controller](../../projects/2d_traversal_workshop/Assets/controls.js)
for a complete supported example, including conditional HUD strings and
literal scene requests. The [launcher check](../../projects/native_delivery/README.md#save-service-replay)
uses independent native and QuickJS slots. Cross-runtime save transfer remains unverified.

The compiler still rejects listing, refresh, cancellation, deletion, entity
references, dynamic slot names, general options objects, additional status
fields and save requests from general update methods. Immediate service
rejections are errors. JavaScript exception handling remains outside the subset.

#### Trigger entry and session counters

A gameplay class can implement `onTriggerEnter(event)` with ordinary
instance state. Compare `event.other?.body2D?.kind` with a literal string
using strict equality or inequality. Missing entities and non-planar bodies
do not match. The callback runs on sensor entry, in script slot order.
After checking the kind, a trigger handler can read
`event.other.body2D.lockRotation`. Trigger stay and exit and input reads
inside the trigger callback remain unsupported.

Assign `this.entity.renderVisible` to show or hide the owner. Visibility
does not disable its sensor. Use a saved state flag when an effect should
happen only once, as in [Tilemap Workshop](../../projects/tilemap_workshop/Assets/star.js).

Import `session` from `judas`. Use `session.get('key') ?? 0` in numeric
gameplay expressions or when appending a count to UI text. The fallback
must be a nonnegative safe integer literal. Use `session.set('key', value)`
in gameplay callbacks. Keys must be string literals. Stored values must
be safe integers. The player uses the project's existing scene session,
including its size limits and save/restore behaviour. Session values
survive a scene switch. Newly instantiated scene objects have fresh
local state. Other JSON payloads and session deletion are unsupported.

#### Contact signals

A collision-only class may implement `onCollisionEnter` with destructured
`normalImpulse`, `normal`, `relativeVelocity` and `point` fields. The
compiler accepts early returns for null impulses and less-than comparisons,
numeric constants, vector components, addition, subtraction and multiplication.
The last statement emits a literal signal channel and up to 16 named
numbers or vectors. See [the contact script](../../projects/native_delivery/Assets/contact.js).

A fixed controller may call `signals.subscribe` once before setting its
initial velocity in `start`. To subscribe after loading a save, declare
a separate `restore()` with only that subscription. `onSignal` can copy
numeric payload fields and `Number(senderId)` into declared state.
Signals are transient. Recipients are captured at emission and removed
when their slots are removed or restored. The simulation drains up to
256 recipients after physics per fixed tick. The native queue permits
256 events, 256 recipients per event and 4096 outstanding deliveries.
The contact signal subset excludes stay and exit callbacks, general listeners,
vector consumption, UI signals and subscription tokens.

Nested imports, cycles, other default class imports, other engine services and module
side effects are unsupported. Single-file builds track helpers via a
compiler dependency file. Project builds rescan the registry. The player validates the entry and all helper
bytes against the embedded manifest before starting any slots.

State fields map to row offsets in declaration order. The saved program
digest covers the entry and imported modules. The native and QuickJS runs
use separate saves. Other restore logic, properties beyond numbers and booleans,
persistent mutable arrays and arbitrary instance fields are outside this subset. Mixed
legacy fixed functions retain the four-double snapshot ABI.

### Fixed function compatibility

Supply one annotated fixed function and
optionally one `start` and one `fixedUpdate` function. Unsupported forms
fail compilation with a source path, line, column and reason. Its embedded manifest holds the exact source bytes,
body ID, generated step and standalone flag. Bind the script to a scene
slot with empty properties (`{}`). All registered script sources must
match the manifest. This narrow profile has no imports, dynamic scripts,
network clients or JavaScript callbacks. Use a dedicated player.

The first native engine write is a velocity assignment on the dynamic
body identified by the fixed annotation. For example, insert this after
the standalone marker and before the fixed annotation.

```js
function start(parcel) {
    parcel.velocity = {x: 0, y: 0, z: -12};
}
```

The compiler accepts exactly one assignment through the parameter.
Supply three unique literal components representable as finite floats.
The generated callback receives a handle restricted to that body.
The player resolves the live physics handle at the write and rejects
missing, static or kinematic bodies. Each fresh instance runs start once,
at startup or before the first fixed sample on scene reload. A restored
instance inherits saved physics and skips start even at tick zero.
Mixed modules retain their usual callback path.

### Fixed movement

The optional `fixedUpdate(body, dt)` callback can read numeric components
of `body.transform.position` and `body.velocity` from the same pre-step
snapshot as the fixed state function. Use scalar `let` declarations and
one final velocity assignment with computed x, y and z. The delivery uses
damped lateral steering, preserving vertical and forward motion.

```js
function fixedUpdate(parcel, dt) {
    let offset = parcel.transform.position.x;
    let sideways = parcel.velocity.x;
    let acceleration = -9 * offset - 6 * sideways;
    parcel.velocity = {
        x: sideways + acceleration * dt,
        y: parcel.velocity.y,
        z: parcel.velocity.z
    };
}
```

The runtime stages the state row, computes the vector, checks all three
components for finite float range and writes once before publishing the
state. A failed step aborts native execution. No arbitrary entity lookup,
multiple writes or force APIs are supported by this callback yet.

The player discovers slots without evaluating modules. It validates source
identity, constructs state per owner and slot, and calls the generated
function in scene order. The normal save service stores a versioned row
with the script digest, body ID and tick count. Restore validates every
incoming record before publishing any. Reset creates fresh state. Native
JSON validation uses the existing C++ JSON parser.

CMake reads the standalone marker at configure time and tracks the module
for reconfiguration. On Linux the player links the generated program and
`judas_native_engine`. This archive combines the shared engine sources
with `StandaloneScripts.cpp`. It excludes the QuickJS backend, bindings,
constructor wrappers and VM library. Missing code, stale source, unsupported
slots or a rejected step fail closed. The player needs no environment flag.

The host exporter and editor still use the full scripting engine. Mixed
Linux players built with JUDAS_NATIVE_JS wrap both VM constructors for
testing. Set `JUDAS_FORBID_QUICKJS=1` to fail on VM creation with exit 86.
An environment variable cannot convert a mixed binary into a standalone
one. Full Carnage still needs native callbacks and engine services.

Run the delivery project's link audit before reusing the build directory.
It checks the GNU linker map, archive members, dynamic dependencies and
unstripped symbols, then verifies the packaged executable against the build.

## Engine-wide parity check

From the repository root run the following with the built host exporter.
Append extra project paths after the report to include independent games.

```sh
python3 tools/workspace_storage.py run -- node scripts/native_parity.mjs BUILD/judas_export BUILD/parity.json
```

The [API inventory](API_INVENTORY.md) and [lifecycle contract](lifecycle.md)
define the target. The checker verifies declarations, examples and registration
drift, then runs strict compiler coverage on each bundled project using its
exporter registry. A single compiler process scans the batch, creating a
fresh module map for every project. Verification still checks each supported
set of C++ definitions separately and reruns complete projects through
strict export. The report joins public symbols to native bridge operations,
reference pages, direct named-import uses and callback names. It includes
each module's first compiler diagnostic. Static usage can miss indirect calls
and count shadowed names. The manually reviewed partial list records limited
forms only. Unverified members need tests. A bridge registration does not
establish native compiler support. This check does not enumerate a live VM.

### Migration report and verification

Add `--verify` to check generated C++ for every bundled project with at
least one accepted module. The `cppCheck` field records `definitions` for
partial projects. Complete projects with classes also go through strict
project generation including their full registration table, recorded as
`strict-project`. These are compiler syntax and type checks. They do not
link or launch a game.

The same flag runs the binding checks and Linux migration, maths, JudasJS
and buffer differential suites in sequence. This requires a mixed Release
build with libjudas_quickjs.a. The report is written before tests start.
Check the exit status for verification success. Extra projects are scanned
only. The tests execute known fixtures, never arbitrary extra project code.

```sh
python3 tools/workspace_storage.py run -- node scripts/native_parity.mjs BUILD/judas_export BUILD/parity.json --verify
```

Pass `--baseline=BUILD/previous.json` to compare by bundled project and
registered module path. Use a separate output file. The `changes` section
lists newly accepted files, regressions, additions, removals and changed
diagnostics. Regressions and removals cause a nonzero exit even when total
coverage rises. Review intentional renames as a removal plus an addition.
Use the same checkout path to avoid noise from absolute diagnostic paths.

Use `migration.firstErrors` to rank the first strict diagnostic per blocked
module, then `migration.duplicates` to find shared source. Identical source
can resolve different imports, so every registered module is checked.
The `migration.review` list counts modules containing selected syntax or
unverified named API accesses anywhere in the syntax tree. Each module's
`findings` includes one-based source coordinates. These are review hints.
A syntax pattern can be supported in one context and rejected in another.
The rankings count bundled projects only.

The compiler now translates branch-local mutable scalars, guarded assignments
and indexed scratch writes before an exhaustive result assignment. Four
unchanged look helpers use this form. The migration suite compares all four
quaternion components with QuickJS for 240 directions and up-vector pairs
and rejects writes outside the branch. No conversion edits the game files.

The migration checkpoint checked 548 public symbols, 369 registered operations
and 17 callbacks. Of 70 registered modules across 26 bundled projects, 26
compiled. Ten came from Delivery, four were shared modules in Core Scramble,
Menu Workshop, UI Showcase and Vehicle V2 Workshop, and three were the Beacon
Grove pause and patrol classes and 2D Traversal controls. Audio Lab maths and the
Sprite Animation Workshop platform add two. Hair and Fur Lab contributes its
showcase. Graffiti Workshop, Particle V2 Lab, Physics Stress Lab and
Renderer V2 Lab contribute the four look helpers. Connected Workshop and
Core Scramble contribute two camera helpers returning position and rotation.
These use a list of scalar locals assigned in each arm of an exhaustive
if/else tree. The compiler rejects missing assignments and reads before
initialization. Delivery and Hair and Fur Lab both compile as complete
projects. Temporary replay projects are excluded from the scan.

Four platform controllers now reach `let desired,change` in fixedUpdate. Two
water scripts still require class helpers and two player controllers import
the unsupported console service.

| Entry point | Current boundary |
|---|---|
| Strict Linux desktop export | Compiled classes, restricted start, fixedUpdate, restore, onSignal and onCollisionEnter. Delivery and Hair and Fur Lab have link audits and mixed replays. |
| Host exporter and ordinary player | The exporter still uses QuickJS. The mixed player remains the reference for existing games. |
| Editor Play and script reload | [Native Play and incremental compilation](compiled-projects.md#play-in-the-editor) use the object profile on prepared Linux builds. In-place script reload and instruction debugging remain in the mixed editor. |
| UI, presentation and variable updates | Limited uiUpdate, onUI and destroy. Variable and presentation updates can coexist with UI callbacks. |
| Android and Web | No native project export proof. Repeat lifecycle and binding checks on each target. |

## Migration sequence

1. Project builds now select registered classes and their shared
   scalar helpers. Test additions, removals, same-name classes and
   unregistered imports with `node tests/NativeProjectTests.mjs BUILD`
   through the storage guard.
2. Inspect registered modules with
   `python3 tools/workspace_storage.py run -- node scripts/compile_judasjs.mjs "$PROJECT" "$B/coverage.json" --coverage "$B/judas_export"`.
   Read the blocked count and first diagnostic per blocked file. A scan
   does not run the project. Strict compilation still rejects unsupported code.
   Delivery accepts 10/10 scripts. Carnage accepts 4/6
   (yard, layout, fleet and contact). The vehicle driver reaches
   chassis.powertrain at vehicle-driver.js:40:17. Workshop stops at the
   profiler service import. The reconstructed Threshold project
   accepts 1/22 (math.js). Shared services, UI and richer mutable objects
   remain open. Run
   `node tests/NativeDataTests.mjs BUILD [CARNAGE_SCRIPT_DIRECTORY]`
   through the storage guard to compare generated tables and lookups.
   The local game input covered 617 records and 9,651 nodes.
3. Replay Carnage and an independent game. Preserve the original Threshold
   archive at `HDD/Archives/ClaudeJudasPortal/export/Threshold` and baseline
   a separate copy before conversion. Compare portal traversal, CANTOR
   dialogue by scene and chamber transitions. Record unsupported code
   without rewriting the game to fit the compiler.
4. Use the same compiler, manifest and diagnostics in Editor Play. Keep
   mixed support during migration. Retire QuickJS only after runtime,
   exporter, metadata and editor paths have replacements and independent
   project replays pass with audited VM-free builds.

### Threshold baseline before native conversion

The original SSD export and the reconstructed project stayed unchanged.
A disposable reconstruction exported 293 assets and 25 scenes after
removing only retired metadata. The exporter initially rejected
`legacy-gameplay "false"`, old fluid settings, `body.pickable false`
and `body.terrain ""`. The fluid settings were scale 13, drag rate 2,
update rate 30 and zero body cavities. No game scripts were edited.

The first 150-frame capture ended under the title card and had unequal
drawable sizes. The replacement runs used both packaged executables in
OpenGL at 1024×768 on the GTX 970, driver 580.196.07. Both used QuickJS.
The input was 390 frames at 1/60 s, entity 11, move_y 1 from frame 220
through 360. Player telemetry matched throughout Test 00. Object 2
(harness index) differed by up to 0.000007 in position and 0.000507 in
velocity per component. The opening subtitle matched. RGB captures
differed by 9 pixels at frame 200 and 7 at frame 380. This short run ended before portal traversal.

Local evidence is under `build/carnage23/classes` in `old-route.*`,
`rebuilt-route.*`, the intake and chamber PNG pairs and `threshold.hash`.
The matched player hashes are the last two entries in that file.

### Threshold portal and chamber regression

Use separate scratch exports. Replace `@OUTPUT@` in
`tests/ThresholdTraversal.txt` with a separate absolute evidence directory
per run. Set JUDAS_TEST_SCRIPT to the resulting path, XDG_DATA_HOME to
isolated storage, JUDAS_GRAPHICS to opengl and JUDAS_WINDOW_SIZE to
1024x768. Run each packaged judas from its own directory, capturing both
streams. Compare with `python3 tests/ThresholdTraversal.py OLD_LOG NEW_LOG`.

At engine base 086bea57 with the input changes, the SSD archive copy
and fresh mixed export matched all 960 player samples at logged precision.
The player crossed the preset gateway at frame 254, carried the cube to
the plate, entered the lift and appeared in Test 01 at 896. The screenshots
showed CANTOR's introduction, gateway cue and next chamber subtitle.
At frame 591 the cube orientation differed (35,331 changed pixels across
the image). The other five captures differed by 9–36 pixels each.
This comparison excludes prop parity, spoken audio and VM-free execution.
Local logs, hashes and captures are in `build/carnage23/service` under
`old.log`, `travel.log`, `old.hash`, `portal.hash` and the PNG pairs.
