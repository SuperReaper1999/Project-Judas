# Native JudasJS worker-kernel prototype

This is an opt-in Linux headless proof, not a scripting API available in the
Editor or exported games yet. Ordinary callbacks, engine services, module
globals and gameplay object access stay on their existing owning thread.

## Reproduce

From the engine checkout, use Node.js, the pinned TypeScript parser and a
C++17 compiler, as in the [native compiler setup](compiled-projects.md).

```sh
python3 tools/workspace_storage.py run -- node tests/NativeWorkerBatchTests.mjs
```

The test passes an authored JavaScript function to
`scripts/compile_judasjs.mjs INPUT OUTPUT --worker-kernel`. This new, explicit
mode reuses the native buffer emitter rather than adding a runtime evaluator.
It admits exactly one synchronous export operating on one private
`Int32Array`-shaped row. The checked numeric subset declines imports, global
state, engine services, dynamic calls, and async functions. Bounds errors,
non-finite results and exhausted loop budgets are batch faults, not general
JavaScript execution.

The owner supplies a bounded immutable numeric snapshot. The existing
`JobSystem::ParallelFor` lets the owner and workers evaluate distinct rows.
Each invocation works on a private row copy; it cannot see a script Context,
engine handle or another row. It stages one scalar result at its input index.
After the join the owner receives the full result in that order, or the
lowest-index failure, with no partial result published. One lane is the serial
control using the same generated code. The prototype caps batches at 4,096
rows, 64 integers per row and 4,096 loop steps per invocation.

The test compares every output against the original JS in Node and against
serial output, records concurrent worker intervals and sampled CPUs, and
checks mutation isolation, fault ordering and compile-time rejections.
The probe needs multiple available CPUs to serve as concurrency evidence.
It is not a benchmark, and no gameplay, FPS, save/reload or browser/Android
claim follows from its result.

Next, wire one real bounded workload to this shape at an owning-thread
snapshot/publish boundary. Compare actual gameplay in serial and in workers
with deterministic state, limits, cancellation and save/reload checks.
Keep serial behaviour default until whole-frame measurements at 720p and
1080p justify enabling it.
