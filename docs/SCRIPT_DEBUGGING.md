# JudasJS debugging and deliberate reload

[API index](JUDASJS.md) · [Lifecycle](judasjs/lifecycle.md) · [State/lifetime](judasjs/scenes-state.md) · [Lab](../projects/developer_lab/README.md)

The [Linux source editor](judasjs/compiled-projects.md#play-in-the-editor)
supports breakpoints, stepping, inspection and deliberate live reload on compiled
JudasJS.
Fixed game exports omit source debugger probes and the module loader.

## Start debugging

1. Open the project in Judas Editor.
2. Choose **Window → Scripting → JudasJS developer tools** and select a
   **Project script**. For an attached script, you can also use **Edit script**
   or **Edit shared script** in the Inspector.
3. Expand **Debugger and reload options** and enable **Attach debugger (Play)**.
   In the source pane, set the one-based **Line**, then **Toggle breakpoint**.
   Enable debugging before Play to catch initialization. Native attachment
   also works after loading.
4. Play. A source breakpoint suspends the current JS/C call stack and the world.
5. Use **Continue (F5)**, **Step into (F11)**, **Step over (F10)**, **Step out**, or
   **Stop Play**. Select a stack frame to inspect its arguments, compiled locals,
   captured bindings and object data.

Native Play maps the actual generated C++ to one-based source positions.
A line breakpoint stops before a mapped project statement or call on that
line. A new helper invocation can stop again on the same line. Internal `judas` wrapper
locations are skipped. Imported project modules can have their own breakpoints.
Breakpoint edits made while stopped apply before execution resumes. Breakpoints
are editor-session settings, not saved game/project content.
Break next stops at the next observable project source boundary, including module
initialization or construction when applicable.

Optimized/non-executable lines may have no matching instruction. Use an executable
statement on its own line; the source pane shows the actual stopped line/column.
There is no automatic breakpoint relocation or claim that every selected line is
bound. Multiple statements and loops on one line are not independently steppable.
In native Play, `debugger;` pauses when attached. **Break on exceptions**
stops once when an exception crosses a generated function or catch boundary,
including caught exceptions. Continue lets the original handler run. Engine
budget limits and cancellation bypass script catches.

### What inspection means

Snapshots expose at most 32 project frames, 256 compiled bindings per frame,
512 value nodes overall, three object levels, 32 own properties per object and
truncated string previews. Native inspection takes one named binding from
each frame in turn before expanding objects one level at a time. A large
controller can have a partial preview while its method arguments and caller
locals remain visible. If the bindings alone fill the budget, there is no
room for object details. Compiled lexical bindings may include shadowed or
out-of-scope/uninitialized entries; these are not a reconstructed lexical evaluator.
Closures are included, but native stack frames and private object internals are not.

Getters, setters, proxies and object coercion are not executed to render values.
Object prototypes are not traversed. A function is displayed as a function, not
called. There is deliberately no arbitrary expression evaluation or variable
mutation. The inspector is a trusted-development tool, not a security sandbox.

Native stops read the embedded module bytes, including on late attachment.
An 8 MiB copy budget per stop bounds the source pane. The debugger names the
nearest lexical slots and skips imported getters. Step into the imported
function to see its own bindings. Lowered generators can expose compiler
temporaries. The stopped view uses the loaded
snapshot when available. The separate editor buffer retains unsaved work.

### Pause correctness

The stopped UI pumps only window/input and its own ImGui rendering. It does not
advance physics, scripts, signals, scene replacement, saves or streaming publication.
Pending input is discarded on resume and the editor resets its wall clock so a
long stop cannot create fixed-step catch-up. Cancellation unwinds the current
callback through the existing fault boundary, then Stop discards the runtime.
Whole-session Stop/shutdown disables debug stops before destroy callbacks.
Already-issued game side effects are not rolled back. Existing audio voices may
continue playing; pausing a debugger is not a game-authored audio-pause policy.

## Deliberate edit and reload

The source pane can **Edit source**, explicitly **Save source**, discard edits,
or read fresh disk content. Saving uses an owned staging file and the existing
platform replacement primitive. A changed disk buffer is rejected before replacing
it; read-only/mod-owned records cannot be edited here. Back up important source
or use version control; this is not a full external IDE or a source-history system.
Source files remain ordinary `.js` files; an external editor works equally well.

**Check sources** and **Check project scripts** compile and link without
executing project code. Native Play checks the registered graph and reports
the first failing dependency. Inspector metadata evaluation is separate and
does execute modules without a live world.

**Reload scripts** schedules the change between callbacks. Close any network
session first. Finish pending saves and scene operations before reloading.

1. Native Play snapshots the saved modules and builds changed units in the
   background. The old game continues to run. A second edit during compilation
   rejects the stale candidate.
2. With **Keep JSON state**, validate each live instance's bounded JSON
   `state` at publication time, including ticks played during compilation.
3. Run the old nonfaulted `destroy` callbacks and retire slot-owned signals,
   streaming requests and UI through ordinary lifecycle cleanup.
4. Install the new image and fresh module scope. Constructors and `start` execute anew, with the
   optional JSON state assigned before `start`. `restored` is false; this is not
   save restoration and does not call `restore` instead of `start`.

Syntax, import and requested state-preservation failures reject before teardown.
Runtime module/constructor/start failures after the boundary use normal isolated
fault diagnostics; arbitrary game side effects cannot be transactionally undone.
Faulted instances cannot preserve their state: fix the source and uncheck **Keep
JSON state** for an explicit fresh reload. Fresh reload resets all instance states,
including healthy ones, while retaining the physical world. Normal faulted-instance destruction
policy is unchanged. There is no migration of closure values, module globals,
subscriptions, UI handles or arbitrary object graphs. Rebind them in `start`.
One-shot prefab `initialState` payloads are not replayed: constructors must tolerate
reconstruction, or use full scene reload for a clean construction pass.
The world, physical bodies and session service are retained; `destroy`/`start` may
intentionally change them. Reload does not reconstruct destroyed/spawned entities.
Use normal scene reload when a full clean game state is wanted.

After a script-session reload, modern and legacy save publication is rejected with
an instruction to **Stop and Play**. The original world's baseline fingerprint
must not certify a different script version. Existing saves, snapshots and
ordinary game/scene loading otherwise retain their contracts.

## Actionable diagnostics

### Check a full-world save before playing

Save your source, open **Scripting** and choose **Check project scripts**.
Under **Full-world save warnings**, **Open source** takes you to the setup
line. For example, a HUD handle assigned in `start()` and dereferenced in
`update()` may be missing on the first frame after loading. Move the lookup
into a helper shared by `start()` and `restore()`. Leave score resets and
initial spawns in `start()`. See the [load example](judasjs/saves.md#load-aware-lifecycle).

Native Play, successful script reloads and desktop export also report this
advice. The checker uses the saved modules, including ones outside the open
scene. It looks for temporary fields and common setup such as UI loading,
signal subscriptions and shared objects that cache entity handles. It follows
simple inheritance, method calls and guards. It can miss dynamic calls or
conditional writes, and intentional fresh-game behaviour can trigger it.
It never runs gameplay to decide. Projects with saves off or progress only
skip these messages.

After fixing the source, check again. Stop and Play, write a fresh slot,
restart and exercise the first action that needs the handle. A script reload
alone does not test disk restore.

### Runtime failures

The developer panel presents runtime errors with asset/source stack, entity ID,
slot and lifecycle callback, plus an **Open** action. It also shows the latest 256
console messages (each bounded to 4096 bytes) while tools are attached. Messages
still go to normal stdout. Runtime exceptions continue to fault only their own
instance. Infinite loops retain the existing interrupt budget; debugging does not
increase it. Native locations use one-based JudasJS source lines and columns.

If a callback fails after loading a save, the diagnostic also tells you when
the instance loaded without a callable `restore()`. The original exception
and source stack come first. Check the failing line before
changing the script. A script can run correctly without a restore handler.

### CI and external editors

```sh
build/judas_script_check projects/developer_lab/developer_lab.judasproj
```

Exit 0 means registered modules compile and link and the scanned catalog has
no errors. Source advice appears on stderr as `file:line:column: warning [restore]`
without blocking Play or export or changing the exit code. Exit 1 reports
source or catalog errors. Exit 2 indicates an invalid invocation or project.
The checker runs no project code and writes no sidecars. Check an enabled mod
session separately against its effective project.

## Costs, portability and limits

This first implementation is integrated with Judas Editor, not DAP, CDP or an IDE
remote-debug protocol. IDE completion still comes from [judas.d.ts](judas.d.ts).
There are no conditional breakpoints, expression watches,
automatic hot reload, live-object migration or native C++ stepping. Use ordinary
runtime diagnostics and native tools for native failures. Linux automated checks
and human acceptance are recorded separately; Windows/Android script-debugging are unvalidated.
