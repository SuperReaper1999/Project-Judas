# Write gameplay with JudasJS

Begin with the [working script](judasjs/examples/first-project.js) and [attachment instructions](FIRST_PROJECT.md). Import public names from `judas`. The [inventory](judasjs/API_INVENTORY.md) maps each public symbol to its declaration and reference. The [cookbook](judasjs/cookbook.md) gives larger examples.

**Authoring on Linux** requires Node.js and the matching native toolchain. Editor Play and Export compile the project. The packaged desktop player runs without Node.js. Read the [compilation contract](judasjs/compiled-projects.md) before porting code that uses external packages, dynamic code generation or platform APIs.

## Find an API

Search the [API inventory](judasjs/API_INVENTORY.md) for a symbol and follow
its reference link. [Game settings and preferences](judasjs/settings.md)
covers video, audio and controls.

## Execution and ownership essentials

- Use `update` for frame-relative mouse input, `fixedUpdate` for authoritative
  movement and physics, `presentationUpdate` for cameras following
  `Entity.presentedTransform`, and `uiUpdate` for menus while gameplay is paused.
  See [phase ordering](judasjs/lifecycle.md#callbacks-and-order).
- Ordinary positions use the current local float simulation chart. Explicit
  `world.toAbsolute` / `toLocal` conversions use the double absolute origin.
  There is no universal world up. Gravity direction and support normal are distinct.
- Tags, collision layers and render layers have different purposes. Queries do not
  silently use gameplay tags or render visibility as collision policy.
- Returned objects are usually detached snapshots. Assign through documented
  setters/methods; mutating a copied result does not publish native state.
- Handles do not extend native lifetime. Reacquire after scene replacement, cold
  load or region retirement. [Lifetime rules](judasjs/scenes-state.md#safe-handle-rules)
  explain differences between Entity, Joint, UI and epoch-owned components.
- Run trusted scripts only. The native Linux desktop compiles JudasJS to C++
  for Play, Run Project and Export. It does not provide a security sandbox,
  Node, the browser DOM, npm packages, timers or general asynchronous callbacks.
  The internal `__judas` dispatcher is unsupported.
- Editor breakpoints, stepping, inspection and deliberate reload are described
  in [developer tools](SCRIPT_DEBUGGING.md). Source edits do not trigger automatic
  hot reload, and arbitrary closures/native handles are not reloadable save state.

Capabilities have explicit composition limits. Origin shifting, region suspension,
modern saves and online replication support different subsets; a method's existence
is not proof that every component combination is supported. Consult each subsystem
page and the [current qualification and issue guide](DEVELOPMENT_READINESS.md).

The [scripting catalogue](../src/scripting/Modules.json) owns native registration
and the embedded public wrapper fragments. Subsystem handlers live under
[src/scripting/modules](../src/scripting/modules), with existing UI, joint and AI
helpers retained behind their adapters. [ScriptSystem](../src/ScriptSystem.cpp)
coordinates the one runtime and lifecycle; [Scripting V2](judasjs/scripting-v2.md)
explains the extension workflow.
C++-only systems are not automatically scriptable.

[API inventory](judasjs/API_INVENTORY.md) and its
[machine manifest](judasjs/api-inventory.json) map runtime bindings to declarations
and reference pages, including explicitly limited dynamic checks.

For optional source/type verification from a clean checkout:

```sh
npm ci --prefix tools/verification
node scripts/check_judasjs_api.mjs
```

The checker validates the public surface, callable argument counts, selected
structured shapes and all cookbook types. `--runtime path/to/surface.json` also
compares a fresh runtime enumeration. This is not full behavioural certification;
[the cookbook](judasjs/cookbook.md) identifies runtime fixtures and limitations.
