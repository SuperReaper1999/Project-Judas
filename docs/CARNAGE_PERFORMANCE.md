# Carnage impact investigation, 11 December 2026

## Scope and earlier findings

This is an Experimental Linux investigation. It does not certify a release or
human acceptance. The private game and vehicle assets are separate from Judas.

The [fracture system](FRACTURE.md) supports connected components after bond
failure. [Sleep islands](PHYSICS_SCALING.md) help at rest, but a driven assembly
can keep many contacts active. The [MK2 solver](MK2_PHYSICS_ARCHITECTURE.md)
resolves arriving contacts together and can revisit them after rebound. Recent
work reused frozen hull preparation and wheel tread work (16a88d90).
The earlier Carnage controller experiment reduced torque while pinned. Its
profile of the old controller attributed 220 ms of a 266 ms frame to 45,693
coupled sweeps. It also recorded discarded simulation time. That profile
does not establish the fraction on the current controller. Round proxies and
sloping gable hulls changed the collapse, and a proposed mesh LOD failed its
cook bound. Neither is part of this experiment.

## Installed game baseline

Ryzen 5 5600, GTX 970, NVIDIA 580.196.07. Carnage revision
`25dbe78e9fcbfeecbf0fbc0618cf5a5fa47366b3`, Impact project. From the game
root, `find Game -type f -print0 | LC_ALL=C sort -z | xargs -0 sha256sum | sha256sum`
gave `6eb3365f6204a4ad60e774155491dbebf3b01a507b2ae91732d1586b62efd10c`.
Alpha SDK 16a88d90, GCC 13.3, player SHA-256
`79af06f674ca1f48b2c73b12b951a6347ac648cd1c14ec5984752a4b428065f7`.

Run Tests/probe.py with tank then yard, selecting OpenGL then Vulkan in its
JUDAS_GRAPHICS setting. Only capture location and API selection changed.
Use Play.sh impact with the crumple and hull clock options, 1920×1080,
shadows on, original game policies, harness swap interval request zero,
no frame cap. Each run has 1,100 rendered frames. Timings use the 1,040
stdout intervals starting at frame 60, including scheduling and logging.
Startup is excluded. Steps and releases span all frames. The storage guard
sampled during the runs. Configuration overlapped part of the installed
baseline. No game compilation ran alongside playback.

| API and route | FPS | p50 / p95 / p99 / max ms | >16.67 ms | Steps | Releases | Peak child RSS KiB |
|---|---:|---|---:|---:|---:|---:|
| GL tank | 57.76 | 17.18 / 19.22 / 20.19 / 51.28 | 690 | 1148 | 32 | 1015616 |
| GL yard | 71.73 | 13.42 / 15.62 / 31.57 / 99.01 | 20 | 927 | 18 | 711576 |
| Vulkan tank | 36.62 | 27.26 / 29.56 / 30.07 / 30.85 | 1040 | 1785 | 20 | 1211052 |
| Vulkan yard | 78.99 | 12.35 / 14.00 / 27.11 / 50.52 | 25 | 847 | 18 | 848576 |

GL tank frames 414–416 took 28, 27 and 51 ms. GL yard frames 605–606
took 92 and 99 ms. Vulkan yard frames 600–601 took 46 and 51 ms.
The Vulkan tank missed 60 FPS throughout the sampled window. Frame-indexed
inputs diverge in simulation time, so these runs cannot isolate API cost.
Discarded backlog, GPU memory and separate GPU time are unknown for these
probes. Neither 60 FPS minimum nor 120 FPS target is qualified.

## Matched source experiment

Build 16a88d90 before and after the two physics files in this change with
GCC 15.2, Ninja, Release, Experimental channel and JUDAS_EXPERIMENTAL_CHALLENGER,
JUDAS_ENABLE_VALIDATION and JUDAS_VULKAN enabled. The local glslang prefix
and SPIRV-Tools library path were needed for configuration and linking.
Use one guarded build tree. Freeze the unchanged executable before rebuilding.
The candidate source fingerprint was
`6c4f857f24694a7651320589d53bf944c0432723ecfbb6b8ecfdae5fe346e688`
before adding this note.

| Executable | SHA-256 |
|---|---|
| Reference player | `c0f99b10ae3f4a8165050dd8908a57874907f381c8304bd08cd4d360daffc5d2` |
| Changed player | `31fcf98d7e311edde1d980f529b6285b6a2b4f4b87b16451f9662418b593d20d` |
| Reference combined | `63693fd85e78bc506a97a4021530c34ed33d6e8c94022e2fe71a83493f93b4de` |
| Changed combined | `2e7eae10f8e14efbf15de9944910e025f1f60146ccea86d6bd61c18fac9b91b6` |

Run the pinned route in Tests/pivot.py from the game checkout. Substitute
each native player with Game/Impact.judasproj for Impact.sh, retaining its
environment, SDK root and per-run temporary data path. Use 1080p OpenGL,
profiling off. Alternate reference, change, change, reference. Each replay
uses 808 simulation steps in 820 frames. Only frames 165, 262 and 811
render for screenshot verification. The window 545–799 measures 255
simulation intervals including stdout overhead, so it cannot measure FPS.

| Run | Total ms | p50 / p95 / p99 / max ms | Over 16.67 ms |
|---|---:|---|---:|
| Reference 1 | 888.85 | 2.340 / 9.152 / 24.556 / 56.531 | 6 |
| Change 1 | 878.44 | 2.454 / 8.491 / 21.042 / 48.649 | 6 |
| Change 2 | 854.31 | 2.353 / 8.376 / 21.524 / 48.541 | 6 |
| Reference 2 | 889.48 | 2.350 / 9.192 / 24.759 / 56.481 | 6 |

The same frames (551–553, 557–558 and 565) exceeded budget. Frame 558
improved about 14% in both pairs. Median time did not improve. All 820
numeric harness rows, JS events including 20 releases and all three PNGs
matched byte for byte across runs. The images show the approach, gate
impact and collapsed structure. This checks observable outputs only.

The solver always advances hull supports and retains the existing minimum
and maximum sweeps. It only scans normal speeds when they can affect
termination and stops at the first closing row. Arriving impact rows
already have a zero velocity target. Other rows still use anchor separation.
Impact timing, CCD scheduling, MK2 physics and the mesh entry and
continuation cases from tools/validation/suites.json passed.

## Combined regression control

Follow [whole-engine preparation](WHOLE_ENGINE_PERFORMANCE.md) with
prepare_workloads.py at 16a88d90 and the terrain and scene authoring tools.
The workload digest was `a7f97cfba8505a384bb05561daca8e7071ee5e65ba25dc74146d5c7292e657e6`.
Use run_matrix.py with the frozen benchmark binaries and
`--cases combined --seconds 10 --repeats 3 --resolution 1920x1080 --cap 0 --no-profile`.
OpenGL auto policy, swap interval 0, 2 s warmup, 8 shadow budget.
The actual drawable was **1920×998**. All original pairs had 32 supported
actors, 5,000 live GPU particles, zero inactive frames and zero simulation
loss, clipping or catch-up caps. The courtyard was visible in captures.
RSS is sampled process memory and GPU memory is device-wide.

| Order | Samples | p50 / p95 / p99 / max ms | Peak RSS KiB / GPU MiB |
|---|---:|---|---:|
| Reference 1 | 2995 | 3.580 / 4.685 / 5.135 / 6.687 | 251132 / 465 |
| Change 1 | 2985 | 3.621 / 4.552 / 4.916 / 6.195 | 251440 / 475 |
| Change 2 | 2991 | 3.632 / 4.551 / 4.877 / 5.878 | 196048 / 455 |
| Reference 2 | 2976 | 3.620 / 4.550 / 4.903 / 6.595 | 192468 / 454 |
| Reference 3 | 2953 | 3.639 / 4.556 / 4.852 / 5.656 | 194396 / 456 |
| Change 3 | 2963 | 3.640 / 4.651 / 5.011 / 6.033 | 194092 / 461 |

The outer command reported exit 143 before final results appeared. The
matrix itself completed all six captures and wrote a passing comparison.
Use those original pairs. Median p99 went from 4.903 to 4.916 ms (+0.26%).
An extra capture lacked manifest verification. A verified repeat substituted
for change 3 gave 4.895 ms median p99. Neither retry enters the primary
comparison. No combined frame exceeded 8.33 ms. This lightweight scene
does not reproduce the dense contact load or rendering cost of Carnage.

## Native rendered cross-check

Use the same probe settings as the installed game with the two locally built
players substituted as in the fixed replay. Each row is one short run.
Output intervals include the observer, and detailed profiling was off.
Backlog loss and GPU residency are unknown here.

| Player and route | FPS | p50 / p95 / p99 / max ms | >16.67 ms | Steps | Releases | Peak child RSS KiB |
|---|---:|---|---:|---:|---:|---:|
| Reference GL tank | 57.56 | 17.25 / 19.15 / 20.58 / 64.93 | 713 | 1141 | 18 | 1012500 |
| Change GL tank | 62.03 | 16.05 / 19.13 / 20.27 / 34.69 | 390 | 1072 | 20 | 1016112 |
| Change Vulkan yard | 82.71 | 12.00 / 13.29 / 17.28 / 55.50 | 12 | 815 | 18 | 854936 |
| Reference Vulkan yard | 80.84 | 11.88 / 14.35 / 24.71 / 71.66 | 42 | 827 | 29 | 870988 |

GL reference frames 589–591 took 30, 65 and 50 ms. The candidate peaked at
frame 597. Vulkan reference frames 941–942 took 67 and 72 ms. The candidate
peaked at 604 with several long intervals around frames 600–605.
Different step and release counts prevent attributing these FPS differences
to the solver. The fixed replay supports a narrower improvement in pinned
contact latency. A sustained 60 FPS floor remains open.

Next, isolate the steady Vulkan tank cost with a fixed camera, matching
vehicle, materials and scene state. Measure GPU passes and submission
separately from the yard impact sequence. Preserve contacts, active actors
and graphics settings during comparison. No game SDK update is implied.

## 12 December 2026 • optional rigid tank shadows

Experimental 62fd34ad plus the shadow mesh changes in this checkpoint.
Carnage 25dbe78, Impact.sh → Play.sh impact, 1920×1080, Ryzen 5 5600,
GTX 970, NVIDIA 580.196.07, SDL X11, uncapped. The presentation observer
confirmed GL swap interval zero and Vulkan IMMEDIATE after startup in the
instrumented runs. The installed Alpha does not understand the new field.
The local preview uses a rebuilt player and copies of the launcher scripts.
Only two shadow references change between full and proxy ImpactTank scenes.
All other casters and the original visible meshes remain enabled.

SHA-256 identities (the local evidence directory is build/carnage23/proxy):

- Player `95f5853c040e1171eb169fb7bc6cdd25f908c09d3386f7fcaf44f6ab0ac4f619`
- Diagnostic player `568955b4af22212573886742e6ddd418c98a660541ced980aefac53445806918`
- Full scene `319257d30982085a83d71d27a46b72b453487d02a5c02c1eefef8841b002c0c1`
- Proxy scene `79372847e1939703dffe0997302b98d05af9778f1e350ee5f174582d91284500`
- Base `72ae1d2975494267715f70a4af168f9de44834c19ac823742a2ba2cf293890c8`
- Top `274d8286dcf0796408fbabe7c97540c3f59410dd3b501051af453730f637192e`

The harness opens the garage at frames 10–12, selects previous at 16–18
and confirms at 22–24. No subsequent input. Diagnostic runs force 1/60 s
per rendered frame and record per-cascade submission differences. Profiler
frames 205–312 have one step each, no discarded time and complete GPU queries.
All four runs match on telemetry and poses of objects 4003 and 4004.
Every sampled frame outside shadow passes submitted 141 draws, 1,261,714
triangles and 1,323 instances. Each cascade saves 330,500 triangles, from
355,370 to 24,870 for the two parts, with unchanged draws and instances.

| Diagnostic GPU medians (ms) | Near | Middle | Far | Shadow total | Opaque | Camera |
|---|---:|---:|---:|---:|---:|---:|
| Vulkan full |4.153|4.464|4.930|13.585|12.888|27.201|
| Vulkan proxy |0.379|0.689|1.132|2.215|13.071|15.763|
| GL full |0.872|1.168|1.619|3.661|12.604|16.541|
| GL proxy |0.375|0.634|1.062|2.073|11.446|13.789|

Shadow total is the median per-frame sum. Camera includes nested work.
The remaining 0.142 ms shadow difference is small in this view. Compare
opaque draw groups with repeated matched captures before attributing the
remaining camera difference to any one pipeline or driver behaviour.

Uninstrumented REALTIME runs use 560 frames and 439 wall intervals (rows
120–558, before the screenshot), including harness output overhead. Simulation
steps vary with throughput. This harness output omits discarded time.

| Player | FPS | p50 / p95 / p99 / max ms | >16.67 ms | Steps | Peak RSS KiB |
|---|---:|---|---:|---:|---:|
| Vulkan full |35.31|28.30 / 29.85 / 30.52 / 31.06|439|746|1196580|
| Vulkan proxy |61.27|16.33 / 17.46 / 17.93 / 18.90|168|430|1180064|
| GL full |60.95|16.52 / 17.80 / 17.99 / 18.26|136|433|1008524|
| GL proxy |67.96|14.90 / 15.98 / 16.13 / 16.16|0|388|1012180|

One short pair per API. Vulkan still misses the 60 FPS frame budget often.
Neither reaches 120 FPS. No impact, combined gameplay or human qualification.

Separate visual checks used the open deck at (64, 0.76, -45), sun direction
(-1, 0.65, 0.45) and fixed 1/60 s frames. Both APIs matched full/proxy
telemetry throughout the turn and drive. Frames 60, 92 and 155 show the
moving shadow with some loss of fine edge and track detail. These captures
are excluded from timing. Local generator and preview instructions are in
Carnage c3a6675, Art/ShadowPreview.md.

## 12 December 2026 • matched drive to first collapse

**Next experiment:** split the opaque GPU scope by draw group at identical
ticks, starting with instanced geometry and detailed vehicle meshes. Keep
the same visible triangles and lighting. The Vulkan camera pass is already
close to budget on approach. During collapse its opaque work alone costs
1.51 ms more than GL at 1080p and 1.91 ms more at 720p. No individual
shader, driver operation or draw group has been isolated yet.

### Controls

Used the same diagnostic player and proxy scene identified above (SHA-256
prefixes 568955b4 and 79372847), with the same GTX 970, driver, CPU and
display path. This reuses the e5ddf7ee-era proxy experiment, before the
separate cast switch. Both parts cast throughout. Carnage c3a6675,
unchanged Impact.sh → Play.sh impact in a private staged copy. The harness
renders and presents every frame with a forced 1/60 s delta. Profile-off
timings include pose/cascade logging, stdout and scheduling. They measure
throughput at matched simulation load, not natural catch-up or display latency.

Follow Tests/probe.py tank through the first collapse. Open garage at 10–12,
previous 16–18, select 22–24, throttle from 100 through 420, shot 210–218.
The first gate break is triggered by the scripted action before the vehicle
reaches the structure. The earlier DOCK impact 0 at 164 is a character event.
Approach 153–209, break 210, falling pieces 211–259 correspond to profiler
step IDs 142–198, 199 and 200–248. Exactly one step per frame in this window.
Lean runs continue to 450 frames. Traces end after 268 frames with throttle
held through the last frame. Final screenshots are outside the timed window.

Run order Vulkan then GL at 1080p, GL then Vulkan at 720p, serial under
the storage guard. Repeat the 1080p lean pair in reverse after profiling.
In the traces, SDL X11 drawable / swapchain sizes match the requested
sizes with GL swap interval zero and Vulkan IMMEDIATE after startup.
Joined profiler frame IDs 155–261 to presents by timestamp and checked
GPU source frame IDs. No discarded simulation time or profiler losses in
the depth-4 traces. Rejected earlier depth-6 captures with truncated records.
Lean output does not report discarded time.

Across these 107 frames, telemetry, events and both part poses agree.
The four depth-4 traces also agree per tick on contact and sweep counts,
non-shadow draws, instances and triangles, and shadow triangles. Frame 210
releases 15 pieces and submits 144 non-shadow draws, 1,108,032 non-shadow
triangles, 1,149 instances and 2,017,094 shadow triangles. A separate
untimed Vulkan screenshot run through the local ShadowPreview launcher
(player 95f5853c) matches all JS events and numeric rows 120–449.
A startup warning split row 20 in that capture.

### Whole-frame results

Quantiles use floor indices. Misses count intervals over 16.67 ms.
Impact is a single observation. Collapse misses exclude the impact.

| Run | FPS | p50 / p95 / p99 / max ms | Misses /107 | Impact ms | Collapse misses /49 | Peak RSS KiB |
|---|---:|---|---:|---:|---:|---:|
| lean-opengl-1280x720 | 100.36 | 9.81 / 10.80 / 11.08 / 15.55 | 0 | 15.55 | 0 | 1019884 |
| lean-opengl-1920x1080 | 65.19 | 15.22 / 16.21 / 16.56 / 33.03 | 2 | 33.03 | 0 | 1015560 |
| lean-vulkan-1280x720 | 80.85 | 12.40 / 13.29 / 13.65 / 14.85 | 0 | 14.85 | 0 | 1197560 |
| lean-vulkan-1920x1080 | 62.37 | 15.99 / 17.15 / 17.39 / 17.99 | 18 | 17.99 | 17 | 1185732 |
| repeat-opengl-1920x1080 | 63.86 | 15.61 / 16.78 / 17.25 / 17.67 | 8 | 17.25 | 6 | 1011796 |
| repeat-vulkan-1920x1080 | 60.46 | 16.41 / 18.05 / 18.40 / 18.60 | 47 | 15.82 | 42 | 1196920 |

### Separate CPU and GPU measurements

Each cell gives approach median / break / collapse median in milliseconds.
GPU camera includes opaque and shadow passes. CPU and GPU overlap.

| API | CPU fixed step | CPU world submission | GPU camera | GPU opaque | GPU shadows |
|---|---|---|---|---|---|
| Vulkan 1080p |1.05 / 13.56 / 3.51|1.98 / 2.76 / 2.19|15.80 / 17.02 / 16.79|13.03 / 14.53 / 14.01|2.18 / 2.19 / 2.41|
| GL 1080p |0.99 / 12.62 / 3.05|2.58 / 2.94 / 2.46|15.12 / 14.24 / 15.00|12.75 / 11.90 / 12.49|2.05 / 2.07 / 2.09|
| Vulkan 720p |1.07 / 12.46 / 3.30|2.21 / 2.42 / 2.09|12.05 / 11.72 / 11.94|9.63 / 9.03 / 9.37|2.19 / 2.55 / 2.22|
| GL 720p |1.10 / 13.12 / 3.32|2.92 / 2.71 / 2.41|10.20 / 9.98 / 9.95|7.40 / 7.77 / 7.46|2.04 / 2.06 / 2.09|

At the break, 93 contacts and 376 coupled sweeps coincide with 4.54–5.56 ms
in JS fixedUpdate and 6.76–7.92 ms in the physics contact phase. The coupled
solve counter accounts for only 0.65–0.78 ms. The isolated 33.03 ms GL
interval did not repeat. Its cause is unresolved. Simulation peaks below
6.2 ms in the subsequent 49 frames on both APIs. Neither API sustains
120 FPS. These results cover the first collapse only.

Local evidence in build/carnage23/drive includes run.py, shallow.py,
analyse.py, verify.py, per-run times.csv, trace4-*/joined.csv, raw profiles,
presentation records and preview screenshots. No private assets are published.

## 12 December 2026 • Vulkan static geometry residency

**Finding.** During the first collapse the 252,881-triangle tank base alone
took 3.69 ms on Vulkan versus 0.88 ms on GL. Its 102,489-triangle turret took
0.42 and 0.41 ms respectively. The Vulkan allocator trace explains the split.
The 42,484,224-byte vertex buffer arrived with 103,254,272 bytes committed
against a 128,974,848-byte mapped static budget. It fell back to host memory.
The subsequent 17,218,304-byte turret buffer still fit.

In a separate allocator probe, changing from 32 to 8 MiB pages and scaling
the dedicated threshold down with them moved the bottleneck. Base time
fell from 3.54 to 0.80 ms, but turret time grew from 0.41 to 1.48 ms.
The candidate keeps the 8 MiB dedicated threshold, reduces pooled static
blocks to 8 MiB, and allows bounded headroom for dedicated buffers only.
See [Vulkan integration](VULKAN_INTEGRATION.md). Peak mapped static memory
rose from 114.89 to 139.41 MiB. The smaller blocks may require more Vulkan
allocations. Other scenes can still spill or exhaust the mapped heap.

### Matched measurements

Same GTX 970, driver, proxy scene, display policy and input as the drive
above. Experimental 0f944cde plus local GPU scopes around large mesh batches,
the fixed clock and pose/cascade counters. Both players used identical
diagnostics. Candidate changed only Vulkan allocation policy. SHA-256:

- Reference `def8a3739451430a283476416cbc34b52e7942c3d33c416a9429b50b73575120`
- Candidate `263ce00abd272e28bd10ece24bc2ad9383741e576d8a4b007800f499fb03d1ce`

Depth-4 trace medians, collapse frames 211–259, milliseconds. These scopes
overlap. GPU timing boundaries can perturb throughput.

| 1080p | Base | Turret | Opaque | Camera |
|---|---:|---:|---:|---:|
| GL reference |0.88|0.41|13.58|16.21|
| Vulkan reference |3.69|0.42|13.82|16.43|
| Vulkan candidate |0.80|0.42|10.78|13.74|

All 107 joined frames agreed on ticks, contact and sweep counts, submitted
geometry counts, poses and script events across both APIs. No lost records
or discarded time in that window. Profile-off whole-frame intervals below
span frames 120–448 (329 one-step intervals including stdout overhead).
Vulkan order A/B/B/A at 1080p then B/A at 720p. Frame 449 is excluded
for capture. The final PNGs match byte for byte within each resolution.

| Vulkan | FPS | p50 / p95 / p99 / max ms | >16.67 ms | Collapse FPS | Peak RSS KiB |
|---|---:|---|---:|---:|---:|
| 1080p A1 |61.69|16.29 / 17.47 / 18.01 / 18.74|86|59.07|1186160|
| 1080p B1 |75.70|13.12 / 14.38 / 14.82 / 15.63|0|74.38|1197664|
| 1080p B2 |75.58|13.20 / 14.33 / 14.75 / 16.68|1|74.49|1197444|
| 1080p A2 |62.01|16.09 / 17.55 / 17.86 / 18.48|84|59.46|1197388|
| 720p B |109.22|8.99 / 10.10 / 10.33 / 14.63|0|109.09|1197232|
| 720p A |82.07|12.17 / 13.18 / 13.57 / 15.44|0|82.79|1197664|

The sole 1080p candidate miss occurred at the break, frame 210 (16.68 ms).
The original missed 33 of 49 collapse frames on each run. Both candidates
met budget for all 49. Script and contact costs at the break remain. These
short runs do not qualify 120 FPS, other GPUs or memory pressure elsewhere.

Local evidence is in build/carnage23/opaque (geo.py, analyse.py, verify.py,
compare.py, run directories and raw captures). The production build moves
the same allocation condition into a constexpr helper with boundary checks.
Asset residency (51), scoped HDR passes (29) and shadow cache (122) passed
with no Vulkan validation messages on the test host.

Separate normal-player check through PlayVulkan.sh → Impact.sh → Play.sh
impact, SHA-256 `5736e5dac32ee8cd5b4dac9614e09a343c700dcddb7b8b10d7a8df32e4c35cb6`.
At fixed input, all 450 telemetry rows and 29 JS events matched the reference.
Seven Vulkan screenshots at 165, 209, 210, 235, 259, 350 and 440 matched the
previous shadow preview byte for byte. REALTIME 450 at 1080p with natural
clock progression averaged 75.25 FPS over rows 120–448, with 13.29 / 14.48 /
14.89 / 15.51 ms p50 / p95 / p99 / max, zero misses, 262 simulation steps
and 1,198,976 KiB peak child RSS. This run released 15 pieces. It lacks
discarded-time telemetry and covers different ticks from the fixed series.

## 12 December 2026 • desktop soft-shadow filtering

The soft filter now gathers the same 16 depths with four texture operations
and compares one column at a time. This reduces work while shading receivers
in the opaque pass. It does not reduce the number or size of shadow maps.
The fast filter, point shadows and portable shader path retain scalar taps.

Same GTX 970, 580.196.07, X11, uncapped 1080p diagnostic Impact.sh route as
the static residency test. Keep the tank proxies and allocation fix in both
players. Force 1/60 s per rendered frame with the same script through 450
frames. Compare profile-off stdout intervals 120–448 with 329 steps per run.
Vulkan then OpenGL in A/B/B/A order. One final screenshot outside each window.
A is the previous allocator candidate (263ce00a). B uses the same objects
with the d347b8f8-based shader change, diagnostic player SHA-256
`d47aff070e5b5fceca647d31d9926b4b747738e5bd5554f09ad7d663c12ff4d0`.

| API and run | FPS | p50 / p95 / p99 / max ms | >16.67 ms | Collapse FPS | Peak RSS KiB |
|---|---:|---|---:|---:|---:|
| Vulkan A1 | 74.2 | 13.50 / 14.81 / 15.46 / 16.32 | 0 | 71.19 | 1189772 |
| Vulkan B1 | 76.4 | 13.21 / 14.38 / 14.72 / 15.27 | 0 | 75.87 | 1203688 |
| Vulkan B2 | 77.48 | 12.89 / 14.12 / 14.90 / 15.74 | 0 | 75.9 | 1190040 |
| Vulkan A2 | 73.34 | 13.75 / 14.96 / 15.45 / 15.86 | 0 | 70.08 | 1197884 |
| OpenGL A1 | 67.91 | 14.65 / 16.35 / 17.22 / 17.94 | 11 | 64.29 | 998916 |
| OpenGL B1 | 69.86 | 14.26 / 15.48 / 15.87 / 16.59 | 0 | 68.12 | 1011728 |
| OpenGL B2 | 69.63 | 14.26 / 15.82 / 16.19 / 16.56 | 0 | 67.31 | 1012072 |
| OpenGL A2 | 67.94 | 14.69 / 16.25 / 16.72 / 17.34 | 7 | 64.56 | 1001304 |

In separate depth-4 traces over frames 153–259 the simulation steps, contact
and sweep counts, geometry counts and vehicle poses agreed. All steps were
retained with no profiler losses. The first loop-based gather trial gave
mixed results on Vulkan (approach opaque median 9.86 to 10.35 ms, collapse
10.78 to 10.58 ms). The column version still cost 10.34 ms on approach,
but improved the Vulkan collapse median to 9.90 ms. GL collapse went from
12.62 to 12.44 ms. GPU times are inclusive and vary with scheduling.
The profile-off paired runs above are the whole-frame comparison.

Same-API final screenshots matched byte for byte in all paired runs. The
shader library, render pass state, shadow cache and production sampling
tests passed 442 checks across both backends with zero Vulkan validation
messages. Sampling controls covered both shader versions, sloped receivers,
edges, corners and clamped chart boundaries. Mobile, WebGL and other desktop
GPUs were not measured. Local evidence lives in build/carnage23/filter.

The normal FilterPreview player
`3f38bd089d09a9510a016160b760e3f71984d3e092f28938508553d34795bed3`
ran through PlayVulkan.sh and Impact.sh. The fixed route matched 450 rows,
29 JS events and all seven previous Vulkan captures. The separate natural
clock 1080p run averaged 76.85 FPS over 329 intervals (13.17 / 14.25 /
14.72 / 15.17 ms p50 / p95 / p99 / max, zero misses, 257 steps, 15 releases,
1,214,204 KiB peak child RSS). Discarded time is unavailable in lean output.
No sustained 120 FPS or human qualification is claimed.

## 12 December 2026 • opaque overdraw

At 1920×1080 the OpenGL probe sampled 34 opaque flushes on the same
tank drive. Median coverage was 1,719,257 pixels, with 4.05 passing depth
samples and 6.18 fragment shader invocations per covered pixel. Invocations
include helper work. Replaying batches against final depth with EQUAL gave
zero survivors for a median 3 of 37 batches (11,664 of 1,115,670 submitted
triangles). This includes offscreen work and cannot distinguish tied surfaces
or count fully hidden triangles within surviving batches. Vulkan had GPU
timestamps only. These intrusive queries were separate from frame timing.

Short diagnostic runs over intervals 120–266 gave these FPS figures.

| Probe | Vulkan | OpenGL |
|---|---:|---:|
| Control | 76.3 | 68.2 |
| Near batch origins first | 90.1 | 81.6 |
| Full depth then EQUAL | 107.2 | 108.7 |
| Offset depth, all meshes | 97.1 | untested |
| Offset depth, ≤8192 triangles | 100.5 | untested |
| Offset depth, ≤1024 triangles | 99.4 | 90.4 |

Sorting can change equal-depth order. EQUAL changed 1,381 Vulkan and 1,372
GL pixels at the end of the trace. Offset depth kept the original LESS
order and matched the final reference images. The smaller cutoff added
90,480 median submitted triangles versus 750,492 at the larger cutoff.
The production candidate requires at least two batches and 256 eligible
instances on the modern desktop path. It keeps masked surfaces immediate
and leaves ordered, terrain, blended and shadow passes alone. Instance
count is a heuristic. Sparse coverage or vertex-bound scenes could regress.

Base 75d3d36a, same GTX 970, driver 580.196.07, X11, 1080p, uncapped,
GL interval zero and Vulkan immediate after startup. Repeat the previous
Impact.sh route with both shadow proxies. The profile-off control uses
the filter diagnostic player above. Candidate diagnostic SHA-256
`b0c29347a250391149fbe3c5677460ce60b8a2b4be87f73445fd8790dfc1aecb`.
Each run measures stdout intervals 120–448 with 329 fixed steps and 15
releases. The final screenshot falls outside the timing window.

| API and run | FPS | p50 / p95 / p99 / max ms | >16.67 ms | Peak RSS KiB |
|---|---:|---|---:|---:|
| Vulkan control | 79.54 | 12.45 / 13.65 / 14.04 / 15.51 | 0 | 1199312 |
| Vulkan candidate | 101.43 | 9.73 / 10.83 / 10.98 / 15.73 | 0 | 1210036 |
| OpenGL control | 69.39 | 14.39 / 15.59 / 15.93 / 16.64 | 0 | 1012072 |
| OpenGL candidate | 93.86 | 10.57 / 11.77 / 12.39 / 16.41 | 0 | 1057248 |

Collapse (211–259) improved from 77.81 to 101.24 FPS on Vulkan and
68.33 to 91.77 on GL. Impact (210) remained the slowest candidate
interval on both APIs. The separate trace measured 12.01 ms Vulkan and
11.79 ms GL in the fixed step there. Across 153–259 the median opaque GPU
scope including the prepass fell from 10.28 to 6.83 ms Vulkan and 12.00 to
8.15 ms GL relative to the diagnostic branch-off control. CPU submission
medians moved from 2.22 to 2.04 and 2.56 to 2.69 ms respectively. These
times overlap. Poses, contacts, sweeps and shadow triangle counts matched,
with one step per frame and no discarded time or profiler losses in the
trace window. Both profile-off end images matched byte for byte within API.
Lean logs do not measure discarded time.

Local evidence in build/carnage23/depth includes the scene
(Game/Scenes/ImpactTank.judas under poolgame, SHA-256
`79372847e1939703dffe0997302b98d05af9778f1e350ee5f174582d91284500`),
test.py, cost.py, analyse.py, compare.py, verified and the per-run input
scripts and summaries. The shader library, submission, pass state, shadow
cache and sampling tests passed 578 checks with zero Vulkan validation
messages. No mobile, web, other GPU or sustained 120 FPS qualification.

The uninstrumented DepthPreview player
`50610b6fb0d190ef0f2dbac452897565efacaa84d6dc3b7471f1e275537d876a`
ran via PlayVulkan.sh and Impact.sh. The fixed drive matched 450 telemetry
rows, 29 JS events and all seven FilterPreview Vulkan PNGs. With natural
timing it averaged 98.03 FPS over 329 intervals (10.11 / 11.38 / 11.79 /
14.23 ms, zero misses, 202 steps, 15 releases, 1,207,200 KiB peak child
RSS). This run covers less simulation time than the fixed comparison.

## 12 December 2026 • static body promotion during destruction

The previous drive's Vulkan frame 210 (step 199) spent 12.01 ms in fixed
simulation. JavaScript fixedUpdate including native calls occupied 4.70 ms
and the contact phase 6.81 ms. Within physics, continuous collision search
took 3.66 ms and the coupled arrival solve 0.66 ms. These are nested scopes.

A separate instrumented WorldScripts.cpp measured 19 static-to-moving
transitions on that frame, including the 15 logged releases. The additional
record vector went from 940 to 921 entries. Across these calls, erasing the
old records took 1.19 ms and looking them up again after invalidating the
entire ID index took 1.24 ms. The probe logged seven frame misses elsewhere
(maximum 19.60 ms on frame 388). Its per-call logging is excluded from the
paired timings. The candidate retains stable erase order, updates just the
shifted indices and redirects the promoted ID to the new moving slot. It
still pays for vector compaction. Physics and game rules are unchanged.

Base b9b24463. Same GTX 970, 580.196.07, Ryzen 5 5600, SDL X11, 1920×1080,
uncapped, Vulkan immediate after startup and OpenGL interval zero. Same
ImpactTank scene and fixed 450-frame Impact.sh route as the overdraw pass,
with the depth optimization on both sides. Profile-off stdout intervals
120–448, 329 steps, 15 releases each. The comparison uses the previous
diagnostic player and candidate SHA-256
`be8cf0d2526961420be4e0ab706245b4a805a5df3adb67b2c6c1b6291fec0d72`.

| Run | FPS | p50 / p95 / p99 / max ms | >16.67 ms | Frame 210 ms | Peak RSS KiB |
|---|---:|---|---:|---:|---:|
| Vulkan control | 98.93 | 10.25 / 11.02 / 11.21 / 15.81 | 0 | 15.81 | 1200304 |
| Vulkan candidate | 98.73 | 10.21 / 11.11 / 11.55 / 14.08 | 0 | 14.08 | 1212036 |
| OpenGL control | 94.36 | 10.47 / 11.74 / 12.19 / 15.44 | 0 | 15.44 | 1014552 |
| OpenGL candidate | 94.42 | 10.52 / 11.68 / 12.33 / 15.58 | 0 | 15.58 | 1014252 |
| OpenGL candidate repeat | 92.81 | 10.78 / 11.80 / 12.23 / 14.56 | 0 | 14.56 | 1018172 |
| OpenGL control repeat | 92.82 | 10.82 / 11.73 / 11.90 / 15.97 | 0 | 15.97 | 1014132 |

Average throughput stayed flat. The first GL comparison slightly worsened
on impact and the reverse-order repeat improved. Each drive has only one
such event. Separate traces compared with the previous depth candidate
show fixed simulation on frame 210 falling from 12.01 to 10.53 ms Vulkan
and 11.79 to 10.77 ms OpenGL. The corresponding script scopes fell from
4.70 to 3.30 and 4.54 to 3.61 ms. Contact time remained around 6.7 ms.
These results do not establish a general speedup for physics.

Within API the paired gameplay logs matched for telemetry, script events,
visible poses and cascade counts. Final PNGs matched. Over trace frames
153–259 the ticks, contacts, sweeps, draw, triangle, instance and shadow
triangle counts matched with no lost simulation time or profiler diagnostics.
Lean runs do not expose discarded time. This checks observable output only.
Script tests (85 checks), impact timing, CCD scheduling and MK2 physics
passed. Local evidence is in build/carnage23/releasecost including probe.py,
per-run input scripts, results.py, pair.py and verified.

ReleaseCostPreview player SHA-256
`d120dc56b04674b60ebee803faddadee07ac703c08c1f1e0096ff883892248df`
matched 450 rows, 29 JS events and all seven DepthPreview Vulkan PNGs
through PlayVulkan.sh and Impact.sh. Natural clock observations follow.
Release frame varies with simulation scheduling. These runs cover unequal
simulation histories and are separate from the fixed comparison.

| Vulkan launcher | FPS | p50 / p95 / p99 / max ms | Misses | Release frame / ms | Steps | Peak RSS KiB |
|---|---:|---|---:|---|---:|---:|
| Candidate | 96.81 | 9.97 / 12.19 / 19.77 / 21.08 | 6 | 210 / 13.01 | 204 | 1179924 |
| Previous | 100.29 | 9.85 / 10.90 / 11.16 / 15.29 | 0 | 211 / 15.29 | 197 | 1185032 |
| Candidate repeat | 100.23 | 9.84 / 10.98 / 11.12 / 13.01 | 0 | 210 / 13.01 | 197 | 1196472 |

Frames 389–394 on the first natural run took 19.67–21.08 ms. The earlier
instrumented control also had a burst at 386–392 despite different poses.
The cause remains unresolved. No sustained 60 or 120 FPS qualification.

## 12 December 2026 • late Vulkan hitch follow-up

The six consecutive misses at frames 389–394 remain unresolved. Replayed
ReleaseCostPreview from c030bdf4 with the same player SHA-256 as above,
PlayVulkan.sh → Impact.sh, tank proxies, GTX 970 driver 580.196.07, Ryzen 5
5600, SDL X11, 1920×1080, uncapped Vulkan immediate after startup. Used
the same real-time garage selection, drive and collapse script. All runs
released 15 pieces. Simulation steps vary with real time. These are
reproduction attempts rather than matched simulation comparisons.

Eight 450-frame runs measured stdout intervals 120–448. Two lean and six
traced runs sampled nvidia-smi every 100 ms. The idle launch began with
the GPU at P5 (734 MHz graphics, 810 MHz memory). The 1,800-frame run
measured 120–1798 with both profiler and hardware polling off. It retained
the original inputs through frame 420 and let the scene continue. Loading
and the final screenshot are excluded throughout.

| Run | FPS | p50 / p95 / p99 / max ms | >16.67 ms | Max 380–410 ms | Steps | Peak child RSS KiB |
|---|---:|---|---:|---:|---:|---:|
| lean1 | 98.12 | 10.35 / 11.11 / 11.51 / 15.09 | 0 | 11.06 | 201 | 1196000 |
| lean2 | 99.86 | 9.83 / 11.04 / 11.45 / 13.18 | 0 | 11.45 | 197 | 1191948 |
| long | 97.53 | 10.39 / 11.09 / 11.43 / 13.77 | 0 | 11.37 | 1033 | 1191696 |
| trace1 | 96.72 | 10.46 / 11.34 / 11.80 / 13.52 | 0 | 11.16 | 204 | 1187188 |
| trace2 | 94.76 | 10.54 / 11.57 / 11.99 / 14.62 | 0 | 12.24 | 208 | 1171124 |
| trace3 | 98.5 | 10.14 / 11.28 / 11.57 / 14.54 | 0 | 11.44 | 201 | 1203464 |
| trace4 | 98.4 | 10.24 / 11.12 / 11.66 / 14.45 | 0 | 11.51 | 200 | 1203512 |
| trace5 | 96.72 | 10.37 / 11.25 / 11.69 / 14.27 | 0 | 11.67 | 204 | 1192396 |
| traceidle | 98.04 | 10.33 / 11.22 / 11.68 / 15.16 | 0 | 10.95 | 202 | 1191696 |

Zero misses in 4,311 intervals. Across the six traces, the 186 frames
in 380–410 peaked at 4.44 ms fixed simulation, 8.30 ms CPU play scope,
11.22 ms GPU main camera and 0.052 ms inside queue present. These maxima
overlap and are not necessarily simultaneous. Present excludes acquisition
and other waits. GPU source frames and present timestamps matched the
profile frames. There was no profiler loss or discarded simulation time
in the inspected trace window. Lean logs do not report discarded time.

The original bursts have no simultaneous GPU timestamps or clock samples.
Clean runs cannot rule out transient contention, changes in clock speed,
or engine work. No engine or driver setting changed. For another occurrence
retain the last 120 profiler frames immediately after the burst, with
presentation timestamps and clock samples. A capture ending much later
loses this window. Local evidence in build/carnage23/hitch includes run.sh,
live.py, long.py, inspect_frames.py, report.py, summary.py, the per-run
inputs, timings, images, GPU samples and joined traces.

## 12 December 2026 • automatic hitch recorder

Based on e722a592, RecorderPreview player SHA-256
`f133892769d498f67586448d4c04c335620b4427620abdbcaaa5b8dc3120fbeb`.
Same Ryzen 5 5600, GTX 970, driver 580.196.07, SDL X11, uncapped 1080p
ImpactTank drive with proxies. Used the private PlayVulkan.sh launcher,
with RecordVulkan.sh setting a fresh `JUDAS_HITCH_OUTPUT` when armed.
OpenGL used Impact.sh. See [profiler instructions](PROFILER.md).
Measured stdout intervals 120–448 in each 450-frame real-time run.
All released 15 pieces. Off / armed / armed / off used a 50 ms test
threshold to isolate monitoring without a report. The miss column still
uses 16.67 ms. The 30 ms trigger tests deliberately wrote an extra
synchronous screenshot at frame 380. The final image at 449 was outside
the timing window.

| Run | FPS | p50 / p95 / p99 / max ms | Misses | Steps | Peak child RSS KiB |
|---|---:|---|---:|---:|---:|
| Vulkan off 1 | 94.10 | 10.62 / 11.96 / 12.41 / 13.43 | 0 | 210 | 1196060 |
| Vulkan armed 1 | 98.84 | 9.97 / 11.30 / 11.80 / 14.39 | 0 | 199 | 1186940 |
| Vulkan armed 2 | 99.47 | 9.82 / 11.18 / 11.59 / 14.45 | 0 | 198 | 1187040 |
| Vulkan off 2 | 99.89 | 9.78 / 10.99 / 11.29 / 13.30 | 0 | 198 | 1183920 |
| Vulkan forced | 94.03 | 9.92 / 10.86 / 11.11 / 213.05 | 2 | 205 | 1187324 |
| OpenGL forced | 88.58 | 10.53 / 11.81 / 12.36 / 196.82 | 2 | 219 | 1196060 |

The equal-step pair differed by 0.19 ms at p95. Run variation and differing
simulation histories prevent a precise overhead estimate. Lean logs do
not expose discarded time. The original intermittent hitch remains open.

Both reports selected profiler frame 382 (script frame 380), retained IDs
366–398 and contained 429 resolved GPU passes each with matching source
frames. Trigger intervals were 213.053 ms Vulkan and 196.750 ms OpenGL.
The next frame ran eight steps, taking 18.50 and 27.04 ms respectively.
The windows recorded 80.86 and 74.12 ms discarded simulation time. Live
diagnostics reported 11 open scopes, zero incomplete scopes, no truncation
and no dropped GPU or CPU events. The initial analysis incorrectly required
zero open scopes during live recording. Open scopes count work still active
on registered lanes at capture time. Neither run missed budget around
snapshot dispatch (frames 399–404). Local evidence in build/carnage23/recorder
includes live.py, check.py, per-run inputs, timings, screenshots and JSON.

## 12 December 2026 • opaque PBR materials

Base 2b4d71ef. Same GTX 970 (580.196.07), Ryzen 5 5600, X11, uncapped
1920×1080, GL interval zero and Vulkan immediate after startup. The
ImpactTank scene (SHA-256 79372847e1939703dffe0997302b98d05af9778f1e350ee5f174582d91284500)
uses the shadow proxies and selective depth prepass. A Vulkan diagnostic
sample of the first 60,000 non-shadow material publications included 58,930
opaque PBR entries and 7,451 of those had normal maps. These include repeat
bindings and depth work. They are not pixel coverage or unique materials.
The sample also contained legacy, masked and blended materials.

The modern desktop shader now takes a draw-uniform path for linear opaque
PBR with scalar metal and roughness and no emissive texture. It retains
normal and occlusion maps, colour conversion, tint, emission and the same
pbrLight function including local lights, environments and shadow sampling.
Terrain, hair, water, weather and the other material modes keep the general
path. Portable shaders compile out the shortcut.

Private probes used the fixed drive before editing the shared shader.

| Probe | Vulkan FPS | OpenGL FPS |
|---|---:|---:|
| Control | 100.39 | 94.66 |
| Compile out multiple features absent in the sample | 110.66 | 111.09 |
| Compile out local lighting | 102.24 | 100.73 |
| Explicit uniform branch around both local loops | 99.29 | 96.56 |
| Separate sun chart dispatch | 99.38 | 95.28 |
| Guarded PBR shortcut | 108.49 | 102.75 |

The first two stripped variants cannot support arbitrary scenes. The wider
one also changed four Vulkan and two GL end pixels by one code value.
The two narrower control-flow changes did not improve both APIs.
Only the guarded shortcut advanced.

Diagnostic player SHA-256 identifiers, with the same fixed-clock and
pose/cascade logging objects throughout:

- Initial control `9683a844a9dbfe35a6a6110c8d048efef584a21474c48eee44edf9fb13b8aab0`
- Private guarded shader `e86fe9e8b5e3e2de7f24f464d3540f1bf7dcbb398cfdb2e62b80e129db19e163`
- Rebuilt candidate `e279d79954a022d4e0ef471543283e1f4665b12b605b448cb46223f28c68fc84`
- Original shader relinked last `fc692c2e808471c1113929b7ddcff2c6c08fad598b0c5c0e5ec1c19a24b711c9`

Impact.sh → Play.sh, 450 frames, profile-off stdout intervals 120–448,
329 fixed 1/60 s steps and 15 releases per run. The end screenshot falls
outside the window. These are individual samples with other probes between
runs. Lean output does not report discarded time.

| Run | FPS | p50 / p95 / p99 / max ms | >16.67 ms | Peak child RSS KiB |
|---|---:|---|---:|---:|
| Vulkan initial | 100.39 | 9.78 / 11.02 / 11.30 / 15.23 | 0 | 1195168 |
| Vulkan private | 108.49 | 9.13 / 10.08 / 10.21 / 14.06 | 0 | 1248140 |
| Vulkan rebuilt | 110.29 | 8.90 / 10.12 / 10.45 / 14.07 | 0 | 1196888 |
| Vulkan repeat control | 100.84 | 9.78 / 10.90 / 11.05 / 14.50 | 0 | 1197020 |
| GL initial | 94.66 | 10.46 / 11.55 / 11.81 / 14.99 | 0 | 1011612 |
| GL private | 102.75 | 9.76 / 10.66 / 10.90 / 15.17 | 0 | 1080804 |
| GL rebuilt | 105.42 | 9.28 / 10.55 / 11.37 / 14.88 | 0 | 1001632 |
| GL repeat control | 93.78 | 10.54 / 11.82 / 12.32 / 14.57 | 0 | 1013692 |

Separate depth-4 traces over frames 153–259 gave median opaque GPU times
of 6.871 → 5.970 ms Vulkan and 8.205 → 7.058 ms GL. Median camera times
fell from 9.403 to 8.647 ms and 10.856 to 9.490 ms respectively. These
are inclusive scopes. Shadow medians changed by less than 0.01 ms.
The Vulkan control trace had one 18.62 ms impact interval at 210.
Ticks, contacts, sweeps, draw and triangle counts, instances, poses and
shadow counts matched. No simulation discard or profiler loss in the
trace window. In the rebuilt profile-off runs, frames 211–259 averaged
106.77 FPS Vulkan and 104.29 FPS GL.

SurfacePreview player
`580cee2cab4b2b550780a47932628bbbfee8751329578197f14d37b38c1847f2`
through PlayVulkan.sh averaged 109.73 FPS on the natural clock over 329
intervals (8.99 / 9.93 / 10.46 / 15.64 ms, zero misses, 180 steps,
15 releases and 1,208,320 KiB peak child RSS). This covers less simulation
time than the fixed route. Seven fixed Vulkan captures at 165, 209, 210,
235, 259, 350 and 440 matched the previous images byte for byte.
The same seven OpenGL captures matched RecorderPreview via Impact.sh.
Both routes matched 450 telemetry rows and 29 script events. Shader
library, submission, pass state, shadow cache and sampling tests passed
582 checks with zero Vulkan validation messages. A neutral metallic/roughness
map forces the full path in the new test. A non-neutral control verifies
that the map affects the image. No other GPU, mobile, web, sustained
120 FPS or human qualification. Local evidence in build/carnage23/surface
includes test.py, bench.sh, stats, verified, report, compressed profiles,
the per-run input scripts and the visual comparisons.

## 12 December 2026 • directional shadow redraws

Based on faa521d2, same 1080p ImpactTank drive, proxies and lighting,
Ryzen 5 5600, GTX 970 driver 580.196.07, X11, uncapped Vulkan immediate
and GL interval zero. A diagnostic build recorded the old cache decision
and compared exact projection and visible caster bytes independently.
Each row covers 329 forced 1/60 s steps (script frames 120–448).
The first mismatch is the reason reported by the original cache.

| Cascade | Changed projection | Stable projection, changed content | Hits |
|---|---:|---:|---:|
| Near | 321 | 8 | 0 |
| Middle | 304 | 25 | 0 |
| Far | 174 | 155 | 0 |

The sun direction never changed. Camera movement changed the snapped
projection. Both tank parts changed key every frame in all three charts.
The shadow proxy bounds are conservative, so this measures key inclusion,
not a count of pixels touched. Before release, frames 120–209 already had
10 middle and 51 far misses on stationary projections. The near projection
changed on all 90 frames. Reusing old depth by age would be unsafe.

A second probe using the original cache logic and the 15 exact release
IDs (player `34916e3bfd96594a029283e716d6444cafac7982b6a201b35346b2df34d826c4`)
found nine stable far projections before release where only the tank group
changed. At 210–259 the released group changed in every middle and far
key and no near keys. Over 210–448 it changed on all 127 stable-projection
misses alongside the tank and other casters. These causes overlap.

The existing compact path was gated on terrain. Large ordinary worlds now
check moving tokens before serializing static keys. This never grants a hit
without the full existing checks. Rigid shadow vertices skip the identity
skin multiply. Opaque non-grid fragments skip cutout UV calculations.
The moving tank still requires all three maps. One extra near redraw occurred
on warmup frame 30 (17 draws, 176,070 triangles) before exact reuse resumed.

Compared against the preceding SurfacePreview fixed traces over frames
153–259. Vulkan median CPU shadow planning dropped from 1.423 to 0.919 ms
with the cache change alone and 0.915 with both changes. GL dropped from
1.564 to 1.213 with both. The Vulkan planning p99 went from 1.601 to 1.042
ms, GL from 1.780 to 1.812. Per-chart GPU medians in ms:

| Backend | Near before / after | Middle before / after | Far before / after |
|---|---|---|---|
| Vulkan | 0.393 / 0.360 | 0.718 / 0.698 | 1.134 / 1.117 |
| OpenGL | 0.391 / 0.371 | 0.646 / 0.637 | 1.028 / 1.031 |

The small GPU differences are not a general GPU speedup. Trace windows
matched ticks, contacts, sweeps, draw, instance, triangle and shadow counts
with no discarded time or profiler losses. The baseline diagnostic player
was `e279d79954a022d4e0ef471543283e1f4665b12b605b448cb46223f28c68fc84`,
the cache-only trial `57ffd20dd6b04da63996070049370196ebc271c6e3430c0caad6f02e4f0f4cad`
and the combined trial `6b302222b53cc22d3fcbafa136390e4385b3d468be089fc43ef9bccd27d2761a`.

Actual player A (SurfacePreview)
`580cee2cab4b2b550780a47932628bbbfee8751329578197f14d37b38c1847f2`
and B (CascadePreview)
`e9139d328b6bd396c68c070ad33c45fdd2ed3855ab379d4e4275b16424e83872`.
PlayVulkan.sh and OpenGL Impact.sh, same 450-frame launcher script and 15
releases, profiling off, natural clock stdout intervals 120–448. These
are whole-frame proxies, not GPU timings. Step counts differ, so compare
the fixed traces for identical simulation work. No discarded-time counter
is available in these lean runs. Storage guard active throughout.

| Run | FPS | p50 / p95 / p99 / max ms | Misses | Steps | Peak child RSS KiB |
|---|---:|---|---:|---:|---:|
| Vulkan A1 | 106.00 | 9.48 / 10.42 / 11.20 / 14.38 | 0 | 187 | 1197504 |
| Vulkan B1 | 111.47 | 8.84 / 9.87 / 10.33 / 12.97 | 0 | 177 | 1206816 |
| Vulkan B2 | 112.42 | 8.71 / 9.92 / 10.29 / 14.59 | 0 | 176 | 1189196 |
| Vulkan A2 | 109.79 | 9.00 / 9.97 / 10.17 / 13.68 | 0 | 180 | 1193724 |
| OpenGL A1 | 100.94 | 10.00 / 10.82 / 11.48 / 14.64 | 0 | 195 | 1010516 |
| OpenGL B1 | 106.08 | 9.27 / 10.47 / 10.55 / 13.85 | 0 | 186 | 1073796 |
| OpenGL B2 | 104.27 | 9.38 / 10.52 / 10.83 / 14.44 | 0 | 190 | 1019376 |
| OpenGL A2 | 105.64 | 9.31 / 10.44 / 10.62 / 13.55 | 0 | 187 | 1016068 |

Launcher p99 improved against the first controls but the second controls
were faster. Vulkan A2 beat both candidate p99 values and GL A2 fell
between them. CPU planning is the repeatable target of this change.
These runs do not establish lower tail latency or sustained 120 FPS.

Seven fixed images per backend at frames 165, 209, 210, 235, 259, 350 and
440 matched SurfacePreview byte for byte. Each run matched all 450 telemetry
rows and 29 script events. The renderer, shader, pass state, sampling and
cache suites passed 592 checks with zero Vulkan validation messages.
The large-world fixture covers stationary reuse, motion and settling against
a forced redraw. Local evidence in build/carnage23/cascades includes
causes.py, cost.py, report.py, per-run inputs, fixed traces and captures.

## 12 December 2026 • first collapse and frozen CCD batches

Base b072a427, Release with challenger enabled. Same proxy tank and yard,
Ryzen 5 5600, GTX 970 (580.196.07), X11, Vulkan immediate, uncapped
1920×1080. Impact.sh runs Play.sh impact. The harness selects the tank
(garage 10–12, prev 16–18, select 22–24), holds throttle from 100 through
420 or the trace end, and triggers the release with shot 210–218.
Local evidence under build/carnage23/ccd includes per-run scripts, logs,
compressed profiles, joined.csv, review.py and live2_report.py.

Three diagnostic drives per build forced one 1/60 s step per rendered
frame. The first 15 releases land on script frame 210, step 199, profiler
frame 212. Baseline median contact phase 6.865 ms included 4.897 ms
continuous detection. Eleven frozen batches for 246 roots took 1.994 ms
wall time. Search and geometry timers overlap across lanes and scopes.
Do not sum them. Coupled solving and closure discovery were each below
1 ms. The late hitch was outside this investigation.

Rejected an earlier deferred-pair shortcut (tracefix). Geometry calls
fell from 2,905 to 2,757, but all 148 saved calls were memo hits. Median
continuous time rose to 5.239 ms and fixed time to 11.554 ms. Three
natural-clock release frames were faster (13.24–13.57 ms) but occurred
one rendered frame earlier than controls. That did not establish a
matched gain.

The second candidate resets lane-local poses, anchors and bounds for the
two endpoints of every frozen root, on every lane before dispatch. A lane
can claim any root. The full reset remains for dense batches and sensor
queries. No cached collision result crosses a batch boundary for a queried
body. No change to the contact predicates, queue, order or solver.

SHA-256 identities, with the diagnostic player using the prior fixed-step
and render counters on both sides

| Item | SHA-256 |
|---|---|
| ImpactTank.judas | 79372847e1939703dffe0997302b98d05af9778f1e350ee5f174582d91284500 |
| tracebase | 04212f2250c06e14de87ddb69ae6911ae7dd04d553d491c468700b17c3bafc2a |
| tracebatch | 7f609f9f9cd749ff1572db78e266b47bbf20b3062da4f3138a44b1d28cc97753 |
| CascadePreview | e9139d328b6bd396c68c070ad33c45fdd2ed3855ab379d4e4275b16424e83872 |
| PairBatchPreview | e3f7053638d70cb95200deff46011f1b17e008d87cc87ac34f46885319138fba |

Depth-four diagnostic results in milliseconds. Each cell is the median
of three runs, summing inside each run first for the five following ticks.
Frame intervals use line-buffered telemetry. Counters and CPU scopes are
joined to present and profiler frame IDs.

| Script frames | Build | Frozen wall | Continuous | Contact | Fixed | Frame intervals |
|---|---|---:|---:|---:|---:|---:|
| 210 | base | 1.994 | 4.897 | 6.865 | 11.325 | 14.423 |
| 210 | batch | 1.808 | 5.008 | 6.985 | 11.735 | 15.342 |
| 211–215 | base | 1.705 | 4.375 | 10.769 | 14.707 | 40.216 |
| 211–215 | batch | 1.342 | 4.021 | 10.344 | 14.338 | 40.425 |

Across 210–215 the frozen batches took 3.692/3.698/3.893 ms before and
3.133/3.578/3.113 ms after. The same direction held across 216–259
(19.262 to 17.195 ms median total). The narrower reset consistently
reduced batch time here. Whole-frame acceleration remains unproven.
Release fixed time went up, including a JS median of 3.809 to 4.158 ms.

All runs kept 54 accepted events, 93 contacts, 376 coupled sweeps and
2,905 geometry calls on release. The next five ticks kept another 49
events, 397 contacts, 308 sweeps and 2,786 geometry calls. Frames 153–259
matched per-step counts and rendered workload with no simulation discard
or profiler loss. All 268 telemetry rows and script events matched, including
dynamic positions and velocities at six decimal places. The unmodified
harness in the preview matched all 450 fixed telemetry rows, 29 events and
seven PNGs byte for byte (165, 209, 210, 235, 259, 350, 440).

Natural clock through PlayVulkan.sh, profiling off, frames 120–448.
Intervals in ms, RSS in KiB. Release aligned by first JS release, not a
common physics tick. These runs do not expose discarded simulation time.

| Run | p50 / p95 / p99 / max | >16.67 | Steps | RSS | Release frame | Release ms | Next five total |
|---|---|---:|---:|---:|---:|---:|---:|
| baseline1 | 8.93 / 10.04 / 10.41 / 13.47 | 0 | 179 | 1189488 | 211 | 13.47 | 38.44 |
| baseline2 | 9.49 / 10.10 / 10.63 / 15.09 | 0 | 183 | 1197724 | 211 | 15.09 | 42.02 |
| baseline3 | 8.71 / 9.87 / 10.24 / 14.05 | 0 | 176 | 1193780 | 211 | 14.05 | 37.85 |
| pair1 | 8.84 / 10.05 / 10.86 / 13.40 | 0 | 178 | 1185708 | 210 | 13.4 | 37.3 |
| pair2 | 8.90 / 10.07 / 10.38 / 13.38 | 0 | 179 | 1181232 | 210 | 13.38 | 37.97 |
| pair3 | 8.93 / 9.91 / 10.22 / 14.04 | 0 | 179 | 1177124 | 210 | 14.04 | 37.93 |

Median launcher release fell from 14.05 to 13.40 ms, but release moved
from frame 211 to 210. Median run p99 barely changed (10.41 to 10.38 ms).
No 60 Hz misses in these windows. This is a batch-cost improvement only,
with no claim of a sustained 120 Hz budget or human acceptance. Impact
timing, scheduling, MK2 physics and mesh entry and continuation passed.
All 70 scheduling state hashes matched the previous build.

## 12 December 2026 • JudasJS first-collapse boundary

Base c1deb737. Same proxy tank, impact garage input, throttle and shot
windows, 1080p Vulkan immediate, X11, uncapped Ryzen 5 5600 and GTX 970
(580.196.07). Engine and game identities below are SHA-256. The first
probe on the prior build found 19 motion changes, 1.448 ms median in
record maintenance alone and 0.055 ms in measured bridge dispatch across
236 calls. This motivated an ordered native batch. In both comparisons
below the engine is identical within a pair. Only workshop.js changes.

| Item | Identity |
|---|---|
| ImpactTank.judas | 79372847e1939703dffe0997302b98d05af9778f1e350ee5f174582d91284500 |
| Original script | 9031b81e6304e34960c740ee73dddf35ee56223fc61fd323b436b8aeb24378b8 |
| Batch script | d910d31c3a63dad669dcbfe08fd589036a6bea92ae2becb09be019124ff19060 |
| First probe | ea476a7e9307d6876691c0cf1f1637f234c32d867eadc6e28d5156f4837de185 |
| Paired instrumented player | 548fee2c0650553878a7f4c8dd882fb018f2c6d66c207709f02c507ddb378bef |
| Normal player | d04ff0a217c34046cf537c345d10500b8f38098dd9eff6523901c5b09f33fc50 |

The diagnostic player uses the fixed 1/60 s drive from the CCD experiment
and depth-four profiling. A local probe times the lifecycle JS_Call,
Impl::Native, BindingRegistry handler and world motion/compaction code.
The VM estimate subtracts native intervals and the probe's per-operation
accounting from JS_Call. It includes wrappers, VM entry/exit and any GC.
Dispatch covers operation conversion, context construction and lookup.
Handler time includes argument and result marshalling and native work.
These limits matter when estimating potential compiler wins. No recursive
native entries were recorded in the measured ticks. Split output is
printed after timing, inside the outer profiler scope. Individual medians
need not sum. Scripts run in order A B B A A B, with A the original.

Release at frame 210 / tick 199, medians of three in ms

| Measure | Individual | Batch |
|---|---:|---:|
| Calls through __judas | 236 | 222 |
| Script fixed loop before printing | 3.779 | 2.494 |
| QuickJS-side estimate | 1.454 | 1.445 |
| Host outside JS_Call | 0.067 | 0.073 |
| Probe bookkeeping | 0.020 | 0.020 |
| Dispatch outside handlers | 0.050 | 0.044 |
| Native handlers, inclusive | 2.140 | 0.916 |
| Of which record maintenance | 1.443 | 0.350 |
| Outer fixedUpdate profiler scope | 3.787 | 2.502 |
| Entire simulation tick | 11.075 | 10.161 |
| Frame interval | 14.191 | 13.668 |

All three batch callbacks (2.490, 2.839, 2.494 ms) beat all three
controls (3.587, 3.779, 3.810 ms). Frame intervals were noisier,
including one 15.426 ms batch release. Across frames 211–215, median
summed fixedUpdate was 2.112 to 2.155 ms, simulation 14.355 to 14.017
and frame intervals 40.072 to 40.186. These five ticks made the same
84/96/72/96/72 calls with no promotions. The saving is event-specific.

The script now gathers directly affected parts and then dependants in
support order. One makeDynamic call replaces 15 individual transitions.
Four rubble transitions remain sequential because each placement query
can see the preceding body. The engine still applies ordinary motion
changes in order, redirects identity immediately and compacts static
records once. The existing scalar route remains available on older SDKs.

All six traces matched the CCD control's 268 telemetry rows and script
events, including dynamic positions and velocities to six decimals and
the last captured PNG. Contacts, sweeps, CCD event counts, geometry
calls and draw workload matched over 153–259 with no simulation discard
or profiler loss. The normal preview matched 450 fixed telemetry rows,
29 script events and seven images byte for byte against PairBatchPreview.

Normal PlayVulkan.sh → Impact.sh, no probe or profiler, frames 120–448.
Line-buffered intervals in ms and peak child RSS in KiB. Same A B B A A B
order. The first JS release identifies the interval even when the
natural clock places it one frame later. Lean runs do not measure discard.

| Run | p50 / p95 / p99 / max | >16.67 | Steps | RSS | Release frame | Release ms | Next five total |
|---|---|---:|---:|---:|---:|---:|---:|
| old1 | 9.18 / 9.94 / 10.17 / 13.02 | 0 | 181 | 1198088 | 211 | 13.02 | 40.91 |
| old2 | 8.90 / 9.97 / 10.26 / 13.11 | 0 | 178 | 1197564 | 210 | 13.11 | 37.63 |
| old3 | 8.78 / 10.01 / 10.16 / 13.58 | 0 | 177 | 1192116 | 210 | 13.58 | 38.24 |
| new1 | 9.20 / 9.99 / 10.43 / 12.69 | 0 | 182 | 1178736 | 210 | 12.69 | 41.44 |
| new2 | 8.80 / 9.98 / 10.27 / 12.53 | 0 | 178 | 1192568 | 210 | 12.53 | 39.31 |
| new3 | 8.98 / 9.93 / 10.43 / 12.89 | 0 | 179 | 1192028 | 211 | 12.89 | 37.58 |

Median release improved from 13.11 to 12.69 ms. The next five frames
totalled 38.24 versus 39.31 ms and median run p99 rose from 10.17 to
10.43 ms. All six stayed below 16.67 ms in these windows. Keep the
opt-in operation for bulk transitions. The original spike was dominated
by native handlers, so this pass did not implement a C++ gameplay kernel
or compiler. For a future kernel comparison, isolate the JS support walk
and spatial selection before velocity writes and require the same ordered
IDs and impulses. The measured VM residual includes other scripts and is
not all available to one kernel. This does not qualify 120 Hz.

Local evidence in build/carnage23/js includes probe.py, probe2.py,
split.py, compare.py, live_report.py, profiles, inputs and captures.

The original game Impact.sh with installed SDK SHA-256
79af06f674ca1f48b2c73b12b951a6347ac648cd1c14ec5984752a4b428065f7
also matched the 450 fixed telemetry rows and 29 events via scalar
fallback. It was not used for the timing comparison. Script, batched
query and registry tests passed 91, 19 and 20 checks respectively.
The JudasJS inventory and type check passed without runtime enumeration.

## 12 December 2026 • first generated native JudasJS game

Base 8296748e with [opt-in compilation](judasjs/native-export.md).
The TypeScript parser translated the actual annotated walkSupports function
in Carnage's workshop.js to a C++ loop. The standalone Release player linked
the generated translation unit. The normal Linux exporter packaged 105 assets
and ten scenes from an independent copy of the proxy project. No compiler,
developer project argument or external SDK was needed at launch.

| SHA-256 identity | Value |
|---|---|
| Packaged player | 9259ed639894e2ce0e1c3382e4665d868368232372c6cd9c4285af79e02ebe47 |
| Exporter | 2d26b648bd541b5e1c99d2de769fba21d4afa32538a37cbe362f69565ef9d728 |
| Packaged workshop.js | 65db92255a3c39cc50848206a4ad683af805668fe4556075f50eedac42bdb0cc |
| Generated C++ | 71fc76bbe46a2d69e9872f9b9510bda484defab12a44f7797bce8151f45a3db5 |
| ImpactTank.judas | 79372847e1939703dffe0997302b98d05af9778f1e350ee5f174582d91284500 |

Timing counters added around the call after code generation produced
byte-identical C++ on regeneration. Same 608-node graph and package for
both paths. JUDAS_DISABLE_NATIVE_JS=1 selects the QuickJS control.
A separate trace-enabled visual drive confirmed native execution and
eight dependent releases in addition to seven directly affected parts.
All 450 telemetry rows, 29 script messages and seven screenshots matched
the preceding script preview. The game launcher sets Vulkan and the same
challenger hull options as Play.sh, then starts the exported judas with
no project argument.

### Fixed 1/60 s replay

Use the preceding tank route through frame 225, release at frame 210,
profiler frame 212, tick 199. The JS performance.now counters include
dispatch overhead. Invocation includes function source matching, view
validation, scratch copies, execution and writeback. Complete adds the
live-state copy, exclusion of already selected bodies and consuming
output indices into the ordered release batch. It excludes subsequent
native promotions and physics, included in the larger scopes below.
Both paths build the compact adjacency arrays in JS once per yard load.
Separate short captures measured 0.350/0.354 ms with QuickJS and
0.340/0.346 ms with native enabled (initial yard / garage reload).
This preparation is common to both paths, outside the release tick.

| Median ms, three runs each | QuickJS | Generated C++ |
|---|---:|---:|
| Support invocation | 0.10433 | 0.01252 |
| Complete support walk | 0.12173 | 0.03046 |
| All fixedUpdate scripts | 2.147 | 1.985 |
| Simulation tick | 9.204 | 9.125 |
| Next five fixedUpdate totals | 1.784 | 1.789 |
| Next five simulation totals | 13.186 | 12.927 |

The deep pilot and first three attributed traces overflowed the profiler
and were excluded. Six depth-four traces with per-asset attribution off
(ref2–4, cpp3–5) had no profiler loss. Each matched all 226 telemetry rows
and 24 events of its peers. No simulation discard over the six measured
ticks. Release retained 93 contacts, 376 coupled sweeps and 54 CCD events.
Contacts, sweeps, event and geometry counts also matched for the next five
ticks. The 226-frame script ends throttle earlier than the long replay,
so the last row is compared only within the short set.

### Normal launcher

Ryzen 5 5600, GTX 970 driver 580.196.07, SDL X11, 1920×1080 Vulkan,
uncapped, profiling and native trace off. Natural-clock line-buffered
intervals over frames 120–448, in ms. The lean harness does not expose
discarded simulation time. These runs used the storage guard.

| Route | p50 / p95 / p99 / max | >16.67 | Steps | RSS KiB | Release frame |
|---|---|---:|---:|---:|---:|
| QuickJS 1 | 8.81 / 9.91 / 10.27 / 12.50 | 0 | 178 | 1181448 | 210 |
| Native 1 | 9.30 / 9.98 / 10.54 / 12.97 | 0 | 182 | 1181420 | 211 |
| Native 2 | 9.14 / 9.97 / 10.36 / 12.69 | 0 | 180 | 1177140 | 210 |
| QuickJS 2 | 8.88 / 9.93 / 10.34 / 12.27 | 0 | 177 | 1193160 | 211 |

The walk saved about 91 microseconds on release. Both native p99 values
were slightly higher than the controls. There is no demonstrated whole-game
speedup. These results isolate dispatch on a shared typed representation,
not the benefit of changing the previous object graph to arrays. Keep
compilation opt-in. Prioritise a repeated, larger workload before expanding
the language. Local evidence in build/carnage23/aot includes test.py,
read.py, check.py, inputs, profiles, visualfinal and launcher logs.

## 12 December 2026 • floating-point NPC poses in an exported game

Base 21a96e7f with f64 support. On the same proxy-tank garage route, a
scouting probe on the previous workshop.js sampled 118 simulation ticks.
Crowd logic averaged 289 µs, runner 43 µs and track controls 34 µs. Steering
took 114 µs including 93 µs reading native character velocities. NPC pose
updates ran on 93 ticks and averaged 99 µs over all ticks, including 73 µs
constructing rotations and writing transforms. The probe counted each
write separately, so its timings are for selection only.

The actual workerPose source packs seven doubles per worker (position,
heading, gait phase, pace, infection flag) and returns twelve world-space
position/quaternion records in an 84-double buffer. The generated player
uses addition, subtraction, multiplication, division, unary negation,
conditional expressions, sine and cosine. It preserves the existing
visibility, pose cadence and transform write order. Each worker reuses
the JS views, with the function source string cached at module load.
The native call checks the source, validates and copies views, executes the
loop, and copies modified output back. C++ was built without fast math
or contraction. The i32 support function remains compiled in both cases.

| SHA-256 identity | Value |
|---|---|
| Release player | 5c91e02518447dc9ada9539986e277d1255368a18402ea431a37906c9a15f52e |
| Linux exporter | 86a061b0eafd11118e646e2d5f1a9bde3a8029c246a32ea77157f59fb9601a86 |
| Generated C++ | 46b0bac1bccc35727f18befe93aa62386a115348a98ed32ab540e3c9329e8466 |
| workshop.js | fc6b7d484b3015bde7b6e7159e52303b0e064abc38f8af37e0c508ccf480de85 |
| ImpactTank.judas | 79372847e1939703dffe0997302b98d05af9778f1e350ee5f174582d91284500 |

The same exported executable ran six 271-frame 1/60 s drives in order
JS, native, native, JS, JS, native. Only the JS control sets
JUDAS_DISABLE_NATIVE_F64=1. Use the previous replay inputs, ending
throttle at 270. Depth four, script attribution off, profiler IDs
154–271 (script frames 152–269). Every run matched all 271 telemetry
rows, 26 events, per-tick pose counts, contacts, sweeps, CCD events
and geometry counts. No profiler loss or discarded time in this window.

| Cost in µs | QuickJS | Native |
|---|---:|---:|
| Prepare and invoke per posed worker, mean | 13.774 | 2.651 |
| Including all 12 writes per posed worker, mean | 64.500 | 54.374 |
| Complete pose cost per tick, mean | 79.806 | 67.276 |
| Complete pose cost per tick, p95 | 185.841 | 154.182 |
| Entire fixedUpdate script phase per tick, mean | 388.660 | 383.890 |
| Entire simulation tick, mean | 1857.057 | 1882.307 |

Each run posed 146 workers across the window. The timer starts before
packing inputs and stops after writing the last transform. It excludes
one-time setup and publishing the counters. Tick costs include ticks
without poses. The per-worker reduction was 15.7% including consumption,
versus 5.2× faster for packing and invocation alone. The script and
simulation totals include unrelated work and do not establish a gain.

### Unprofiled exported PlayVulkan.sh

Same Ryzen 5 5600, GTX 970 driver 580.196.07, X11, 1920×1080, uncapped
Vulkan with the storage guard. Natural-clock line-buffered frame
intervals in ms for frames 120–448. Lean telemetry omits time discarded.

| Path | p50 / p95 / p99 / max | >16.67 | Steps | RSS KiB | Release frame |
|---|---|---:|---:|---:|---:|
| QuickJS 1 | 8.89 / 10.15 / 10.46 / 12.30 | 0 | 178 | 1181424 | 210 |
| Native 1 | 8.91 / 9.91 / 10.13 / 12.72 | 0 | 178 | 1193468 | 210 |
| Native 2 | 9.14 / 9.97 / 10.36 / 12.69 | 0 | 180 | 1177140 | 210 |
| QuickJS 2 | 8.71 / 9.82 / 10.05 / 11.91 | 0 | 176 | 1198040 | 211 |

No reproducible whole-frame gain. Native p99 was inside the control
range. No measured window reached a sustained 120 Hz. The transform
writes and JS object creation after the native call still cost about
52 µs per posed worker. A packed transform submission is a more direct
next experiment than adding more arithmetic operations.

Both fixed 450-frame exported drives matched the original 450 telemetry
rows, 29 events and seven PNGs byte for byte. Successful pose calls in
the trace went from 593 to zero with only f64 disabled. Both traces
still executed the i32 support walk. A separate diagnostic project run
compared each of 593 native poses against the JS loop and the original
object-based formula. All 49,812 components matched the typed JS path
under Object.is. Compared with the original, all were numerically equal,
with 625 signed-zero differences from simplifying quaternion products.
The first diagnostic mixed buffered output with trace text. Repeating
with separate streams gave 593 complete comparisons and all seven
matching images. No timing results come from these diagnostic runs.

The generator and runtime tests cover both numeric types in one module,
partial fallback for unsupported functions, offset views, aliasing,
stale source, type mismatch, non-finite values and rejected stores without
partial publication. The final static check for nonstandard Math bindings
regenerated byte-identical C++ for the exported module. Generated sine
and cosine assume the standard unmodified Math functions. Cross-platform
equivalence, a general vector class and human validation are outside this
pass. Local evidence is under build/carnage23/f64 including hot.py,
metrics.py, visual, visualref, separate, input files and profiles.

The installed SDK also completed the original Impact.sh drive on the
fallback path, matching all 450 telemetry rows and 29 events. The SDK
and previous native export were left in place.

## 2026-12-12 — Packed worker pose submission

Judas base fbc3cfc2 and Carnage base 7bf4d60. Both Linux exports used
the same Release player and generated i32 and f64 kernels. A used 12
scalar setters per worker. B cached link IDs at setup and submitted the
same pose buffer once. Both applied all 12 world placements in order.
SHA-256 identities follow.

```
player  0c3680b1fabc99208baa90bff880c1d191ed58f41800b1211367ebf4abebe803
C++     46b0bac1bccc35727f18befe93aa62386a115348a98ed32ab540e3c9329e8466
scene   79372847e1939703dffe0997302b98d05af9778f1e350ee5f174582d91284500
A JS    fc6b7d484b3015bde7b6e7159e52303b0e064abc38f8af37e0c508ccf480de85
B JS    1ef2b17561d8051452c0ef36222b014c1106ea99500b698e7c0b2904d1139079
```

Ryzen 5 5600, GTX 970, 580.196.07, X11 Vulkan, 1920×1080 uncapped
with VSync off. ImpactTank with proxy shadows, garage 10–12, prev
16–18, select 22–24, throttle 100–420 and shot 210–218. Fixed 60 Hz
diagnostics ended at frame 270 with throttle held. In A B B A A B order
each replay matched 271 telemetry rows and 26 events. Profile frames
154–271 matched across 118 steps including contacts, CCD, geometry
and zero discarded time. Each run posed 146 workers over 93 ticks.
Depth 4, script attribution off. Script timers covered input preparation
through generated math and then through the last write, excluding setup
and counter emission.

Mean per worker fell from 53.751 to 32.413 µs including math and
conversion. Input and math took 2.562 and 2.682 µs respectively.
Pooled tick times in µs include ticks without animation.

| Scope | Mean | p50 | p95 | p99 | Max |
|---|---:|---:|---:|---:|---:|
| A poses | 66.51 | 56.32 | 154.27 | 161.76 | 176.54 |
| B poses | 40.11 | 32.66 | 92.05 | 103.53 | 142.76 |
| A fixedUpdate | 381.49 | 359.31 | 464.02 | 484.47 | 2019.91 |
| B fixedUpdate | 370.92 | 338.23 | 551.12 | 643.55 | 1999.45 |
| A simulation | 1857.74 | 1986.84 | 3902.86 | 4875.11 | 9461.20 |
| B simulation | 1883.06 | 2004.55 | 3844.77 | 4877.70 | 9409.54 |

Unprofiled PlayVulkan.sh natural-clock intervals 120–448, milliseconds.
Loading excluded. No interval exceeded 16.67 ms. Lean logs lack discard
counters and step counts vary. Release frame and interval appear together.

| Run | p50 | p95 | p99 | Max | Release | Steps | RSS KiB |
|---|---:|---:|---:|---:|---|---:|---:|
| A1 | 8.836 | 10.736 | 14.388 | 15.612 | 211 / 12.161 | 181 | 1181760 |
| B1 | 8.853 | 9.904 | 10.287 | 12.167 | 210 / 12.167 | 178 | 1193712 |
| B2 | 8.891 | 9.939 | 10.322 | 12.109 | 211 / 12.109 | 178 | 1193460 |
| A2 | 8.794 | 9.941 | 10.448 | 11.921 | 210 / 11.921 | 177 | 1203360 |

All three B runs reduced pose cost. B2 in the profiled series had a
slower overall script update. Pooled script p99 rose and the frame
medians still missed 8.33 ms. These runs support the local saving only.

The 450-frame fixed replay matched all telemetry, 29 events and seven
PNG captures at 165, 209, 210, 235, 259, 350 and 440. Vulkan reported
device loss on the first creation attempt for the B visual capture and
succeeded on retry. No timing run logged that warning.

Separate instrumented project runs read back position, quaternion and
scale after each submission. All 7,116 transforms matched across 593
native pose calls per drive. The installed SDK ran Impact.sh via the
scalar fallback and matched 450 telemetry rows and 29 events.
Script checks passed 91/91 with and without the compiled module,
binding registry 20/20 and static API checks passed. Local evidence
is under build/carnage23/poses including metrics.py, readback.py,
hashes, inputs, profiles and screenshots. Automated Linux validation
only. Other platforms and human testing remain open.

## 2026-12-12 — Native crowd steering and posing together

Engine base 86338860, game base 5ccdc76. The same Linux Release export
runs the marked steering loop and worker animation either in QuickJS
(A, JUDAS_DISABLE_NATIVE_F64=1) or generated C++ (B). Both use setPoses
and native i32 support traversal. Both take the same snapshot of positions
and velocities, then apply interactions and writes in actor order.
Visibility, retirement, raycasts and character bindings remain in JS.
Recruitment recomputes the newly following actor immediately in JS.
The 12-row buffer includes retired slots whose outputs are ignored.

| SHA-256 | Identity |
|---|---|
| Player | ca5ed9f8d02519e42dbcdbae2191eeac05bf0e8e155a9e83669fa689db29c94a |
| C++ | 112e4c38f51a54b853889e9391648092577e954ecec93a0fe319e472015d16a8 |
| workshop.js | ccf92b6e72ff39a2f8cf099308ca3df6108f4f8d565b5e5be826ae0bbcc16f03 |
| ImpactTank | 79372847e1939703dffe0997302b98d05af9778f1e350ee5f174582d91284500 |

Same drive inputs, windows and presentation as the packed pose pass.
Ryzen 5 5600, GTX 970 580.196.07, X11 Vulkan, 1920×1080 uncapped,
VSync off. Fixed A B B A A B, 271 frames each. All matched the previous
export's telemetry, 26 events, pose counts and physics counters including
contacts, sweeps and CCD. No profile loss or discarded time in the 118
steps per run at frame IDs 154–271. Times below in µs across 354 samples
per mode. Steering includes dispatch, validation and copying. Crowd
includes gathering input, steering, applying results and posing.
These scopes overlap.

| Scope | Mean | p50 | p95 | p99 | Max |
|---|---:|---:|---:|---:|---:|
| A steering | 19.01 | 18.88 | 19.75 | 25.25 | 29.01 |
| B steering | 3.15 | 3.13 | 3.47 | 4.28 | 5.15 |
| A crowd | 243.60 | 233.13 | 313.68 | 329.61 | 478.76 |
| B crowd | 211.59 | 203.97 | 265.01 | 287.02 | 368.25 |
| A fixedUpdate | 390.28 | 370.73 | 452.15 | 590.40 | 2056.78 |
| B fixedUpdate | 359.26 | 343.48 | 404.34 | 539.84 | 1941.81 |
| A simulation | 1881.46 | 2047.49 | 3865.50 | 4918.92 | 9662.37 |
| B simulation | 1851.09 | 2033.07 | 3819.19 | 4894.36 | 9094.06 |

Steering averaged 6.03× faster. Complete crowd cost fell 13.1% and
fixedUpdate fell 7.9%. This includes native animation. One additional
pair using the previous packed export (identities in the preceding
section) averaged 374.44 µs for QuickJS fixedUpdate and 353.62 µs
with native animation alone. That earlier loop had no steering buffer
or crowd timers. The results do not establish an incremental win over
the prior native export at 12 actors. Snapshot packing and world access
deserve measurement before widening the compiler further.

Unprofiled PlayVulkan.sh natural-clock intervals 120–448 in ms.
Loading excluded, discarded time unavailable in lean logs. No intervals
exceeded 16.67 ms. No reproducible frame gain or sustained 120 Hz.

| Run | p50 | p95 | p99 | Max | Release frame / ms | Steps | RSS KiB |
|---|---:|---:|---:|---:|---|---:|---:|
| A1 | 8.711 | 9.844 | 10.004 | 12.236 | 211 / 12.236 | 175 | 1181256 |
| B1 | 8.960 | 9.921 | 10.117 | 12.169 | 211 / 12.169 | 179 | 1193448 |
| B2 | 8.888 | 9.867 | 10.028 | 12.029 | 210 / 12.029 | 178 | 1177568 |
| A2 | 9.008 | 10.184 | 10.842 | 12.674 | 211 / 12.674 | 180 | 1198236 |

The two fixed 450-frame launcher drives matched all telemetry, 29
events and seven PNGs against the historical reference. The native
trace counted 437 steering and 593 pose calls. A counted zero native
f64 calls. A separate Node fixture ran the old and new JS crowd methods
through 512 four-tick cases with mocked interaction and visibility
inputs, including recruitment, damage and retirement.

Separate instrumented project runs compared the original game script
with the new native version after each of 437 crowd updates. All 5,244
actor records matched including positions, velocities, phase, heading,
dodge and behaviour flags (absent angles and dodge treated as zero).
The installed SDK matched 450 rows and 29 events on Impact.sh via
fallback and passed the standard, impact and rescue harnesses.

### Steering scale in isolation

The local scale.cpp fixture links the exported generated translation
unit with the engine's QuickJS library. Synthetic rows use the actual
steerCrowd source. All outputs matched with Object.is over 64 input
ticks per size. Median of three loop averages in µs per batch, A B B A
A B, ceil(24000 / rows) calls each. Includes the native adapter and
buffer copies. Inputs were already packed. This excludes gathering,
binding writes, animation, physics and rendering. Only 12 actors were
tested in the game itself.

| Rows | QuickJS | Native | Ratio |
|---:|---:|---:|---:|
| 12 | 14.060 | 1.092 | 12.9× |
| 48 | 56.494 | 3.243 | 17.4× |
| 192 | 225.255 | 12.214 | 18.4× |
| 768 | 898.882 | 82.723 | 10.9× |

Local evidence under build/carnage23/crowd includes hashes, replay
inputs, profiles, metrics.py, scenarios.mjs, readback.py and scale.log.
The compiler differential suite passed on the desktop after sandbox
Node subprocess creation returned EPERM. Script and registry checks
passed 91/91 and 20/20. Linux automation only, no human qualification.

## 2026-12-12 — Persistent steering history and packed motor bindings

Judas base d2c73b4d, Carnage base 0e47dc1. The old and new scripts
used identical Linux Release players, generated C++ and ImpactTank
content. Previous native used per-entity object access. Packed native
used one read and one velocity commit per crowd tick. Packed QuickJS
used the new bindings with JUDAS_DISABLE_NATIVE_F64=1. Native i32
remained enabled throughout.

The VM owns persistent typed arrays for IDs, motion and steering history.
The C++ bindings borrow storage during calls and resolve live motors each
time. No external state registry or persistent pointers. Generated math
still uses the checked scratch-copy adapter. The game now commits velocity
after the actor loop, preserving actor order and skipping newly retired
actors. This workload needs no intermediate velocity reads. The old SDK
continues using per-entity motor access.

| SHA-256 | Identity |
|---|---|
| Player | 46cc04d39b5cd670b0d4cf0db5ee74e5b1469f3c5bf99edb3b9114a649982ded |
| Generated C++ | 112e4c38f51a54b853889e9391648092577e954ecec93a0fe319e472015d16a8 |
| Previous script | ccf92b6e72ff39a2f8cf099308ca3df6108f4f8d565b5e5be826ae0bbcc16f03 |
| Packed script | 83e747134bbd34583a715ce5989746165411f4fcf8a51b1852ce0b0c7eebf764 |
| Scene | 79372847e1939703dffe0997302b98d05af9778f1e350ee5f174582d91284500 |

Same 12-actor drive and windows as above. Ryzen 5 5600, GTX 970
580.196.07, X11 Vulkan 1920×1080 uncapped with VSync off. Fixed
replays used previous native, packed native, packed QuickJS, then
reverse order, then the first order again. Depth four, individual
script attribution off. Times in µs include input and output work.
Scopes overlap.

All nine runs matched 271 telemetry rows and 26 script events. Frame
IDs 154–271 matched on pose counts (146 over 93 ticks), contacts,
sweeps, CCD events and geometry, with one step per frame and zero
discarded time and profiler loss. Each mode has 354 samples.

| Scope | Mean | p50 | p95 | p99 | Max |
|---|---:|---:|---:|---:|---:|
| Previous native fixedUpdate | 359.674 | 343.173 | 403.571 | 490.154 | 1958.594 |
| Previous native simulation | 1861.467 | 2018.26 | 3886.098 | 4906.331 | 9211.168 |
| Previous native crowd | 212.875 | 206.319 | 266.613 | 284.006 | 336.815 |
| Packed QuickJS fixedUpdate | 254.515 | 239.967 | 312.469 | 333.499 | 1963.532 |
| Packed QuickJS simulation | 1761.508 | 1903.239 | 3805.886 | 4780.253 | 9783.628 |
| Packed QuickJS crowd | 107.544 | 98.296 | 178.497 | 187.724 | 192.323 |
| Packed native fixedUpdate | 225.832 | 216.459 | 265.772 | 282.703 | 1868.133 |
| Packed native simulation | 1715.751 | 1892.834 | 3708.372 | 4768.181 | 8994.74 |
| Packed native crowd | 77.888 | 71.841 | 129.374 | 139.172 | 179.278 |

The complete crowd mean fell 63.4% against previous native. With the
same packed API, native reduced crowd time 27.6% and fixedUpdate time
11.3% against QuickJS. This comparison includes both steering and
animation. The combined change reduced mean simulation time 7.8%
versus previous native. This does not predict GPU-bound frame gains.

Unprofiled PlayVulkan.sh, natural-clock intervals 120–448 in ms. Startup
excluded. Both modes ran compiled steering and animation. Lean telemetry
omits discarded time. Frame medians missed 8.33 ms and the packed runs
straddled the previous p99. No consistent improvement in frame time.

| Native path | p50 | p95 | p99 | Max | Release frame / ms | Steps | RSS KiB | >16.67 |
|---|---:|---:|---:|---:|---|---:|---:|---:|
| Previous 1 | 8.823 | 9.901 | 10.241 | 12.184 | 211 / 12.184 | 177 | 1198272 | 0 |
| Packed 1 | 8.728 | 9.892 | 10.188 | 12.607 | 211 / 12.607 | 176 | 1199428 | 0 |
| Packed 2 | 9.321 | 10.047 | 10.452 | 11.628 | 211 / 11.628 | 183 | 1197692 | 0 |
| Previous 2 | 8.907 | 9.942 | 10.237 | 11.755 | 211 / 11.755 | 179 | 1176600 | 0 |

Both packed fixed 450-frame launcher runs matched all telemetry, 29
events and seven PNGs against the historical reference. Native executed
437 steering and 593 pose calls, versus zero f64 calls with the switch
disabled. The local Node comparison covered 512 four-tick scenarios
with mocked motor and raycast inputs, through both binding paths.

Separate instrumented project runs matched 5,244 actor records over 437
ticks against the previous script, including positions, velocities,
heading, phase, dodge, following, visibility, moving and retirement.
The installed SDK fallback matched 450 telemetry rows and 29 events
via Impact.sh. Standard drive, impact and rescue checks passed.
Presentation and motor validation, 91 script checks and 20 registry
checks passed. Automated Linux checks only. Human testing, networking
and other platforms remain unverified. Local evidence is under
build/carnage23/motion including hashes, inputs, metrics.py, profiles,
screenshots, readback.py, scenarios.mjs and launcher logs.

## 2026-12-12 — Engine-scheduled delivery instance

Judas base 594da44f, Carnage base c4e8a90. The tracked vehicle's
elapsed time, checkpoint and finish state advance in a generated
body-bound instance. The engine reads the body and calls the step before
the legacy fixed callback. A separate ArrayBuffer receives a copy for
the existing HUD, telemetry and public save fields. The script still
uses QuickJS for module loading, construction, consuming that snapshot
and other gameplay. These are mixed-runtime player timings.

| SHA-256 | Identity |
|---|---|
| Player | af12d2ca0f1d872464648cf018b2ec7bcf8a4d4fbc555ec4e7f55d7e2c9ea54d |
| Generated C++ | 81ffab83e0ca173cfb085ad23311b365403ace383ffdf358a07fc6ea90af227e |
| workshop.js | 418ce841f849d6f8daaffbd40ca9b1128cef8e8e146f3d616032376cbfe1a89b |
| ImpactTank | 79372847e1939703dffe0997302b98d05af9778f1e350ee5f174582d91284500 |

Same 1080p drive on Ryzen 5 5600, GTX 970 driver 580.196.07,
X11 Vulkan, uncapped with VSync off. Same exported PlayVulkan.sh,
A with JUDAS_DISABLE_FIXED=1, B with the instance enabled. Both
keep the compiled i32 and f64 functions enabled. Fixed A B B A
runs matched 271 telemetry rows, 26 events, pose counts and physics
counters. Profile frame IDs 154–271, one step each, no discarded
time or profiler loss. Pooled µs over 236 ticks per path. Depth four,
script attribution off. The existing JavaScript fixedUpdate label
includes both scheduling and the output bridge. Simulation includes
the fixed callbacks.

| Scope | Mean | p50 | p95 | p99 | Max |
|---|---:|---:|---:|---:|---:|
| A fixed callbacks | 227.143 | 214.625 | 269.718 | 391.538 | 1876.718 |
| B fixed callbacks | 224.925 | 214.264 | 262.816 | 280.389 | 1851.060 |
| A simulation | 1735.583 | 1903.108 | 3671.353 | 4747.942 | 8912.124 |
| B simulation | 1718.044 | 1894.452 | 3698.173 | 4764.333 | 8989.450 |

Natural-clock intervals 120–448 in ms, loading excluded. No intervals
above 16.67 ms. Lean logs omit discarded time. The first A run had a
higher tail, but the repeat overlapped B. No clear whole-frame win
and no sustained 120 Hz.

| Run | p50 | p95 | p99 | Max | Release frame / ms | Steps | RSS KiB |
|---|---:|---:|---:|---:|---|---:|---:|
| A1 | 8.923 | 10.151 | 13.404 | 14.502 | 211 / 11.780 | 180 | 1181840 |
| B1 | 8.810 | 9.971 | 10.259 | 12.046 | 210 / 12.046 | 177 | 1181432 |
| B2 | 8.856 | 9.977 | 10.201 | 12.606 | 211 / 12.606 | 178 | 1175476 |
| A2 | 8.846 | 9.890 | 10.208 | 12.664 | 211 / 12.664 | 178 | 1197584 |

Both fixed 450-frame visual runs matched the historical 450 telemetry
rows, 29 events and seven screenshots. The B trace showed one native
start after vehicle selection, 427 ticks, then destruction. A had no
native fixed instance. The standard route stopped short of the gate.

An extended fixed replay held throttle through 660 and reset at 720.
The first attempt interleaved trace output with telemetry and failed
comparison. Repeating both runs with separated streams matched all 780
rows, 34 script events and screenshots at 540, 700 and 765. The gate
latched, the first instance retired after 698 ticks, and a fresh zeroed
instance ran for 59. The tracked vehicle did not reach the finish in
this replay. A separate depth-five profile reported 62 truncated records
and is excluded from timings.

The actual delivery source compiled with --fixed-only linked against
the C++ standard runtime without the engine or QuickJS. A synthetic
six-tick sequence verified the start threshold, gate, finish speed
threshold, completion and frozen timer. The standalone compiler fixture
also verified independent instances, numeric rollback and rejection of
unsupported syntax. Engine tests covered observer mutation isolation,
live restore to JS and stale source fallback. All 98 script checks and
20 registry checks passed, as did the numeric differential suite.
Installed SDK Impact.sh matched all 450 rows and 29 events via fallback.
The original drive, impact and rescue suites passed.

Local evidence under build/carnage23/instance includes hashes, profiles,
metrics.py, repeat and repeatref logs, proof.cpp, proof.log and ldd.log.
Automated Linux checks only. Other platforms, networked play and human
validation remain open. Removing QuickJS next requires native slot
discovery and construction before the current Namespace and JS constructor
calls. This component still shares a slot with interpreted gameplay.

## Native and QuickJS desktop exports, 15 December 2026

The clean Linux x86-64 Release build at
`4a190ffa425bc8ca5e5913a156430dd54c81c213` used GCC 15.2.0. Both players
exported the unchanged private Impact project at
`716a31bd7c86f5223ac9b63593dc5a19e6fb3abd`. The strict player passed the
standalone link audit. The mixed export ran with native fixed overrides
disabled. Both used copies of the game's Vulkan launcher and its crumple
clock setting. The [checkpoint procedure](judasjs/compiled-projects.md#carnage-checkpoint-and-save-exchange)
also checks the full drive with captures.

| Input or executable | SHA-256 |
| --- | --- |
| Native player | `734b6c734b94b2b56c233e2e4995794dc250a0cc4ec2e44edc483be4cf721ded` |
| Mixed player | `29600e1e287225a34820380e44fab46b40b02a033b8d6e25b4bf99d0ff7867f2` |
| PlayVulkan.sh | `327278eca606e0eacacf981750cdc2074873b52cafd70f561c31fee9b405a0cb` |
| [Drive](../tests/CarnageDrive.txt) | `bbf488f89c24ef8435ebb9106339d9d047096e9a7f9a2704eafbd550b9d2c84d` |
| Lean input, no screenshots | `f75340e181702b113d64833b301a951e050ce01967372f985256ee56db7d14c9` |
| Short trace input | `cfaf940ce7b4e3c1fffcf99a90ede62f84081281ad6d3d46aaaafd35537b8d12` |

Ryzen 5 5600, GTX 970 4 GiB, NVIDIA 580.196.07, Vulkan 1.4.312 on
Wayland. Both drawables used `PRESENT_ALL`, interval zero, no frame cap
and three shadow cascades. Each measured frame advanced one 1/60 s step
with no discarded or clipped time. Visible counts ranged from 1,850 to
1,961 with 264–275 draws, 4,171,976–4,475,146 triangles and 0–485 particles.
The repository storage monitor ran during capture. Its polling overhead
is included in the intervals.
The replay checked the moving vehicle and first collapse at frame 210
(tick 199), with 15 releases and a change from seven to 26 dynamic bodies.
The authored scripts, harness samples, messages and workload counters
agreed between players. The separate capture runs matched all seven images.

Four pairs per size alternated launch order. The table pools frames
120–449 (1,320 per row) and uses nearest-rank percentiles of the wall
interval between present returns in ms. Screen scanout was not measured.
Garage selection and setup are separate. Frame 23 took 2.98–3.11 s.

| Drawable and runtime | p50 | p95 | p99 | Max | Over 8.33 ms | Over 16.67 ms | Peak RSS KiB |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| 1920×1080 native | 10.970 | 11.848 | 12.394 | 13.702 | 1,315 | 0 | 1,222,100 |
| 1920×1080 QuickJS | 10.981 | 11.896 | 12.398 | 14.699 | 1,317 | 0 | 1,200,972 |
| 1280×720 native | 8.929 | 9.314 | 9.685 | 14.755 | 1,212 | 0 | 1,205,412 |
| 1280×720 QuickJS | 8.928 | 9.269 | 9.450 | 13.983 | 1,196 | 0 | 1,200,796 |

The following medians are in ms. Whole frames come from the lean runs.
Script timings come from three separate depth-four trace pairs per size,
with no dropped records. The short trace ends after frame 235 with the
throttle held through that frame. It covers approach (120–209), release
(210) and the next five frames (211–215). Script cost includes engine calls
in the five non-overlapping main-thread scopes for UI update, update,
fixed update, contact events and presentation.

| Drawable and runtime | Release frame | Next five frames | Approach scripts | Release scripts | Next five scripts |
| --- | ---: | ---: | ---: | ---: | ---: |
| 1080p native | 13.239 | 10.785 | 0.402 | 2.243 | 0.400 |
| 1080p QuickJS | 12.773 | 10.868 | 0.622 | 3.005 | 0.631 |
| 720p native | 12.107 | 8.800 | 0.412 | 2.332 | 0.398 |
| 720p QuickJS | 12.933 | 8.663 | 0.611 | 2.648 | 0.561 |

The main camera GPU median during approach was 10.45/10.49 ms at 1080p
and 8.66/8.66 ms at 720p (native/QuickJS). GPU work overlaps submission
and simulation. The resource payload peaked at 614,958,738 bytes.
Native reduced the measured script cost. Whole-frame medians changed
direction between pairs. Neither runtime sustained 120 FPS. Earlier
`86c4da64` trials also saw one 720p release over 16.67 ms per player in
ten attempts each, at 19.197 ms native and 17.856 ms QuickJS. Keep these
outliers separate from the newer run. No general 60 FPS guarantee follows.

### Checkpoint continuation controls

The original project's four restarts all failed in the first UI callback.
The following controls used a separate copy with a load-aware workshop
controller. All four combinations of native and QuickJS then reached
the collapse, with identical results between restarts. Against continuous
play the vehicle position differed by 0.060 mm at release and 1.930 m at
frame 449. The difference first appeared one step after the checkpoint.

The [save contract](PERSISTENCE.md) rebuilds numerical caches. A disposable
native observer recorded the support and friction impulses for 32 cached
contacts at frame 165. Eight belonged to the moving vehicle. Removing
those eight from a continuous run reproduced the reloaded vehicle through
offset 179 and left a 0.031 m final difference. Restoring the authored
order of the seven dynamic bodies alone did not close that gap.

For the reverse check, a diagnostic player used the recorded values for
this checkpoint, resolving stable entity IDs on reload. It left the slot
bytes unchanged. The comparisons below use the uninterrupted drive as
reference. The complete authored order includes all 948 scene objects.

| Reconstruction | Contact history supplied | Matching samples / 285 | Matching images / 6 | Final error (m) |
| --- | --- | ---: | ---: | ---: |
| Saved order | None | 1 | 0 | 1.930 |
| Saved order | All 32 | 48 | 2 | 1.010 |
| Authored order | Vehicle eight | 285 | 6 | 0 |
| Authored order | All 32 | 285 | 6 | 0 |
| Authored order | All 32 without friction impulses | 1 | 0 | 2.015 |

Both exact runs also matched the timed post-checkpoint script messages.
The observer used separate diagnostic data unavailable to ordinary saves.
This isolates two causes on one route. No runtime cache, object ordering
or save schema changed. These automated measurements cover Linux Vulkan
only and carry no human acceptance.

### Independent checkpoints with live history

A follow-up used clean `3e9a56af` exports of the same load-aware project
as controls. Each player saved twice in separate processes. The first
checkpoint leaves 45 frames to the collapse, the second leaves 20.
Both held the same throttle and used the same presentation policy.
The script change alone allowed continued play, with shared trajectory
differences in all four own-save and exchanged-save runs at both cuts.

For a separate experiment, two disposable executables captured body
order and numerical history from the live world during each save. No
recorded values or scene-specific IDs were supplied to these players.
They ordered 624 physical entities by the runtime's body enumeration,
leaving unrelated entries in place. The temporary format added 32
warm-start records with stable entity and part references, anchor,
normal, normal and tangent impulses, separation, body context and the
producer interval. Each player verified the restored bodies and resolved
their new handles. The contact extension added 14,160 bytes per slot.

| Frame | Ordinary final error | Ordinary matching samples | Experimental matching samples | Experimental matching images |
| --- | ---: | ---: | ---: | ---: |
| 165 | 1.930 m | 1/285 | 285/285 | 6/6 |
| 190 | 1.979 m | 1/260 | 260/260 | 6/6 |

Each row held for all four load directions. The experimental players
also matched the uninterrupted callback messages, first release and
subsequent body counts. Both idle controls kept seven bodies and produced
no releases. At frame 209 the powered vehicle was 4.282 m and 0.953 m
farther ahead respectively. The two ordinary players agreed with each
other at both cuts, including zero matching continuation images versus
uninterrupted play.

This is a diagnostic result for a moving, pre-collapse checkpoint.
The extension exists only in private test executables. Shipping it would
require a versioned participant, compatibility with existing saves and
coverage of changed topology, transient bodies and unsupported contacts.
The original workshop still needs its own load-aware lifecycle.

### Versioned contact history and post-collapse restarts

Carnage `d8c552a` saves workshop state on demand. First, the game change
alone ran on clean Judas `c0929273`. New native and QuickJS exports then
used `9aab77c0` with the contact-history change (local build fingerprint
`b151d36930222dbe8fc2d63f97d8ffa6863b9e31447d1f5e19e2fb3f3a8326c4`).
The regular [checkpoint run](judasjs/compiled-projects.md#carnage-checkpoint-and-save-exchange)
used the private Vulkan launcher at 1920×1080. Each checkpoint used two
fresh writers, four fresh readers and two separate coasting controls.
The active readers tested each runtime's own save and both exchanges.

| Frame | Bodies | Game fix alone, final error | With history, identical samples per reader | Matching images per reader | Powered lead over coasting |
| ---: | ---: | ---: | ---: | ---: | ---: |
| 165 | 7 | 1.930 m | 285/285 | 6/6 | 4.282 m |
| 190 | 7 | 1.979 m | 260/260 | 6/6 | 0.953 m |
| 235 | 26 | 1.971 m | 215/215 | 2/3 | 3.543 m |
| 337 | 26 | unmeasured | 113/113 | 2/2 | 1.836 m |

The uninterrupted players agreed on all 450 telemetry samples, 29 messages,
seven original views and the 15 releases at frame 210. Save payloads matched
between runtimes at each cut. All 16 resumed runs with new saves matched
the uninterrupted camera, reported positions and velocities, timed messages
and body counts. No release repeated after loading the debris. The powered
lead is measured along the drive axis at frame 209 for the first two cuts
and 40 ticks after the later cuts.

**The strict frame 235 visual comparison fails.** At frame 259 the
uninterrupted player reported 375 particles while the loaded player reported
zero. This agrees with the [transient particle policy](PERSISTENCE.md).
The next two images matched. The last particles cleared at frame 336.
At 337 the active pool and released parts were still present and five
debris bodies exceeded 0.03 m/s. This later checkpoint passes the full gate.

The extension cost 4,378 bytes per approach save and 11,918 bytes at
frame 235. The new players also loaded the six unmodified version 1 contact
records written with the same game content on `c0929273`. Their samples,
events and images matched the original cold restarts, including their
previous divergence from uninterrupted motion. These checks do not
migrate older workshop scripts or certify other scenes and platforms.

Four alternating native/QuickJS pairs ran the same complete drive without
captures. The test used a Ryzen 5 5600, GTX 970, driver 580.196.07, Linux
Vulkan, 1920×1080 drawable, interval 0, three shadow cascades, the storage
monitor and a fixed 60 Hz simulation. There was no clipping, frame cap or
discarded simulation time. The runs matched work counts and gameplay.
Frame 210 presented 1,866 visible objects, 272 draws, 4,203,794 triangles
and 485 particles. These are whole-frame presentation intervals in ms for
frames 120–449, pooled across 1,320 samples per player.

| Player | p50 | p95 | p99 | Maximum | Above 16.67 ms | Above 8.33 ms | Peak RSS (KiB) |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| Native | 10.945 | 11.835 | 12.244 | 13.465 | 0 | 1,319 | 1,196,108 |
| QuickJS | 10.937 | 11.785 | 12.300 | 13.352 | 0 | 1,317 | 1,195,408 |

Release frames measured 11.895, 11.737, 11.860 and 11.813 ms native,
12.898, 12.545, 12.242 and 13.352 ms QuickJS. The slowest native sequence
at 421–423 measured 10.683, 13.465 and 7.947 ms. The slowest QuickJS
sequence at 209–211 measured 10.911, 13.352 and 7.962 ms. The separate
garage scene load at frame 23 took 2,990–3,056 ms. Save waits, screenshots
and editor overhead are outside these timings. This drive met the measured
60 FPS budget and missed 120 FPS. The small aggregate differences do not
establish a general performance lead.

SHA-256 inputs for the local build above

| Item | Digest |
| --- | --- |
| Native player | `66b9b6035584fb2f81ec4af368e72b7bf7a430b3bebee8959d6e5e55054eb3ae` |
| QuickJS player | `4b0a6c1b2a2b9ab27539c39ebdcfd122a9de8d9dc28b87e42b45b98fe2ca5a86` |
| Project | `490294615c2415856472c9927ebf6b7c78e27ac57966ed220bc06c820aa758ce` |
| Workshop | `f6bd4fc9df17d937f91af6b5dc6f0720d3b9acb38eda8e30b4c9b8bddecbace0` |
| Launcher | `327278eca606e0eacacf981750cdc2074873b52cafd70f561c31fee9b405a0cb` |
| Timed route | `f75340e181702b113d64833b301a951e050ce01967372f985256ee56db7d14c9` |

### Clean desktop and installed SDK repeat

Clean Experimental `cfea88fe` repeated the four checkpoints above with
Carnage `d8c552a0`. Both migration players and the separate
[Linux test SDK](judasjs/compiled-projects.md#full-linux-test-sdk) used source
fingerprint `5f22f21c1f320e4febc556fa055d5ebda104c08122746b23976e84256076d33b`.
The project, workshop, launcher, timed inputs, hardware, rendering and
measurement window were unchanged.

All 16 fresh processes matched their uninterrupted simulation and messages.
The eight coasting controls still separated from powered motion. Each pair of
writers produced identical save payloads. The full image check passed at
165, 190 and 337. All four readers at 235 still lost the live dust at 259.
All six legacy restarts retained their original cold-contact behaviour.

The read-only SDK exported the same project independently. Its relocated
player ran with the checkout, SDK and authoring tools hidden. It matched
450 samples, 15 releases and eight captures. At 337, it continued from its
own checkpoint and from each earlier clean desktop writer. All three
loads matched 113 further samples and both remaining captures.

Four more alternating pairs measured these intervals in ms. Each row
contains 1,320 frames. The separate SDK row used four empty cache profiles.

| Player | p50 | p95 | p99 | Max | Over 16.67 | Over 8.33 | Peak RSS KiB |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| Native | 10.959 | 11.852 | 12.373 | 22.895 | 1 | 1,317 | 1,247,012 |
| QuickJS | 10.951 | 11.811 | 12.327 | 14.869 | 0 | 1,318 | 1,217,704 |
| SDK native, empty caches | 10.947 | 11.834 | 12.279 | 22.943 | 4 | 1,311 | 1,244,348 |

Garage loading at frame 23 took 2,992–3,091 ms outside the gameplay window.
The first native release at frame 210 spanned 10.642, 22.895 and 5.305 ms
across three frames. Later native releases took 12.591, 13.653 and 12.162 ms.
The near-equal p99 values give no evidence of a scripting speed advantage.
The 120 FPS target remains open.

The independent SDK launches missed 16.67 ms only at the first burst.
Two more runs per cache condition, in mirrored order, isolated the effect.
Frame 210 took 21.85/21.73 ms with empty caches, 19.39/19.96 ms with shader
files alone, 15.01/15.25 ms with the Vulkan pipeline cache alone and
13.80/13.13 ms with both. These runs used the same executable and work counts.

| Player | SHA-256 |
| --- | --- |
| Native | `ee1d5eccd8f6e2591b177f8452cf33c8e8f03c9664213663af495601950252e3` |
| QuickJS | `27489e3b0878971fb7c8bc000f54ad2d099005491cf5ca67dd381663d08c80f4` |
| SDK native | `5d698216430b52de04f77ef279e65613c2a9efa4a3fb220f25f3a29931184cd7` |

### Vulkan billboard preparation

The first collapse is also the first burst from the yard's empty CPU
emitters. The Vulkan submission test reproduced pipeline creation on that
first draw for both standard and linear targets. The renderer now prepares
the program and pipeline on the first empty presentation of an enabled,
unmasked emitter. No synthetic particle, upload or draw enters the frame.
The normal draw can still compile on demand. Effects that first appear
already populated can still pay the cost on that first draw.

An exported native candidate on `cfea88fe`, fingerprint
`ed110aec2ebec798521fced2eb948f96d122eb91e2ecf673231d7cfb58679883`,
player SHA-256 `88dfcb5321784e3d08a5bf18dc09aeaec3e33bf8f2053f93e2dbab3f04aeaee3`,
ran the same private launcher and route. The validation-layer run matched
every sample, release and capture and reported zero validation messages.
Separate lean runs with four empty cache profiles matched the baseline
work counts, with no clipped or discarded time. Frame 210 took 11.687,
12.714, 11.880 and 12.225 ms. Garage loading took 3,025–3,099 ms.

| 1,320 gameplay frames | p50 ms | p95 ms | p99 ms | Max ms | Over 16.67 | Over 8.33 | Peak RSS KiB |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| Native, empty caches | 10.904 | 11.782 | 12.177 | 18.475 | 1 | 1,316 | 1,264,212 |

The fourth run missed budget later at frame 422. The surrounding five
intervals were 11.366, 10.575, 18.475, 6.219 and 7.665 ms. The first burst
cleared 16.67 ms in every run. This measurement covers the migration
toolchain's compiled player, separate from the installed SDK above.

### Matched native SDK comparison

Six alternating pairs repeated the timed drive with the two clean, read-only
Linux test SDKs. Both used GNU 15.2 Release and the settings and inputs
[recorded above](#clean-desktop-and-installed-sdk-repeat). Each launch had
an empty application cache. The OS file cache was left alone. Only `judas`
and `BUILD_PROVENANCE.json` differed among the 234 exported files.

The control was the SDK player from `cfea88fe`. The candidate was
`3ef4a704`, source fingerprint
`dd7a8ecdaf275911d885c30176c74065fc9d5e0f1aa6d3c3f0e4f2c01765cc60`,
player SHA-256 `5938a83fbea17faf48d61256435f44cfd1349e9247c4ebc7f243965e98806855`.
All twelve runs agreed on 450 telemetry samples, 29 messages, the fifteen
releases and every frame's step and render counts. There was no backlog
discard. The following intervals are in ms across 1,980 gameplay frames per
build. The release column gives the median of six frame 210 intervals.

| Build | Release | p50 | p95 | p99 | Max | Over 16.67 | Over 8.33 | Peak RSS KiB |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| `cfea88fe` | 22.895 | 10.930 | 11.832 | 12.459 | 24.582 | 6 | 1,965 | 1,255,204 |
| `3ef4a704` | 11.857 | 10.925 | 11.809 | 12.292 | 14.581 | 0 | 1,975 | 1,260,576 |

All six control misses were the first burst. The worst crossed three frames
at 10.827, 24.582 and 5.417 ms. The candidate burst ranged from 11.750 to
13.124 ms. Its slowest frame was 422. Garage load medians were 3.023 and
3.043 seconds, with overlapping ranges. The improvement is specific to the
first burst. Typical frame time barely moved.

The relocated candidate also matched all eight captures. It read its own
frame 337 save and both clean `139db805` saves in fresh processes, matching
all 113 subsequent samples and the two remaining images in each case.
