# Whole-engine performance

Measure the actual application and its displayed content. Passing isolated kernels,
functional tests or relative regression gates does not qualify an empty scene,
all hardware or an absolute gameplay budget. The current
[development boundary](DEVELOPMENT_READINESS.md) distinguishes usable supported
features from stress/performance and device limits.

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

## Repeating the physical desktop baseline

Use one clean, pinned Experimental Release build with Vulkan enabled on the
Ryzen 5 5600 / GTX 970 desktop. Record the actual RAM, clocks, driver and
display mode. Use the guarded build command above only for missing or stale
targets. Keep the compiler and present observer beside the benchmark.
Close editors and other workloads. Use a fresh profile and the same display,
shadow and particle settings throughout. Disable VSync, caps, debug overlays,
validation and profiling. Reject software rendering or backend fallback.

Reuse the retained `WORKLOADS.json` inputs. The December 29 audit found
56 of 513 files absent under `.cache/platform-audit/workloads` and 5 of 18
under `.cache/ram3200-rebenchmark-94dccbdf/dense-input`. Before timing,
restore **only missing files** from the manifest's own `source_revision`
(`ca0d4371` and `94dccbdf` respectively). Match Git blobs under `projects/`
by SHA-256, including renamed copies. All missing hashes were found. Refuse
symlinks, paths outside the input root and conflicting bytes. Keep both
manifests unchanged. The runner verifies every file and the aggregate digest.

Run each case three times per cell, sequentially. Alternate backend order
between repeats. Use OpenGL and Vulkan at **both 1280×720 and 1920×1080**.
Example first trial from the repository root, with `B` set to the build directory:

```sh
w=.cache/platform-audit/workloads
JUDAS_GRAPHICS=opengl JUDAS_GL_PROFILE=modern python3 tools/workspace_storage.py run -- \
  python3 -B tools/benchmarks/run_whole_engine.py --binary "$B/judas_whole_engine_benchmark" \
  --project "$w/combined/terrain_v2_workshop.judasproj" --workload-manifest "$w/WORKLOADS.json" \
  --out .cache/jan02/opengl-1280x720-combined-1 --resolution 1280x720 \
  --warmup-seconds 2 --seconds 20 --cap 0 --no-profile
```

Use [the matrix case paths](../tools/benchmarks/run_matrix.py) for combined
and animation (20 s), animation-ik (45 s), populated-rendering, particles,
fleet (hold W with `--key key:W`) and terrain-excavation (pulse T with
`--pulse key:T`), the last four for 10 s each. Add
`water_v2_workshop/water_v2_workshop.judasproj` (10 s, `--pulse key:F`)
and `Scenes/room1024.judas` (20 s, dense input root and manifest).
Give each trial a fresh output name. Check storage between cells and retain
the 256 MiB per-capture limit.

Check `invocation.json`, `application/run.json`, end images and live telemetry
before continuing. Require the requested drawable, active foreground frames,
no script/resource failures, the combined case's 32 supported actors and
5,000 live particles, and real excavation, circulation and fleet movement.
Report the measurement contract above per trial and the median of trial p99s
per cell. Preserve hitches and invalid runs. Compare only matched captures.
The historical 720p OpenGL data cannot establish a Vulkan or 1080p regression.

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

## Current scoped baseline

The retained [qualification receipt](qualification/rendering.json) records all
18 matched trials and exact measured executable/input/device identities. The
baseline/current median per-trial p99 values were:

| Workload | Reference ms | Current ms | Worst current frame ms |
| --- | ---: | ---: | ---: |
| Animation | 11.302 | 9.747 | 13.452 |
| Animation and IK | 14.569 | 12.134 | 33.142 |
| Combined | 6.553 | 6.267 | 8.568 |

These captures preserved geometry, lights, simulation and all requested steps:
zero incoming clipping/discarded backlog/catch-up caps. The bounded change combines
compatible opaque shadow ranges instead of repeating per-part binds/draws. Full
shadow-depth/triangle equivalence covers modern and portable NVIDIA policy.
The animation workload has 129 characters; 16 independent IK actors submit
64 effector targets, not 129 IK solvers or 64 physical contacts.

A complete 5,154-frame shallow IK trace had no lost records/time, max 14.977 ms,
332.5 shadow draws/frame, about 0.518 ms GL draw CPU elapsed and 0.177 ms material
binding. Callback observation max was 0.411 ms. It does not explain or erase the
33.142 ms profiler-off hitch. An earlier incomplete 78 ms frame remains unattributed.
Animation/IK still miss the 120 FPS target. Severe dense vehicle/CCD/material
impacts and private-asset footprints retain content-dependent limits; those older
stress results are not converted into fresh measurements of this snapshot.

## Dense 3D district on Experimental

Early rejection cut street camera visits by 88% while preserving the
submitted geometry. Vulkan street met the 60 FPS budget on all 6,000
indexed frames. OpenGL street and both aerial views still missed it.

The moving-camera test used Linux with a Ryzen 5 5600, 16 GB RAM, GTX 970
4 GB, NVIDIA 580.196.07, OpenGL 4.6 and Vulkan 1.4.312. Four adjacent tiles
from World Map Pipeline supplied 6,246 individually submitted building
sections split by material and connectivity, 536 road, marking and bridge
sections in 96 m cells and 64 terrain patches. There were 435,048 source
triangles. The private inputs remain local.
The two clean GCC 15.2 Release exports had identical game content.

The original colour walk reached mesh frustum rejection after owner sampling,
resource lookup and material setup. The shadow snapshot visited every static
owner, and every dirty chart walked the list again. In the original 720p GL
street trace, median caster snapshot, shadow submission and opaque camera CPU
times were 9.04, 12.75 and 11.46 ms respectively. With the tree they were 1.20,
4.11 and 9.31 ms. A same-player linear control reproduced the work and images.
These inclusive attribution traces lost records during startup only. Timing
comparisons below use separate unprofiled runs.

### Frame measurements

Each process used the exported player, the [fixed harness](TEST_HARNESS.md),
a hidden SDL X11 window on Wayland, one tick per swap at 1/60 s, interval
zero, no cap, blocking resource loads, default graphics and batching, sun
shadows, no local lights or particles.
At both 1280×720 and 1920×1080 the `PRESENT_ALL` route ran 2,100 frames. Street
and aerial views began at frames 0 and 1,050. Street X advanced at 9 m/s.
The aerial view travelled diagonally at 10 m/s in X and −9 m/s in Z.
Each view used 48 warm-up frames, 1,000 samples and two excluded frames for
readback and settling. Of three fresh pairs, the second ran in reverse order.
Storage checks, per-frame logging and one-second GPU process sampling stayed
on. Percentiles are medians of per-trial nearest ranks.
Maxima and counts over 16.67 ms cover 3,000 frames per build and view.

| View | Original p50 / p95 / p99 / max (ms) | Indexed p50 / p95 / p99 / max (ms) | p99 change | Misses / 3,000 |
| --- | ---: | ---: | ---: | ---: |
| Vulkan 720p street | 24.93 / 27.14 / 29.90 / 51.71 | 7.84 / 8.64 / 9.76 / 12.86 | -67.4% | 3,000 → 0 |
| Vulkan 720p wide | 44.23 / 47.88 / 51.30 / 76.55 | 29.62 / 32.37 / 34.70 / 50.07 | -32.4% | 3,000 → 3,000 |
| Vulkan 1080p street | 24.42 / 26.51 / 29.42 / 49.44 | 7.71 / 8.82 / 9.80 / 13.32 | -66.7% | 3,000 → 0 |
| Vulkan 1080p wide | 44.16 / 47.52 / 49.85 / 73.61 | 30.00 / 32.49 / 34.75 / 49.54 | -30.3% | 3,000 → 3,000 |
| OpenGL 720p street | 35.64 / 39.33 / 41.30 / 53.87 | 16.29 / 18.82 / 20.27 / 35.30 | -50.9% | 3,000 → 1,404 |
| OpenGL 720p wide | 85.69 / 90.97 / 96.53 / 125.41 | 70.52 / 75.36 / 77.75 / 122.52 | -19.5% | 3,000 → 3,000 |
| OpenGL 1080p street | 35.30 / 38.70 / 41.42 / 68.26 | 16.02 / 18.13 / 19.73 / 23.24 | -52.4% | 3,000 → 1,081 |
| OpenGL 1080p wide | 84.99 / 90.00 / 94.57 / 128.56 | 70.45 / 76.46 / 79.51 / 121.93 | -15.9% | 3,000 → 3,000 |

Only Vulkan street met the 60 FPS p99 target. It still missed 8.33 ms at
p99. Indexed OpenGL street had runs of up to eight frames over 1/60 s at
720p and six at 1080p. Every wide OpenGL trial spent all 1,000 frames over
50 ms. The 720p peak sequence was 76.60, 82.34, 122.52, 77.23, 72.32 ms.
Its isolated peak remains unattributed. Indexed wide Vulkan had one frame
over 50 ms at 720p and none at 1080p.

| Per-process peaks (MiB) | RSS, original → indexed | Sampled framebuffer, original → indexed |
| --- | ---: | ---: |
| Vulkan 720p | 421 → 421 | 164 → 164 |
| Vulkan 1080p | 421 → 420 | 178 → 178 |
| OpenGL 720p | 445 → 445 | 138 → 138 |
| OpenGL 1080p | 445 → 444 | 152 → 152 |

### Traversal and submission

Mean work per frame was identical across sizes and APIs. Inputs below are
static visits in the linear path, verified with `JUDAS_STATIC_VISIBILITY=0`.
The original and indexed builds matched visible counts, submitted work and
shadow passes at every measured tick. Endpoint images matched byte for byte
within each pair. No time was clipped or discarded. No frame hit a catch-up cap.
The fixed route does not measure catch-up or physical display latency.

| Pass | Inputs → visits | Branches rejected | Leaf tests | Draws | Triangles |
| --- | ---: | ---: | ---: | ---: | ---: |
| Street camera | 6,846 → 835 | 452 | 979 | 1,657 | 109,082 |
| Street shadow redraws | 17,806 → 687 | 534 | 827 | 687 | 71,022 |
| Street caster snapshot | 6,846 → 834 | 317 | 932 | — | — |
| Wide camera | 6,846 → 5,453 | 86 | 5,497 | 10,841 | 525,915 |
| Wide shadow redraws | 19,436 → 0 | 27 | 0 | 0 | 0 |
| Wide caster snapshot | 6,846 → 0 | 14 | 0 | — | — |

At 845 m altitude the sun charts miss the ground on both builds. The tree
eliminates those empty walks. Wide camera setup itself got more expensive
as fewer samples carried over from shadows. The 720p GL wide opaque pass
grew from 75.08 to 81.83 ms in the linear/indexed control, with instance
submission alone still about 70 ms. Vulkan spent about 23 ms in that same
submission scope. Most small opaque meshes contribute a depth and a colour
draw.

### Follow-up experiments

An offline two-sided depth test at ten poses per view and size matched
all 40 camera visit and draw counts.
At 1080p, about 89% of street building sections covering a pixel were
fully hidden, compared with 1% from above. Of the surviving aerial sections,
86% occupied at most 64 pixels. Grouping distant sections by texture and tint
in 96 m cells projected 10,841 → 2,695 aerial draws with 0.6% more submitted
triangles. This estimates workload only. Test conservative group occlusion
separately at street level and keep light selection independent.

A separate 1080p diagnostic kept instancing on and omitted depth-only draws
for batches containing one instance. The shorter route switched views at
frame 260 with 210 samples per view, so it covered more aerial buildings.
Across two pairs in opposite orders, aerial camera draws fell from 12,389 to
6,232. Median intervals fell from 81.50/81.15 to 46.82/47.60 ms on OpenGL and
33.57/34.76 to 22.62/22.39 ms on Vulkan. Visibility and shadow work matched
on all 1,680 tick pairs, as did endpoint images. This private diagnostic
player had SHA-256
`209a4dd97bff9a52cbc63c4fa1afcb6e29eec22ae88b17203f04069e9f278e6e`.
The prepass remained unchanged at that checkpoint. The subsequent
[opaque rendering comparison](OPAQUE_RENDERING_23.md) repeated the test
at 720p and 1080p. Heavy overdraw made a blanket skip expensive. The
resulting filter keeps repeated batches and large single-instance depth
draws. The report separates this change from the fully opaque shader.

The subsequent [distant mesh comparison](DISTANT_GROUPS_23.md) tested
shared geometry and grouped colour draws without merging objects or
changing detail selection. Across 12,000 Greatfield aerial frames the
GTX 970 missed 16.67 ms on 22 frames with grouping enabled and all
12,000 with grouping disabled. The separate Freight camera route also
improved at both sizes. Carnage and Millbrook retained their existing
draws on the routes tested. Occlusion remains a separate experiment.

[Preparing visible objects](VISIBLE_OBJECTS_23.md) then reduced the
Greatfield aerial CPU loop by 61–64% while visiting the same 6,245
static objects in the median trace frame. At 720p and 1080p the
independent Freight route also improved. Sharing streamed poses within
a frame reduced Millbrook's median by 3.6–4.7%, but the market walk
still missed 16.67 ms. The report includes the first patch's 1080p
combined workload slowdown and the separate check of both changes.

### Startup and gameplay checks

In the visible GL 720p application with asynchronous uploads, startup
preparation fell from 158.59 s to 8.65 s. The original exceeded the short
capture timeout. A longer direct run and the indexed run each advanced 601
ticks without time loss over ten measured seconds after two seconds of
warm-up. Automated Editor Play/Stop and normal standalone launches passed
on both backends. A separate cold Play/Stop check that waited for all raw
assets in Edit still took about 397 s. Human acceptance remains open.

The combined terrain, 32 supported actors and 5,000 live GPU particles
matrix ran unprofiled at GL 720p with no cap, interval zero and three 25 s
trials per build. Original and indexed p50/p95/p99/max were 3.04/4.62/5.36/9.09
and 3.06/4.59/5.15/7.93 ms across 25,182 and 25,095 samples. No simulation
loss or 60 FPS misses occurred. Peak RSS was 248/250 MiB and peak whole-device
GPU memory including the desktop was 447/454 MiB.

### Measured identities

| Identity | Original | Indexed |
| --- | --- | --- |
| Source | `8003ced49368bc35db9ad2347e95fff60c680d53` | `f3b794ff8f6757ac5e8786c07a3ce12147bdc382` |
| Player SHA-256 | `7a2a31c891129f9c673f4724f4eb663e6da92ec5616d639135ff4eb60b087445` | `69a1f7a64262de063b6de0d0f6eaed06cfc7ef0ef6a326a1260be1296eec6bf7` |
| Benchmark SHA-256 | `1c5990c17f71de1ff90f43426f5b681271fa741317d56e94ea0957e79e662a6c` | `898eebea3d189160daba82bd69467edd14347e192c0a5362239d05d8b9147e81` |

Frozen workload SHA-256 values are
`5b70d41ea414c3831a1656d3a07a0ad31bc0d09af62e847be02276c66918ab0f`
for the WMP survey and
`6afdf83fd476915be3239028c70f8c4bb93494251951e874e62298b6f6086eb1`
for the combined matrix.

## Maintenance

Retain concise qualification receipts needed for current support decisions; raw
captures belong to the current bounded campaign and CI retention, not an ever-growing
tracked archive. Git records superseded experiments. When implementation or workload
changes, select affected cases plus a combined application regression, record new
identities, and revise the supported boundary honestly. A source-only documentation
change does not justify repeating an unchanged expensive performance campaign.

### Mesh shader cold-start regression

Use a linked player for the startup comparison. A source project also compiles
JudasJS into the editor-play cache on first use, which can hide asynchronous
Vulkan pipeline work. For five pairs per backend, give each cold process a new
XDG cache directory and a matching private driver shader cache directory,
then launch a second process on those same directories. Keep the OS file
cache intact. Record process start to first presented input response separately
from frame-zero active time. Check an input on frame zero, a camera turn and
a water entry. Include steady, visible PBR throughput as a separate control.

The mesh shader deliberately shares the PBR light loop, directional shadow
lookup and both cascade blend samples. Duplicating those sites can multiply
driver link cost. Keep the scalar filter zero-based and run
`judas_shadow_sampling_render_tests` on both GLSL profiles after changes.
The signed-loop prototype failed the scalar 330 checks on the GTX 970 even
when the 450 gather path passed. Never infer correctness from link success.

### Phase 4 CPU controls (Experimental base 3363510a)

Linux Release, Ryzen 5 5600, GTX 970 driver 580.196.07. No cap, interval
zero. Keep these three costs separate when reproducing the work.

* **Millbrook** uses a disposable March Island project and a fresh quick save
  at (47, 2.22, -31). The historical save was unavailable. At 1920×1080
  present all 500 frames at one simulated 60 Hz tick each, load at 40,
  look (750,0) at 131 and hold W then S for 180 frames each. Compare
  intervals 131–490 and include the turn. Check the images at 124 and 495
  and all per-frame draw, triangle, LOD and step counts. Matching the camera
  alone is insufficient. The GL colour material counter averaged 5.22 → 2.90
  ms in separate detailed traces. Only packets with one writer per uniform
  may publish deltas. Keep invalidation for terrain and other external writes.
  Both APIs still exceed 16.67 ms at the median.
* **Combined courtyard** uses the whole-engine combined project with two
  seconds of warm-up and six uncapped seconds. Filter to one-step frames
  separately because most frames have no motor work. The 7 s GL 1080p
  profile measured motor p95 1.63 → 1.45 ms with prepared poses, then
  1.12 ms with endpoint rejection. Preserve candidate order, moving-body
  interpolation and interior triangle crossings. The first lean one-step
  p99 pairs in ms were GL 720p 4.93 → 4.35, Vulkan 720p 4.57 → 3.64,
  Vulkan 1080p 4.43 → 3.95 and GL 1080p 5.07 → 6.26. Repeats overlapped
  on GL 1080p. The 10% whole-frame improvement is unproven there. Verify
  capture dimensions after desktop resize, all 32 supported actors, 5,000
  live GPU particles, positive contacts and zero lost time.
* **Carnage Impact** uses the tank, throttle from frame 100 and shot at
  210. Align on the first release of column 8251 and the following five
  ticks. The two final 1080p GL profiles recorded 4.50/4.82 ms inclusive
  continuous collision time at release and at most 1.01 ms on the next
  five ticks. Script fixed update took 4.71/5.01 ms at release. These are
  event measurements, not a sustained CCD cost or a change to the solver.

### Shadow submission follow-up (Experimental base 8339775c)

Use the same Millbrook control at 720p and 1080p. The shared submission
path can bind a singleton caster's model directly instead of streaming
matrix and tint attributes. For meshes with multiple parts, combine each
contiguous opaque run with matching winding and culling. Resume at the
first incompatible part. Keep cutouts, hidden parts and structural skin
conservative. The optional Vulkan native mesh path remains separate.

At 1080p on GL, presentation uploads averaged 329 → 238 calls per frame
with singleton handling. Adding partial runs cut mean shadow draws from
2,759 to 1,709. The three corresponding exclusive shadow submission CPU
means were 6.95, 6.61 and 6.46 ms (first 105 frames of each retained
120-frame trace). Keep the traces separate from lean frame intervals.

Three GL pairs, median of the three run percentiles in ms, including
the camera turn, measured on the same GTX 970 with interval zero:

| Route | p50 before → after | p95 before → after | p99 before → after |
| --- | --- | --- | --- |
| 720p | 27.35 → 26.28 | 30.14 → 29.55 | 33.57 → 31.56 |
| 1080p | 27.29 → 26.85 | 30.96 → 31.31 | 36.30 → 34.25 |

The old 720p turn peaked at 236.74 ms in one run. Do not infer a cold
hitch fix. Individual p99 pairs regressed at both sizes. All 360 intervals
per run missed 60 FPS. The GL Carnage tank control retained the same
post-impact image and draw counts, with no material frame-time gain.
Use the shadow primitive range and renderer V2 submission suites for
depth and upload checks alongside gameplay.

One Vulkan pair per size on the default bridge measured p50/p95/p99/max
of 23.22/26.24/27.91/55.40 → 22.81/25.49/27.81/53.48 ms at 720p and
23.29/26.59/29.93/60.28 → 22.86/25.72/27.65/56.83 ms at 1080p.
Across eight GL/Vulkan pairs the captured start/end PNGs matched within
each pair. All non-timing harness fields matched frame by frame apart from
total and shadow draws. No simulation time was discarded.

### Phase 5 qualification of 9245db71

This qualifies the shared shadow change against the retained Phase 4
pre-shadow executables on Linux Release, Ryzen 5 5600 and GTX 970
(580.196.07). The control was built from the 3363510a worktree with
Phase 4 changes before the 8339775c commit. Results do not establish
performance on other hardware. Use three unprofiled pairs per cell,
alternating the order AB/BA/AB with cap and swap interval zero.

| Scene and API | Size | p99 before → after (ms) | After p50 / p95 / worst (ms) |
| --- | --- | --- | --- |
| Combined GL | 720p | 3.398 → 3.426 | 1.322 / 3.184 / 5.643 |
| Combined GL | 1080p | 4.259 → 4.351 | 1.998 / 4.009 / 7.440 |
| Combined Vulkan | 720p | 3.089 → 3.014 | 0.913 / 2.714 / 4.506 |
| Combined Vulkan | 1080p | 3.260 → 3.397 | 1.546 / 2.922 / 4.584 |
| Market GL | 720p | 30.649 → 30.500 | 26.175 / 29.293 / 50.224 |
| Market GL | 1080p | 32.653 → 32.134 | 26.590 / 29.923 / 50.966 |
| Market Vulkan | 720p | 27.189 → 26.317 | 22.850 / 25.416 / 54.366 |
| Market Vulkan | 1080p | 27.144 → 28.124 | 23.159 / 26.090 / 58.413 |

Values are medians of run percentiles and the largest observed maximum.
The combined benchmark used the frozen workload manifest, 2 s warm-up
and 20 s samples. Excluded the unmanifested GL 1080p group and a 998px
Vulkan capture. Both screenshots of every accepted run had the requested
size after desktop resizing. The combined benchmark passed the 5% p99
gate at all settings, with no time loss or intervals over 16.67 ms.

For the disposable Millbrook save above, repeat forward/back three times
without resetting, measuring harness intervals 131–1210. Each run covers
at least 25 seconds. Comparing just the first 20 wall seconds also passed
the 5% limit. Each of the 12,960 candidate intervals missed the 60 FPS
floor. The turn at 131 was always worst. Simulation steps, geometry, LOD
and visibility matched each pair. Only the draw counts changed. Peak GL
1080p RSS rose from 746 to 765 MiB across runs. This is a high-water
observation, not a leak test. Other market peaks differed by under 2 MiB.
One GL launch took roughly a minute longer before the measured walk.
Startup remains outside this gate.

Separately tested a disposable combined project through editor toolbar
Play/Stop on both APIs. Each completed 460 fixed steps, zero diagnostics
and an unchanged document on Stop. Exported two scenes and 17 assets,
moved the package, unset JUDAS_ENGINE_ROOT and launched its own player
from outside the project. Both backends ran 510 frames at 720p with 32
supported characters, 5,000 live GPU particles and positive contacts.
These are automated functional checks. The market still fails the
absolute gameplay budget despite passing the relative check.

Separate 1080p movement captures at frames 145, 180, 245, 305, 330 and
385 matched byte for byte within each backend, including ground shadows.
These sampled images do not rule out between-frame artefacts. The extra
GL capture pair peaked at 745/747 MiB, so the larger RSS gap above did
not repeat. Timed runs used player 9a0d3a36 before the clean editor build
relinked the same source as cfae7c85 for the motion captures.
