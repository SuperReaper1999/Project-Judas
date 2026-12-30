# Explain a slow frame

Start with the wall-time display. Reproduce one slow interval with profiling and inspect the enclosing scopes. Compare against a second run with capture off. Pair GPU samples by the frame that generated them. Loader waits, frame caps and presentation can all affect the wall interval.

## In-game frame rate

In the 2.7 development editor, choose **Play → Show FPS and frame time**.
You can change it before or during Play. If the game owns the mouse, press
**Shift+F1** first. Look in the top-right corner of **Game**. The same
setting applies to the next **Run project** in this editor session.

For a standalone Linux game, launch with `./judas --show-fps`. From a
development build, use `judas --show-fps path/to/game.judasproj`.
Omit the flag to start without the display. It defaults to off, uses no
game keys and adds nothing to the project's HUD, preferences or saves.

The first completed presentation starts the clock. About every half second,
the counter divides the number of presentation intervals by elapsed wall
time for FPS and shows the mean interval in milliseconds. This includes
waits, VSync and frame caps. Editor readings include the editor's own work.
When a game pauses, the counter measures the frames still being presented.
Changing pause state, hiding Game, resizing, suspending or switching graphics
backend starts a fresh sample. The reading does not measure physics ticks,
GPU work alone or monitor scanout. Use the profiler for individual hitches.

## Getting started

Open a project in `judas_editor`, then choose **Window → Debug → Profiler**.
Toggle **Collect** to start or stop recording. Opening or closing the panel
leaves this setting unchanged. **Freeze capture**
stops recording while the game continues. Disable **Follow latest**, select a
history frame or spike, inspect its hierarchy/counters/GPU passes, then resume.
In Play, press **F8** (or enable **Inspect live Play**) to release the cursor for
profiler controls without pausing simulation. F8 again restores game capture;
closing the profiler also restores the ordinary capture policy. Project capture
intent is preserved; normal editor input claims suppress gameplay over panels.
**Startup** selects retained first-use work. **Clear** discards recordings;
**Export JSON** writes the bounded snapshot to the editable path (initially
`/tmp/judas-profile.json`). Stop keeps recordings and marks lifecycle boundaries.

Standalone and exported games default to collection **off**. Opt in before launch:

```sh
JUDAS_PROFILE=1 JUDAS_PROFILE_OUTPUT=/tmp/range-profile.json /path/to/package/judas
```

The report is written on normal application teardown. No automatic writes into
project/package assets or protected evidence. `JUDAS_PROFILE_SCRIPTS=0` removes
per-asset attribution and the individual `Script lifecycle callback` timers.
Script phase totals and callback counters remain available. Set
`JUDAS_PROFILE_SCRIPTS=1` to see individual dispatches, including lookups
for slots that have no matching method. Use the same setting on both sides
of a comparison. `JUDAS_PROFILE_SPIKE_MS=40` changes the diagnostic spike
threshold. Neither changes the simulation. CPU capture also works without GL.

Compiled lifecycle phases use the `JudasJS` prefix, including `JudasJS update`
and `JudasJS fixedUpdate`. Older recordings use `JavaScript` for those same
phases. Phase totals include callback dispatch and synchronous engine calls.

## Automatic hitch recording

To save the first slow frame and its neighbours without having to stop
play, choose a writable JSON path before launching the game.

```sh
JUDAS_HITCH_OUTPUT="$HOME/judas-hitch.json" ./Play.sh
```

This arms the profiler even without `JUDAS_PROFILE=1`. It defaults to scope
depth 4 and disables per-asset script attribution for this recording mode.
The normal depth and script environment settings override those defaults.
Leave `JUDAS_HITCH_OUTPUT` unset for normal operation. Use a fresh file name
per launch. A hit replaces that file and a clean run leaves it untouched.
Choose a separate path for `JUDAS_PROFILE_OUTPUT` if using both.

- After 120 consecutive eligible frames, an interval strictly above 16.67 ms
  triggers one report per run. Set `JUDAS_HITCH_MS=8.33` for a 120 FPS
  investigation. Valid budgets are 0.001 through 60000 ms. Allow for
  intentional frame caps and VSync when choosing the threshold.
- Startup, paused, editor edit, scripted service waits and incomplete frames
  reset warmup. Clearing the profiler discards any pending window.
- The top-level `hitch.frame` identifies the slow frame. Its start-to-start
  duration is `hitch.interval_ns`, also recorded on the following frame.
  Compare with `hitch.budget_ns`. A final frame without a next start cannot
  trigger. This measurement includes waits between frames.
- The JSON uses the ordinary profiler frame schema. Inspect 16 preceding
  frames, the trigger and 16 following frames. Four more frames allow delayed
  GPU timestamps to arrive. Normal shutdown saves whatever is available
  after a trigger. Check pending flags and diagnostics before attribution.
- The main thread copies the bounded window once. A background thread writes
  it and normal shutdown waits for completion. Further hitches do not replace
  the first one. Collection continues until disabled or the run ends.
  Profiling and saving can affect timings. Compare against an unarmed run.

## Reading time correctly

- **Interval:** time between successive captured outer-loop starts. First sample
  and the first after a capture toggle have no interval (0).
- **Outer work:** start/end of the actual standalone/editor iteration, including
  input, resource pump, Play/edit work, UI and swap. Nested Play has no second frame.
- **Wait:** union of main-thread intervals explicitly marked waiting, principally
  buffer swap. Worker queue waits belong to their independent lanes.
- **Unattributed:** outer elapsed minus the union of recorded main root scopes;
  not reassigned to a fictional subsystem. Saturated/incomplete frames are flagged.
- **Collection cost:** draining/aggregating/saving the frame after its end boundary;
  shown separately and included in the next start-to-start interval.
- **Inclusive/exclusive:** elapsed time on that thread, including/excluding nested
  recorded children. Hierarchy identity includes the parent path. Repeated calls
  aggregate count and duration. Percentages divide by selected outer elapsed;
  nested and worker percentages overlap and must not be added.
- The graph/statistics cover at most **120 completed frames**. Latest/mean/median/
  lower empirical p95/max use outer elapsed, including waits; UI refresh is 4 Hz.
  A scope tooltip reports duration/call and duration/retained frame (absent = 0).
  Workers appear in their completion frame, with original frame and absolute
  steady timestamps; cross-frame job time is not clipped into main-thread time.
- Fixed records have monotonic step IDs, actual elapsed and simulation dt. Frames
  can have zero/multiple steps. Accumulator, pause, cap and discarded backlog
  report the existing policy rather than changing it. Counters absent in a frame
  mean **no observation**, not a current zero-body world.

## Coverage

Native RAII scopes cover real boundaries: script lifecycle/update/fixed/UI/contact/
presentation and optional bounded script-asset attribution; CharacterMotor;
rigid broadphase, contacts, contact/joint solver and proxy refresh; navigation
queries/obstacles/avoidance; animation sampling/mixing/resolution/skin matrices;
ragdoll physics-to-pose; visual particles; main-thread audio; resource IO/decode
worker lanes, installation, pump/budget eviction and shutdown; shadows,
secondary/main cameras, editor viewport/camera, culling/submission, particles, UI
and liquid presentation.

Grid Water counters distinguish geometry preparation, physical transport,
pressure, air accounting, coupling and visual reconstruction. They are separate
from Basic Water and do not imply per-subsystem frame allowances.


Audio backend callbacks are deliberately not instrumented: the collector has
registration/clock machinery not certified for that real-time callback.
The legacy specialized diagnostics remain in a labelled collapsible section.

The editor reports **Editor hierarchy** CPU time plus matched and submitted
row counts. A large list normally submits only the visible rows.
**Editor Play startup** covers construction of a Play session and includes
**Editor Play model preflight**, which counts the unique model archives checked
in that request. The startup scope ends before the first rendered Play frame.

### physics stages and work counters

Physics now separates kinematic publication, predicted reach/wake, velocity
integration, candidate generation, contact row preparation, contact-history
publication and endpoint contact publication. Candidate generation may run more
than once in a step; root-query/overlapping-leaf/pass counters cover those passes.
The old `StepStats.broadphaseMilliseconds` retains its existing definition, which
includes final proxy/publication work and excludes the early prediction pass.
Use the hierarchy to attribute those operations rather than adding that legacy
field to nested scope times.

Sleep graph counters expose current islands/edges and retained scratch capacity.
Joint preparation has aggregate elapsed/call counters, including impact events;
it measures `JointSolver::Prepare`, excluding construction of its input vector
(covered by the enclosing stage). It never emits a scope per joint or impact
island. `Latest` counters describe the
last native step in a frame; `Sum` counters accumulate substeps. A coupled
macro-step's final contact publication follows its last native-step diagnostics,
so that final scoped work is not included in the preceding step counters.
Cooked collision counters report visited BVH nodes, triangles and convex tests
within the rigid step. They do not include independent caller queries outside it.
`Physics CCD search inclusive ms`, `Physics CCD geometry inclusive ms` and
`Physics impact solve ms` are aggregate counters, with constant
storage per world. Timers run only during active collection. Recursive searches
do not double-count their own category; geometry includes work inside searches
and contact-island discovery, so these categories **overlap**. Do not sum them.
This avoids emitting one scope event per contact/search predicate. The aggregate
geometry-call counter counts nested calls; it is work, not unique body pairs.

The live-slowdown follow-up adds these bounded observations (its impact
observation publication timer belonged to the removed MK1 pipeline):

- `Physics initial geometry worker lanes`: configured/used batch contexts,
  including the caller; zero when no joined batch was selected.
- `Physics parallel initial manifolds`: eligible indexed output count, not a
  count of actual contacts or proof that a worker executed.
- `Physics initial worker completed manifolds`: outputs genuinely computed on
  worker lanes. The caller may claim most ranges while workers are busy elsewhere.
- `Physics initial geometry scratch bytes`: retained output capacity; this is
  named scratch storage, not process RSS or every worker allocation.
- `Physics geometry predicates`, `Physics geometry exact fallbacks`,
  `Physics geometry unresolved`, `Physics geometry numeric gap fallbacks`: latest
  native-step robust geometry observations, with joined-worker TLS deltas merged
  after completion and the caller counted only once.

`Physics initial geometry worker batch` scopes run on the participating thread
lanes. Their summed durations are aggregate CPU work; they overlap the owner's
joined initial-contact phase. The normal batch limit is four contexts including
the caller, with 256–16,384 eligible primitive pairs; fallback is serial. These
measurements do not imply parallel event scheduling or contact/constraint solving.

These diagnostics do not change solver iterations, physical thresholds, wake
semantics or scheduling. The [physics-scaling scaling report](PHYSICS_SCALING.md) explains
the separate owner-thread allocation probe used by its benchmark; ordinary profiler
capture is not a general-purpose heap-allocation tracer.

## GPU and memory

Renderer owns a fixed pool of **128 timestamp pairs** (256 GL queries), created
only when capture is enabled with a context. End timestamps are polled for
availability; older completed pairs are then read. No profiling `glFinish`,
synchronous frame readback or current-frame result request. Timestamp pairs allow
nested coarse passes. Frame/pass/camera identity travels with delayed results.
Camera identity is 0 for the main/editor view, the authored camera entity ID for
secondary views, and the light-slot index for shadow passes.
Pending results export as `null`, unavailable as a reason; never CPU substitution.
Frozen recordings do not accept arriving results. Pool saturation/expired results
increment GPU drops. Driver/GPU scheduling can influence elapsed GPU intervals;
GPU time, CPU submission and CPU waiting are not additive frame components.

Profiler reserved bytes estimate bounded CPU object/vector capacity, excluding
consumer copies, allocator bookkeeping and GL driver memory. Resource resident/
budget values estimate owned asset bytes, **not measured VRAM**. Linux process
RSS and virtual bytes are independent `/proc/self/statm` observations at 1 Hz.

## Bounds and lifetime

Process-owned service; records contain owned names/IDs/values, no live world pointers.
32 thread lanes, 2,048 labels, 4,096 hierarchy nodes, depth 64, 4,096 completion
events/lane; 2,048 scope records, 256 counters, 64 fixed records and 64 GPU records/
frame. History 120, retained spikes 8, startup 1. JS caches 128 custom labels/VM.
IDs remain registered for process lifetime; Clear does not reclaim label identity.
After registration/warmup, ordinary native scope recording allocates no heap and
uses no shared lock. First label/hierarchy/thread registration has a slower path.
Frame draining and UI/report construction are separate diagnostic work.

Overflow/exhaustion/truncation/incomplete/GPU-drop counters are cumulative for the
process, not silently reset by Clear. Capture toggles/clear invalidate recording
epochs; scopes straddling them are omitted and counted incomplete. Thread teardown
closes its lane without retaining references. Cross-boundary frames are marked.
Freeze affects diagnostics only. It does not synchronize/stop simulation workers.

## Script instrumentation and verification

See [JudasJS profiling](judasjs/profiling.md) and the
[executed example](judasjs/examples/profiling.js). Public API remains two methods.

Focused profiler native/script/application contracts exercise actual integration;
see the selected entries in `tools/validation/suites.json`. Whole-application
measurements follow [the performance policy](WHOLE_ENGINE_PERFORMANCE.md).

## Native GPU diagnostics

Opt in for a diagnostic run with JUDAS_GPU_DIAGNOSTICS=1, for example:

  JUDAS_GPU_DIAGNOSTICS=1 JUDAS_WORLD_STATE=none ./build/judas project.judasproj

The runtime and editor share the EngineHost implementation. Setting this variable
installs a native KHR_debug callback when the existing GL context supports it.
It does not request a debug context, force synchronous debug output, record every
GL call, or add glFinish/per-draw glGetError calls. Default-off runs make no extra
GL diagnostic calls. Android/browser builds report that this native callback is
unavailable if the variable is explicitly enabled; their backends are unchanged.

Output goes to stderr with a [GPU] prefix:
- Startup vendor, renderer, version and context flags.
- High/medium-severity and API-error messages, including source/type/severity/id.
- Performance notices and notification messages are filtered out.
- Output is capped at256 messages per process and1024 payload bytes per message;
  one suppression marker announces reaching the cap. A new process resets it.
- Where robustness extensions expose a reset query, the existing resource-pump
  boundary checks it once and reports changed nonzero reset status. The startup
  line records the context's reset-notification strategy. A non-robust or
  no-notification context cannot be assumed to report driver resets reliably.

Callbacks are asynchronous and never dereference the host. They retain only an
opaque integer context tag, so late driver callback execution cannot access freed
host state. The callback is detached before context destruction. Resource and
renderer teardown remain within the callback's logging window.

This is evidence collection, not a crash fix or a promise of an exact failing GL
call. Drivers may omit diagnostics from ordinary non-debug contexts, catastrophic
GPU failures may prevent delivery, and enabling diagnostics can still affect
timing. Preserve the OS/driver journal and coredump alongside application stderr.
For a user service, journalctl --user -u SERVICE retains the application's stderr;
the kernel journal may independently record NVIDIA Xid or reset events.

Focused native controls are in tests/GpuDiagnosticsTests.cpp. Run separate
processes with off, on, and optionally flood arguments. The positive controls
inject synthetic debug messages (id778901), intentionally call one invalid GL
enum, exercise resource pumping/frames, and close/reopen a default host. Noise
markers778902/778903 must not appear in callback output. The flood control emits
270 synthetic messages to verify the cap. These deliberate messages are test
inputs, not genuine driver or engine failures. Unsupported KHR_debug returns77
instead of pretending to test the callback.
