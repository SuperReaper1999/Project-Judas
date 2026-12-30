# Measure a playable frame

Pick a reproducible route and a control. Record actual foreground drawable size, active renderer, cap, swap interval and exact executable. Separate startup, restoration and steady intervals. Inspect the rendered scene and count the work performed. Use [the stress fixtures](../tools/benchmarks/stress/README.md) for combined cases.

## Measurement contract

Reference goals are 120 FPS / 8.33 ms, 60 FPS / 16.67 ms minimum in a declared
workload, and a 5 ms combined-engine critical-path stretch goal. These are whole-
engine goals, not separate allowances for every subsystem or arbitrary-scene promises.

Record executable SHA/build identity, source and frozen input hashes; CPU/GPU/driver,
resolution, viewport policy, VSync/cap, selected graphics/particle/light policies;
p50/p95/p99/max, exceptional sequences and sample counts; process RSS and GPU
accounting; fixed steps, incoming clipping, discarded backlog and catch-up caps.
Loading, warmup, steady gameplay, exceptional impacts and editor overhead stay separate.

CPU and GPU overlap. Nested scopes overlap their parent. Neither their sums nor
summed worker CPU times are frame latency. GL-call elapsed time includes driver
waits and is not GPU execution duration. Queue-inclusive completion differs from
submission throughput. Capture/PNG/diagnostic observation costs must remain visible.
Detailed profiler truncation makes attribution incomplete; a lower-depth capture
can answer a bounded question but cannot erase a larger profiler-off hitch.

Do not lower fidelity, discard time, move a camera off-map, background an app or
change content to obtain a pass. Inspect actual images, live actor/particle counts,
contacts/support and terrain revisions. Preserve failed measurements and explain
whether they are invalid observers, real regressions or unassigned hitches.

## Reproducible workload preparation

Run from a clean source checkout using a matching build. Reuse a valid build and
one bounded current campaign; [the storage guard](WORKSPACE_STORAGE.md) never deletes
outputs automatically. Never run benchmarks beside compilation or another game.

```sh
python3 tools/workspace_storage.py run -- cmake --build build \
  --target judas_whole_engine_benchmark judas_present_capture judas_terrain_author judas_scene_author -j2
python3 tools/benchmarks/prepare_workloads.py --revision HEAD \
  --out .cache/current-performance/inputs \
  --large-terrain-tool build/judas_terrain_author --scene-tool build/judas_scene_author
python3 tools/benchmarks/run_matrix.py --baseline /path/to/reference-benchmark \
  --candidate build/judas_whole_engine_benchmark \
  --workloads .cache/current-performance/inputs --out .cache/current-performance/comparison \
  --cases animation animation-ik combined --seconds 20 --repeats 3 \
  --resolution 1280x720 --cap 0 --no-profile
```

Outputs must be new owned paths. Preparation reads the specified Git revision,
not local edits; `WORKLOADS.json` freezes exact content. Supply the terrain and
scene tools to generate the large/combined cases. The matrix freezes each
executable and its adjacent native Play compiler in a separate directory,
interleaves trials, checks workload identities/live outcomes and computes relative
p99 regression results. IK enforces its longer observation duration. The default
10% relative allowance is not an absolute latency or human-acceptance certificate.

Available cases include lightweight gameplay, Willow Town, populated rendering,
animation/IK, particles, Basic Water, terrain excavation/large traversal, vehicle/
fleet and combined terrain/32 supported actors/5,000 particles. Required-GPU content
must not silently become CPU content. Portable-policy controls use explicit expected
CPU particle outcomes. Private vehicle workloads require independently owned assets;
public source/SDKs do not depend on private downloads or old temporary directories.

For a single capture use `run_whole_engine.py --help`; include its workload manifest,
intended timestep/inputs and declared graphics policy. `report_capture.py` reports
outcomes and completion intervals. `compare_captures.py` compares matched captures.
`observe_editor.py` observes real Edit/Play through the existing presenter rather
than substituting an isolated render loop. Existing SDL harness inputs and
[the test harness](TEST_HARNESS.md) drive real applications.

## Attribution and comparison controls

Use `JUDAS_PROFILE_DEPTH` to keep a complete bounded trace. With profiling active,
`JUDAS_PROFILE_RENDER_DETAIL=1` aggregates colour/shadow material binding and GL
draw CPU elapsed/call counts. The benchmark's observation scope exposes snapshot/
JSON overhead. Counters report actual clock loss even with detailed profiling off.

`JUDAS_SHADOW_COALESCE=0`, `JUDAS_SHADOW_REUSE=0`, `JUDAS_RENDER_BATCHING=0` and
explicit light-list/graphics policies are diagnostic controls. Record them; do not
mix them between supposedly matched runs. Use one implementation per responsibility.

For a traversal control, `JUDAS_STATIC_VISIBILITY=0` restores the ordered
linear walk with the same final per-object culling and shadow cache. Normally
the runtime indexes stable rigid roots in scenes with at least 256 static
renderables. The index uses visual bounds independently of collision shapes.
Each colour view and each redrawn light chart queries its own frustum.
Cache snapshots use the union of that view's light frusta, so an off-camera
caster can still affect an on-camera receiver. Unknown or changing geometry
stays on the ordinary path. Network interpolation, visual streaming and
disabled culling bypass this index. See the [pass counters](TEST_HARNESS.md).

Measure startup separately. Dense non-streaming worlds defer hidden discovery
draws while authored resources load. Their splash and upload pump continue,
and gameplay still waits for the normal discovery and readiness checks.
Report `JUDAS_RESOURCE_MODE` when using a blocking replay.

On Vulkan, set `JUDAS_VULKAN_TRACE=1` for attributed captures. Profiled
`frames.jsonl` rows include the present mode, image and global barrier counts,
pipeline creation, acquire and present API durations, and time spent throttling
outstanding frames. These are CPU-side diagnostics. Correlate them with the
same frame's GPU timestamps before assigning a stall to presentation. Compare
against a lean run with tracing disabled to bound instrumentation overhead.

## Maintenance

Retain concise qualification receipts needed for current support decisions; raw
captures belong to the current bounded campaign and CI retention, not an ever-growing
tracked archive. Git records superseded experiments. When implementation or workload
changes, select affected cases plus a combined application regression, record new
identities, and revise the supported boundary honestly. A source-only documentation
change does not justify repeating an unchanged expensive performance campaign.

## Repeating the physical desktop baseline

Use a matching Release build and a frozen input directory prepared above.
Check each file against its manifest before starting. Replace a missing file
only from the pinned revision if the bytes match. Never overwrite a mismatch.
Select an actual hardware device and foreground window. Hold graphics policy,
camera and input constant. Use a fresh output name for every run.

```sh
B=build
w=.cache/current-performance/inputs
JUDAS_GRAPHICS=opengl JUDAS_GL_PROFILE=modern python3 tools/workspace_storage.py run -- \
  python3 -B tools/benchmarks/run_whole_engine.py --binary "$B/judas_whole_engine_benchmark" \
  --project "$w/combined/terrain_v2_workshop.judasproj" --workload-manifest "$w/WORKLOADS.json" \
  --out .cache/current-performance/gl-720-combined-1 --resolution 1280x720 \
  --warmup-seconds 2 --seconds 20 --cap 0 --no-profile
```

Repeat at 1920×1080 and with `JUDAS_GRAPHICS=vulkan`. Check the actual
drawable size, swap interval and renderer. Reject fallback or constrained
windows for a full-resolution comparison. Alternate order across three
repetitions. Compare elapsed frame percentiles, worst sequences, missed
budgets and time lost to the simulation cap. Use a separate instrumented
pass to investigate expensive intervals.
