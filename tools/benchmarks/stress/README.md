# Measure a repeatable workload

Pick one case and confirm the scene and renderer before running a sweep. Record equal tick counts for fixed work and a common duration for real time. Report cap hits and discarded time alongside frame tails. Keep the original free-neck workload distinct from the limited-hinge experiment.

## Start with a small sample

Use an existing Release build with a matching native script host. Follow
[whole-engine performance](../../../docs/WHOLE_ENGINE_PERFORMANCE.md) to prepare
a **frozen** workload directory including the combined courtyard. The optional
Freight exterior comes from `tools/benchmarks/prepare_distant_groups.py --out NEW_DIR`.
Re-use those inputs across candidate pairs. Never regenerate a baseline over
modified files. Use fresh output directories under the storage guard.

```sh
python3 tools/workspace_storage.py run -- cmake --build build/native --target judas_whole_engine_benchmark -j 3
suite=tools/benchmarks/stress
root=.cache/desktop-stress
frozen=.cache/current-performance/inputs
python3 tools/workspace_storage.py run -- python3 -B "$suite/prepare.py" "$root/inputs" "$frozen"
python3 tools/workspace_storage.py run -- python3 -B "$suite/run.py" "$root/inputs" "$root/pilot" light lucifer hall-typical shell-both active-128 mill-detailed all-typical --api vulkan --height 720
python3 -B "$suite/report.py" "$root/pilot" --output "$root/pilot.json"
```

The desktop runner needs Pillow, xprop, xwininfo and libX11. It uses isolated
XDG paths, the dummy audio device, one uncapped foreground window, four local
shadow slots and scale 1. It requests fullscreen for 1080p on the existing
1920×1080 desktop. Leave the display mode unchanged. A different actual window
or drawable, a software renderer, lost focus or clipped replay invalidates the
sample. Inspect the log, activity, pictures and per-frame counts. Check the
renderer name against the intended device. A warmup failure is a failed run.

## Full sweep

Pass `--freight PATH` to **prepare.py** when first generating the inputs to
include the dense exterior. Set `frozen` to your existing verified directory
if it differs from the preparation guide. The
quoted asterisk expands the manifest in the runner. Keep the same generated
inputs directory for every pass. To split a sweep, give different lists of
case names and different output directories, then pass them all to report.
Each cell has a raw wall run and a separate profiled run.

```sh
python3 tools/workspace_storage.py run -- python3 -B "$suite/run.py" "$root/inputs" "$root/fixed" '*'
python3 -B "$suite/report.py" "$root/fixed" --matrix "$root/inputs" --output "$root/fixed.json"
python3 tools/workspace_storage.py run -- python3 -B "$suite/run.py" "$root/inputs" "$root/elapsed" active-128 shell-both all-heavy --realtime --mode wall
python3 -B "$suite/report.py" "$root/elapsed" --output "$root/elapsed.json"
python3 -B "$suite/test_stress.py"
```

The default sweep measures one simulation step per presentation. For the
separate overload check, append `active-512` to the elapsed-time case list.
On a busy CPU the catch-up loop can hit its eight-step limit every frame.
Read `steps`, `capped`, `clipped` and `discarded` in the elapsed report
before interpreting a presentation rate as a real-time simulation rate.
Avoid the 1,024-piece sustained load on the elapsed clock until the
512-piece case can keep up. The stock arcade runs alongside these cases as
a sleep control.

Use `--binary` for another matching player. Record its revision, hash, compiler,
configuration, input manifest, graphics device and driver. The cases manifest
contains absolute paths and content hashes. It is local evidence. The projects
are disposable benchmark inputs, some with the original project's save identity.
Keep them in isolated profiles. Follow the [storage policy](../../../docs/WORKSPACE_STORAGE.md)
for test binary retirement. Retain compressed frame rows and receipts.
The runner normally keeps both PNGs for Vulkan 720p wall runs and image hashes
and statistics elsewhere. `--images` retains all PNGs.

## What each case measures

| Route | Actual work |
| --- | --- |
| light, combined | Frozen Developer Lab and terrain courtyard with 32 supported animated actors and 5,000 live GPU particles. |
| lucifer | Stock Night Watch patrol with moving casters and point/spot requests competing for four local slots. |
| freight | Optional moving street camera, followed by the beginning of the climb above the stacks. |
| hall-light, hall-typical, hall-heavy | Approach through the loading door, enter the stockroom and turn toward the shelves. One, three or five buildings with 177, 577 or 1,897 authored render objects. Counts include culled objects. |
| shell-none, shell-lights, shell-physics, shell-both | Same camera and 577 render objects. Add two point and two spot lights, 96 ordinary dynamic consignments in place of static ones, or both. Add `-rest` to each name to omit the drive edge. |
| arcade-128, arcade-512, arcade-1024 | Unmodified Mechanical Arcade rooms. M starts the finite-force drives after settling. The number denotes loose bodies, in addition to 128 mechanism parts and balls. Check awake counts. |
| active-128, active-512, active-1024 | Same rooms, with an additional staggered impulse to each loose body every 24 ticks. Normal contact, gravity and sleep rules still apply. This is an intentional stress load. |
| observers-16, observers-64, observers-128 | Moving kinematic observers query fresh overlaps on each tick among 16, 64 or 256 bodies. The large tier has 128 additional stationary targets. This measures script/query traffic. |
| mill-scheduled, mill-detailed | Existing Mill Survey. Twelve residents use native Utility AI. C requests all-detailed at the measurement boundary in the second case. F inspects the ledger in the tail. |
| all-typical, all-heavy | Frozen courtyard plus two or four furnished storefronts, 16 or 64 rolling parcels, four rows of walkers reacting to end rails, and four or twelve local shadow requests. Keep the original animation clip. GPU particle collision sees the stationary terrain and structures. Movers keep ordinary gameplay collision. |

The two additional controls `shell-direct` and `shell-direct-rest` keep the
four lamps and turn shadow casting off. They isolate the cost of receiving
shadows in a stationary view with a fully warm cache. No normal measurement
uses a reduced quality preset.

The shell comparison with movement uses a single M edge in every cell.
It moves one point and one spot where present and kicks six groups of cargo
in turn where present. The resting control leaves the physics enabled.
Compare observed sleep, contacts, poses, chart redraws and reuse before
attributing an effect. Compare the four same-view costs directly. Summing
separate costs would ignore contention and overlap.

## Reading the numbers

Each fixed replay warms for 120 presentations (`--warmup 119` uses the
existing strict greater-than boundary), times the next **180** and records
12 extra frames for asynchronous GPU queries. It supplies one 60 Hz simulation
step per presentation even if the machine misses a deadline. Input timing uses
simulation frames. A stalled interval stays in the results. Use `--realtime`
separately with a 3.2 s warmup to measure catch-up, step caps, clipped input and discarded
time. Timed tours and Mill ledgers require the fixed replay.

The printed columns are wall median, nearest-rank p95, p99, maximum in ms,
then counts above 16.67 and 8.33 ms. The JSON retains the worst interval's
neighbours, sampled high-water RSS and work counts. Loading, warmup and image
captures fall outside the timed window. The X11 monitor, guard checks, in-game
counters and benchmark bookkeeping have costs. One sweep ranks leads. Repeat
matched pairs before making a regression or improvement claim.

In the JSON, `mix` lists requested point/spot and selected point/spot counts in
that order. A point uses six charts and a spot one. The single-view calculation
subtracts sun cascades and rejects inconsistent chart counts. Draw and visibility
totals can span several passes. GPU timings join only by exact frame ID and
submission inside the recorded CPU span. A pending, missing or ambiguous query
is unknown, including on the slowest profiled frame. The full GPU timestamp
bracket opens before simulation and may include idle time. Inspect the main
camera and opaque brackets separately. CPU scopes nest, and submission or swap
can block on the GPU. Never add those timings or assign a profiled frame to an
unprofiled spike.

For fixed replay the wall and profiler runs must agree on the full observed
frame sequence in each cell. The full matrix also checks camera, chart,
visibility, gameplay evidence and physics across cells. Triangle counts must
agree between APIs at each size. Depth prepass footprint filtering depends
on resolution, and OpenGL may batch distant submissions differently.
Cumulative dropped/truncated CPU totals must stay constant. If the first
reading already includes losses from loading or warmup, the first CPU
interval is unverified and excluded from scope statistics. Its wall time
and any independently matched GPU tags remain in the record.

## Axial rigid bodies and 100 passive rigs

Use a fresh output path. The optional last argument is the **original** 1,024-piece
cooked-cylinder diagnostic project, never the ordinary mixed lab.

```sh
python3 tools/workspace_storage.py run -- python3 -B tools/benchmarks/stress/axial.py build/native .cache/axial-input --cooked /path/to/active-1024.judasproj
```

This uses the Recovery Lab generator, NumPy and the matching
`judas_model_import_cli`. The two rig projects share one asset directory.
`separated` has a ten-by-ten layout. `pile` drops four layers of 25. Each actor
uses the same 14 mapped bodies, including eight capsule limb segments and
13 parent constraints. One script sets the camera. Neither layout runs a motor
or recovery controller. Check for 1,400 active dynamic bodies and 1,300 joints
at entry. Inspect contact counts, joint rows and preparation time, safety holds
and the worst interval as well as frame percentiles.

Adding the cooked project creates `cylinders` (original), `cylinder` (native
radius and straight half-height 0.30 m) and `capsule` (both 0.15 m). All retain
the original visual meshes, IDs, mass, ordering and stimulus. The capsule
control preserves total height, with a narrower footprint. Physics outcomes
can differ. The original mixed-body case is a separate control.

Use these case names with the normal stress runner. Compare fixed replays at
the same ticks. Live comparisons need the same timed exposure and starting
tick. Report the interval crossing the deadline, actual ticks per elapsed
second, clipping, cap hits and discarded time. Frame-count-only live runs
do not measure a common duration.

The passive rig uses a hinge between Cranial and Pivot. Its stops are set at
±0.65 radians (37.24°) about local X. After contacts and again at an
impact, MK2 checks the remaining hinge travel before publishing motion.
It limits outward relative speed by impulse and accounts for split drift
separately. It never snaps the head back to a particular pose. The solver
uses finite time steps, so a stop is not an exact geometric bound. The
100-rig pile reached 37.38° on the hinge coordinate and 38.39° total
relative rotation including off-axis motion (previously 62.56° total).
This changes pile motion and can substantially increase simulation cost.
The hinge allows a nod. Independent tilt and turn would need a bounded
multi-axis joint. Free ball joints and Recovery Lab's rig definition are
unchanged.
For historical timings, regenerate in a separate fresh directory with
`--free-neck` to restore the original unrestricted ball joint. Compare like
with like because the extra angular constraints change how the pile lands.

To check both stops, floor impact, visible pose and a mid-fall restore, run
the focused test against the default generated rig after building
`judas_ragdoll_tests`.

```sh
python3 tools/workspace_storage.py run -- build/native/judas_ragdoll_tests --neck .cache/axial-input/rig
```
