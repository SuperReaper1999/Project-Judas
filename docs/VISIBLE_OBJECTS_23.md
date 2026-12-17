# Visible object preparation on desktop

**Judas reuses static poses and mesh lookups when preparing visible objects.**
On a GTX 970 the camera loop took 2.78–2.96 ms to visit 6,245
objects in the aerial trace. The same work previously took 7.61–7.81 ms.
Median frame times fell 41–51% in the Greatfield aerial view, 13–26%
on the street and 7–17% in a separate freight terminal.

The primary comparison is between `3a0da351` and `1f3bcda5`. Carnage
stayed close to its previous median. The first patch had a 7.2% higher
p99 in the 1080p combined application. The [streaming follow-up](#streaming-follow-up)
at `8ece0d00` improved Millbrook by 3.6–4.7% but left the market above
16.67 ms. The [combined workload with both changes](#both-changes-in-the-combined-workload)
had mixed results across repeats and no misses at 16.67 ms.
All three builds are from Experimental.

## What changed

Distant batching reduced the number of colour calls. The CPU still had to
find the definition, resolve the transform and look up the mesh for each
visible owner before it could form a batch. A short instrumented Greatfield
flight visited about 6,230 owners from the air. Looking up the mesh and
sampling the pose were among the most expensive steps. The extra per-object
clocks distort timings, so the frame results below use clean builds.

- Judas already computes an exact pose when it builds a static visibility
  bound. It now keeps that pose, layer and entity visibility with the bound.
  An entity visibility change updates the leaf. Each visit checks component
  visibility and region publication. Moving an object drops it from the
  index. A change to world origin or mesh bounds rebuilds the index.
- The camera and each light still select their own candidates. An object
  outside the camera can cast a visible shadow. Children, physical bodies,
  animated meshes, proxy shadow meshes and other unproven poses keep
  ordinary sampling. Small worlds, visual streaming and remote interpolation
  still bypass the index.
- A remembered renderer slot can locate a mesh entry. Judas checks its
  full asset ID and readiness before using the current handle and
  recording the hit. If the slot holds another mesh, Judas looks up the
  name normally. This handles missing, unloaded, replaced and recycled
  meshes. Empty texture IDs skip a lookup. The registry still owns the
  entries.
- Both builds already have [distant mesh grouping](DISTANT_GROUPS_23.md),
  the same depth policy, shadows, quality and simulation. This change leaves
  the geometry, culling tests and submission order intact. Games need no changes.

## How to read the results

These are Linux x86-64 Release builds on one Ryzen 5 5600 with 16 GB RAM
and a GeForce GTX 970 4 GB, NVIDIA 580.196.07. GL means OpenGL 4.6 and VK
means the Vulkan 1.4.312 bridge. Both use the modern graphics policy, default
quality, uncapped presentation with swap interval zero, dummy audio and
SDL X11 under Wayland. The drawable was 1280×720 or 1920×1080 as marked.
The workspace guard ran on both sides.

The [player harness](TEST_HARNESS.md) presents every frame in a hidden
window after blocking resource preparation. It records the same 1/60 s
simulation step per frame even if that frame exceeds its wall-time budget.
Each setting has three pairs of fresh processes with alternating order.
Screenshots and separate profiler runs are outside the timed cuts. The
figures include harness logging and one-second GPU sampling.

Times are **p50 / p95 / p99 / maximum in milliseconds**. Each percentile
is the median of the per-run percentiles. The maximum is the worst
individual frame. Counts pool all runs for each build. The live flight and
combined workload use the normal clock and are reported separately.

## Two independent exports

**Greatfield** is the local [3D district](WHOLE_ENGINE_PERFORMANCE.md#dense-3d-district-on-experimental).
Each replay ran at street level for frames 48–1047 and in the air for
1098–2097. All eight comparisons passed the repository p99 regression
gate with 1,000 samples per capture. The shorter routes below are
descriptive comparisons.

**Freight** has 1,047 different cargo meshes, repeated posts, mirrored
stacks and road markings. Its camera passes between stacks at street
level (48–204), climbs (216–323) and looks down from a crane (350–515).
Both projects used compiled JudasJS and the standalone exported launcher.
Within each project the two exports differed only in the player and
build provenance.

| View | Before | After | p50 Δ | Over 16.67 ms | Over 8.33 ms after |
| --- | ---: | ---: | ---: | ---: | ---: |
| Aerial GL 720 | 10.88 / 12.56 / 13.56 / 20.99 | 6.14 / 7.06 / 7.89 / 12.41 | -43.6% | 6 → 0 | 10 |
| Aerial GL 1080 | 11.56 / 13.12 / 14.58 / 20.98 | 6.83 / 8.05 / 8.89 / 10.42 | -40.9% | 2 → 0 | 113 |
| Aerial VK 720 | 9.01 / 10.35 / 11.86 / 23.19 | 4.40 / 4.81 / 5.48 / 10.68 | -51.2% | 1 → 0 | 6 |
| Aerial VK 1080 | 9.33 / 10.55 / 11.69 / 18.55 | 4.59 / 5.19 / 5.98 / 10.39 | -50.7% | 1 → 0 | 4 |
| Street GL 720 | 7.88 / 8.68 / 9.84 / 13.56 | 6.60 / 7.57 / 9.42 / 18.71 | -16.2% | 0 → 1 | 57 |
| Street GL 1080 | 8.33 / 9.91 / 11.61 / 17.28 | 7.22 / 8.07 / 8.67 / 10.62 | -13.4% | 3 → 0 | 82 |
| Street VK 720 | 4.69 / 5.40 / 6.43 / 12.04 | 3.57 / 3.98 / 4.46 / 5.27 | -24.0% | 0 → 0 | 0 |
| Street VK 1080 | 4.95 / 5.95 / 6.33 / 8.24 | 3.67 / 4.16 / 4.49 / 6.92 | -26.0% | 0 → 0 | 0 |
| Lane GL 720 | 8.98 / 9.71 / 10.39 / 11.55 | 8.34 / 8.68 / 8.86 / 13.87 | -7.1% | 0 → 0 | 210 |
| Lane GL 1080 | 10.03 / 10.41 / 10.87 / 12.39 | 9.29 / 9.80 / 10.66 / 11.39 | -7.3% | 0 → 0 | 429 |
| Lane VK 720 | 4.19 / 4.30 / 4.37 / 6.93 | 3.49 / 3.62 / 3.78 / 4.13 | -16.7% | 0 → 0 | 0 |
| Lane VK 1080 | 4.61 / 4.75 / 4.88 / 5.15 | 3.84 / 3.96 / 4.08 / 5.55 | -16.7% | 0 → 0 | 0 |
| Rise GL 720 | 9.33 / 9.68 / 9.70 / 9.82 | 8.56 / 8.94 / 8.97 / 9.76 | -8.3% | 0 → 0 | 242 |
| Rise GL 1080 | 10.76 / 11.07 / 11.41 / 13.60 | 10.04 / 10.41 / 10.70 / 12.05 | -6.7% | 0 → 0 | 324 |
| Rise VK 720 | 4.29 / 4.44 / 4.46 / 4.56 | 3.61 / 3.76 / 3.78 / 4.75 | -15.8% | 0 → 0 | 0 |
| Rise VK 1080 | 4.86 / 4.98 / 5.02 / 6.80 | 4.10 / 4.17 / 4.23 / 4.60 | -15.8% | 0 → 0 | 0 |
| Crane GL 720 | 8.29 / 8.50 / 8.67 / 9.60 | 7.56 / 7.79 / 7.98 / 8.07 | -8.8% | 0 → 0 | 0 |
| Crane GL 1080 | 10.51 / 12.20 / 13.23 / 18.32 | 9.68 / 10.24 / 10.51 / 11.82 | -7.9% | 1 → 0 | 482 |
| Crane VK 720 | 3.94 / 4.05 / 4.16 / 5.60 | 3.31 / 3.62 / 4.26 / 5.20 | -16.1% | 0 → 0 | 0 |
| Crane VK 1080 | 4.70 / 4.87 / 5.10 / 6.27 | 3.99 / 4.12 / 4.25 / 8.00 | -15.2% | 0 → 0 | 0 |

In Greatfield, the number of frames over 8.33 ms fell from 11,426 to
133 in the air and from 1,963 to 139 on the street. All 12,000 new
aerial frames met 16.67 ms. One new GL 720 street frame took 18.71 ms.
Across both views, 13 frames exceeded 16.67 ms before and one after.

Freight p50 fell 6.7–16.7% across the 12 combinations. On the crane
route, preparing the shadow caster list fell from 0.99–1.03 ms to
0.63–0.64 ms. The VK 720 crane p99 increased 0.10 ms. The other
eleven p99 values fell. All 5,172 new timed frames met 16.67 ms.

### Greatfield with the normal frame clock

One additional pair per setting used the visible application loop and
asynchronous preparation. The startup screen finished before simulation.
The benchmark waited for resources to settle and at least two seconds of
warm-up, then held G for a ten-second flight. The sample includes the
view change. No background frames, resource failures, capped simulation or
lost simulation time occurred. The camera advances with wall time, so
these runs check real pacing separately from the matched ticks above.

| View | Before | After | Frames | Over 16.67 ms | Fixed steps |
| --- | ---: | ---: | ---: | ---: | ---: |
| GL 720 | 11.83 / 13.55 / 14.58 / 16.88 | 6.35 / 7.26 / 8.01 / 12.35 | 832 → 1554 | 2 → 0 | 601 → 600 |
| GL 1080 | 13.01 / 14.01 / 17.54 / 23.80 | 7.35 / 8.47 / 9.77 / 13.78 | 762 → 1343 | 9 → 0 | 600 → 600 |
| VK 720 | 9.95 / 11.05 / 12.29 / 14.18 | 4.46 / 4.97 / 5.47 / 7.65 | 997 → 2221 | 0 → 0 | 600 → 600 |
| VK 1080 | 10.04 / 10.95 / 12.27 / 15.56 | 4.90 / 5.80 / 6.41 / 8.61 | 988 → 2006 | 0 → 0 | 600 → 600 |

Peak RSS here includes preparation. GPU memory covers the desktop too.

| View | Preparation in s | Peak RSS MiB | Device MiB |
| --- | ---: | ---: | ---: |
| GL 720 | 8.46 → 8.55 | 395 → 396 | 534 → 528 |
| GL 1080 | 8.51 → 8.41 | 401 → 405 | 522 → 540 |
| VK 720 | 8.32 → 8.36 | 453 → 453 | 549 → 546 |
| VK 1080 | 8.44 → 8.39 | 453 → 453 | 540 → 549 |

## Two existing games

Both games ran through their own unchanged launcher scripts with a
read-only project mirror, isolated settings and a disposable save.
All logged script messages matched over each full replay. Neither
route submitted grouped commands.

- **Carnage** selects the tank at frame 22 with simplified shadows. The
  drive spans 100–419 and includes approach (100–209) and first collapse
  (210–259). Deck release and dock impact each occurred once. All 3,840
  drive frames per build met 16.67 ms. The change in median frame time
  was under 0.4% in each setting.
- **Millbrook** loads the market checkpoint at frame 40, turns the camera
  at 131 and walks forward and back through 490. The 512 MiB streaming
  policy keeps it on the ordinary traversal. Every timed frame exceeded
  16.67 ms on both builds.

<details>
<summary>Player timings including the separate approach and collapse cuts</summary>

| View | Before | After | p50 Δ | Over 16.67 ms | Over 8.33 ms after |
| --- | ---: | ---: | ---: | ---: | ---: |
| Drive GL 720 | 8.86 / 9.13 / 9.27 / 10.43 | 8.89 / 9.17 / 9.33 / 10.10 | +0.3% | 0 → 0 | 866 |
| Drive GL 1080 | 10.56 / 11.22 / 11.68 / 11.93 | 10.59 / 11.21 / 11.58 / 11.92 | +0.3% | 0 → 0 | 960 |
| Drive VK 720 | 8.22 / 8.50 / 8.63 / 9.14 | 8.22 / 8.53 / 8.59 / 8.70 | -0.1% | 0 → 0 | 268 |
| Drive VK 1080 | 9.82 / 10.19 / 10.39 / 11.16 | 9.81 / 10.31 / 10.61 / 11.04 | -0.1% | 0 → 0 | 960 |
| Collapse GL 720 | 8.86 / 9.22 / 9.47 / 10.43 | 8.99 / 9.32 / 10.05 / 10.10 | +1.4% | 0 → 0 | 133 |
| Collapse GL 1080 | 10.72 / 11.47 / 11.68 / 11.75 | 10.73 / 11.32 / 11.80 / 11.92 | +0.1% | 0 → 0 | 150 |
| Collapse VK 720 | 8.24 / 8.56 / 8.68 / 9.14 | 8.28 / 8.53 / 8.59 / 8.62 | +0.5% | 0 → 0 | 57 |
| Collapse VK 1080 | 9.90 / 10.40 / 10.52 / 11.00 | 9.94 / 10.45 / 10.74 / 10.97 | +0.4% | 0 → 0 | 150 |
| Approach GL 720 | 8.91 / 9.15 / 9.21 / 9.76 | 8.91 / 9.15 / 9.18 / 9.36 | +0.0% | 0 → 0 | 302 |
| Approach GL 1080 | 10.57 / 11.15 / 11.77 / 11.93 | 10.55 / 11.16 / 11.59 / 11.79 | -0.1% | 0 → 0 | 330 |
| Approach VK 720 | 8.19 / 8.45 / 8.48 / 8.50 | 8.19 / 8.45 / 8.49 / 8.58 | -0.0% | 0 → 0 | 79 |
| Approach VK 1080 | 9.78 / 10.12 / 10.26 / 10.65 | 9.82 / 10.18 / 10.28 / 10.48 | +0.4% | 0 → 0 | 330 |
| Market GL 720 | 24.92 / 28.56 / 31.23 / 45.62 | 25.56 / 29.23 / 31.58 / 46.11 | +2.6% | 1,080 → 1,080 | 1,080 |
| Market GL 1080 | 25.23 / 29.36 / 33.51 / 49.89 | 25.51 / 29.72 / 33.71 / 50.14 | +1.1% | 1,080 → 1,080 | 1,080 |
| Market VK 720 | 22.72 / 25.41 / 29.38 / 53.43 | 22.60 / 25.34 / 27.89 / 51.94 | -0.5% | 1,080 → 1,080 | 1,080 |
| Market VK 1080 | 23.11 / 26.20 / 30.83 / 66.89 | 23.05 / 26.55 / 35.34 / 58.72 | -0.2% | 1,080 → 1,080 | 1,080 |

</details>

On the market walk, the first three VK 1080 runs had a 14.6% higher median p99. We added
six pairs with alternating order. The extra pairs were nearly even
at the median p99. The pooled tail remains worse. The full set has
3,240 intervals on each side.

| VK 1080 | Median p50 | Median p95 | Median p99 | Pooled p99 | Maximum |
| --- | ---: | ---: | ---: | ---: | ---: |
| Original three | 23.11 → 23.05 | 26.20 → 26.55 | 30.83 → 35.34 | 35.22 → 35.34 | 66.89 → 58.72 |
| Extra six | 23.35 → 23.41 | 26.65 → 26.50 | 30.47 → 30.45 | 30.49 → 33.71 | 62.44 → 60.87 |
| All nine | 23.17 → 23.32 | 26.55 → 26.55 | 30.49 → 31.39 | 30.83 → 34.97 | 66.89 → 60.87 |

There were 31 → 36 frames longer than 33.33 ms. The turn on frame
131 and two more frames (197 and 444) account for 27 on each side.
The extra slow frames were not tied to the same ticks. With the p99
boundary at the 33rd slowest frame, a few intervals can move it by
several milliseconds. This first change alone did not speed up the market walk.

Frame 197 was slow across both players and both graphics backends.
In the separate VK 1080 traces, the CPU scope for transparent geometry
took 12.83 → 13.12 ms on that frame versus a typical 0.16 ms on both.
It includes sprites, material blends, particles and water. The GPU
scope took 1.83 → 2.27 ms on the same frame. The camera loop stayed
near 2.4 ms and simulation near 9.2 ms. The scope locates the spike
without identifying a specific effect or driver wait.

### Streaming follow-up

Millbrook streams visible meshes with a 512 MiB budget. It bypasses the
static index, so the first patch did little here. During each presentation
the streaming pass resolved poses to work out which assets to request.
Shadow and camera preparation then resolved the same poses again.

In `8ece0d00` the streaming pass fills the existing presentation sample
for ordinary static meshes. All three passes can read that sample until
the frame ends. Each view still checks its own visibility. Moving or hiding
the mesh takes effect at the next presentation. Animated, deformable,
terrain and dynamic owners retain their existing paths.

**Clean players, `1f3bcda5` → `8ece0d00`.** Three fresh pairs per
setting used the same launcher, save and 360-frame market walk as above.
CPU world is median world submission time from a separate 90-frame trace
at frames 135–224. RSS is peak process memory. GPU memory is sampled
for the process once a second.

| Market | Before | After | p50 Δ | CPU world | RSS MiB | GPU MiB |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| GL 720 | 25.03 / 28.38 / 30.58 / 45.68 | 24.10 / 27.99 / 29.97 / 44.68 | -3.7% | 14.13 → 13.14 | 759.3 → 766.3 | 555.0 → 574.0 |
| GL 1080 | 25.17 / 29.20 / 33.34 / 47.92 | 24.25 / 27.98 / 32.58 / 49.15 | -3.6% | 14.01 → 13.19 | 766.3 → 773.8 | 635.0 → 635.0 |
| VK 720 | 22.81 / 26.01 / 29.29 / 54.67 | 21.84 / 24.74 / 28.62 / 52.15 | -4.2% | 11.90 → 10.69 | 930.5 → 925.1 | 457.0 → 457.0 |
| VK 1080 | 23.08 / 26.30 / 28.79 / 59.63 | 22.00 / 25.38 / 29.27 / 59.75 | -4.7% | 11.78 → 11.29 | 924.9 → 928.0 | 569.0 → 569.0 |

| Market | First frame s | Over 16.67 ms | Under 30 FPS | Pooled p99 | Slowest frame and neighbours after |
| --- | ---: | ---: | ---: | ---: | ---: |
| GL 720 | 4.32 → 4.32 | 1,080 → 1,080 | 3 → 3 | 30.70 → 30.18 | 131 • 44.68 / 28.60 / 28.11 |
| GL 1080 | 4.27 → 4.41 | 1,080 → 1,080 | 11 → 6 | 33.34 → 32.58 | 131 • 49.15 / 33.00 / 32.20 |
| VK 720 | 4.06 → 4.06 | 1,080 → 1,080 | 8 → 7 | 30.98 → 28.62 | 131 • 52.15 / 26.07 / 26.65 |
| VK 1080 | 4.11 → 4.06 | 1,080 → 1,080 | 9 → 9 | 29.12 → 29.31 | 131 • 59.75 / 24.31 / 23.18 |

Each of the 12 clean pairs had a lower median. World submission in
the independent profiles fell by 0.49–1.21 ms. Every measured walk
frame still exceeded 16.67 ms. At VK 1080 the median p99 rose 0.48 ms.
Both builds had nine frames above 1/30 s there, at frames 131, 197 and
444 in all three runs. Reusing the pose did not remove those stalls.

The 24 follow-up pairs included four Carnage drives with image capture.
Across all 10,792 frames, presentation counters matched the control and
the earlier player for the same route, renderer and size. All 28 image
pairs (41,932,800 pixels) were byte-identical. Script logs still showed
the checkpoint restore and population activity in Millbrook, and one
deck release and dock impact per Carnage drive. These extra drives check
behaviour. Their image captures exclude them from the timing comparison.

<details>
<summary>Why reuse a pose in a streaming world?</summary>

One instrumented player alternated between repeating and sharing the
pose. Each setting used three runs per mode. A counter and rolling hash
of the ordered asset IDs matched on every measured frame, including
empty texture requests. There were 1,056–1,150 calls per frame.
All 12 separately captured images matched the primary player. The code
that collected these signatures is absent from the clean builds.

Demand covers the presentation sample allocation and streaming checks.
Remaining CPU covers the rest of submission up to the final counters.
These are independent medians in ms. The VK 1080 pilot improved p50
but had a slower p99.

| Trial | Demand | Remaining CPU | Total CPU | Frame p50 | Frame p99 |
| --- | ---: | ---: | ---: | ---: | ---: |
| GL 720 | 1.46 → 1.33 | 11.72 → 11.18 | 13.19 → 12.52 | 24.63 → 24.10 | 31.10 → 30.63 |
| VK 720 | 1.45 → 1.34 | 9.47 → 8.88 | 10.95 → 10.20 | 22.57 → 22.02 | 28.15 → 27.63 |
| GL 1080 | 1.45 → 1.33 | 11.99 → 11.28 | 13.44 → 12.62 | 25.02 → 24.20 | 33.02 → 31.87 |
| VK 1080 | 1.47 → 1.33 | 9.72 → 8.89 | 11.18 → 10.22 | 23.00 → 21.86 | 29.22 → 30.97 |

</details>

## Where the time went

The diagnostic build used individual CPU clocks to find expensive steps.
On the short aerial cut, mesh lookup took about 2.1 ms, pose sampling
1.4 ms and definition lookup 1.2 ms. Each timed stage included about
0.15 ms of clock overhead at that visit count. A separate name hash table
was faster than a tree search but slower than checking a slot hint in
all seven pilot sections. For example, GL 1080 aerial p50 fell from
8.83 ms with the hash table to 7.76 ms with the hint. These exploratory
runs selected the implementation. The primary comparison uses the clean
players identified below.

Each **separate trace** covers 90 consecutive frames. Greatfield used a
shorter route (334–423), Freight the crane (415–504), Carnage a drive
segment (147–236) and Millbrook the market (135–224). Counts and times
below are medians. CPU loop is exclusive time in the camera's world
culling and opaque submission scope. It includes traversal and other
work outside child scopes. CPU submit is inclusive. CPU casters measures
the light's caster snapshot. GPU depth is part of GPU opaque. CPU and
GPU overlap.

| Route | Visits | CPU loop | CPU casters | CPU submit | CPU fixed | GPU opaque | GPU depth | GPU shadows |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| Aerial GL 720 | 6,245 | 7.77 → 2.78 | 0.01 → 0.00 | 11.54 → 6.41 | 0.32 → 0.34 | 2.58 → 2.52 | 0.25 → 0.25 | 0.04 → 0.03 |
| Aerial GL 1080 | 6,245 | 7.81 → 2.88 | 0.01 → 0.00 | 12.05 → 7.23 | 0.33 → 0.41 | 3.10 → 3.21 | 0.48 → 0.48 | 0.03 → 0.03 |
| Aerial VK 720 | 6,245 | 7.61 → 2.81 | 0.01 → 0.00 | 9.53 → 4.59 | 0.31 → 0.35 | 1.36 → 1.36 | 0.13 → 0.13 | 0.06 → 0.06 |
| Aerial VK 1080 | 6,245 | 7.67 → 2.96 | 0.00 → 0.00 | 9.85 → 5.20 | 0.31 → 0.36 | 1.73 → 1.72 | 0.23 → 0.23 | 0.06 → 0.06 |
| Crane GL 720 | 839 | 0.37 → 0.24 | 1.03 → 0.64 | 1.56 → 1.43 | 0.05 → 0.05 | 1.36 → 1.36 | 0.16 → 0.16 | 5.41 → 5.12 |
| Crane GL 1080 | 839 | 0.36 → 0.25 | 1.02 → 0.64 | 3.67 → 3.54 | 0.06 → 0.06 | 3.26 → 3.24 | 1.33 → 1.32 | 5.36 → 5.03 |
| Crane VK 720 | 839 | 0.36 → 0.24 | 0.99 → 0.63 | 0.82 → 0.69 | 0.05 → 0.05 | 1.13 → 1.12 | 0.08 → 0.08 | 0.80 → 0.80 |
| Crane VK 1080 | 839 | 0.36 → 0.25 | 1.01 → 0.64 | 1.55 → 1.42 | 0.05 → 0.05 | 1.87 → 1.85 | 0.38 → 0.38 | 0.80 → 0.80 |
| Drive GL 720 | 801 | 0.20 → 0.15 | 0.47 → 0.41 | 1.22 → 1.09 | 1.27 → 1.18 | 4.75 → 4.55 | 0.36 → 0.36 | 3.82 → 3.94 |
| Drive GL 1080 | 801 | 0.18 → 0.17 | 0.45 → 0.49 | 1.22 → 1.19 | 1.19 → 1.28 | 6.28 → 6.36 | 0.48 → 0.49 | 4.05 → 3.82 |
| Drive VK 720 | 801 | 0.18 → 0.17 | 0.42 → 0.46 | 0.75 → 0.83 | 1.23 → 1.29 | 4.17 → 3.90 | 0.27 → 0.27 | 3.32 → 3.20 |
| Drive VK 1080 | 801 | 0.18 → 0.15 | 0.42 → 0.41 | 0.77 → 0.74 | 1.18 → 1.17 | 5.39 → 5.74 | 0.33 → 0.33 | 3.53 → 3.34 |
| Market GL 720 | 1,843 | 2.81 → 2.71 | 0.00 → 0.00 | 4.41 → 4.30 | 9.08 → 9.22 | 5.18 → 5.08 | 0.00 → 0.00 | 9.05 → 9.06 |
| Market GL 1080 | 1,843 | 2.75 → 2.90 | 0.00 → 0.00 | 4.37 → 4.53 | 9.09 → 9.39 | 7.10 → 7.18 | 0.00 → 0.00 | 8.84 → 9.61 |
| Market VK 720 | 1,843 | 2.41 → 2.30 | 0.00 → 0.00 | 3.47 → 3.30 | 9.88 → 9.17 | 4.22 → 4.28 | 0.00 → 0.00 | 5.30 → 5.34 |
| Market VK 1080 | 1,843 | 2.34 → 2.37 | 0.00 → 0.00 | 3.34 → 3.37 | 9.16 → 9.54 | 6.11 → 6.18 | 0.00 → 0.00 | 5.11 → 5.16 |

The Greatfield camera still visited 6,245 statics in the median trace
frame. Exclusive loop time fell by 61–64%. Across those four views
GPU opaque changed by at most 0.11 ms. These figures are consistent with
a CPU saving at the same visible workload.

No events or GPU measurements were lost within the selected spans.
Before those spans the profiler counted 2,046 truncated records on
Greatfield and Freight, 1,787 truncated records and 47 GPU drops on
Millbrook and zero on Carnage. GPU results refer to their source frame.

## Image and workload checks for the first patch

All 56,636 pairs of presented frames in the main replay, screenshot
and trace runs agreed on every harness field other than timing. This
includes drawable size, simulation steps, visible work, LOD, grouping,
depth, shadows and triangles. All timed cuts had one step per frame
and zero clipping, cap hits or discarded time.

All 88 screenshot pairs were byte-identical across 131,788,800 pixels.
Freight included the close posts and adjacent frames 304/305 at 720p
and 234/235 at 1080p across a grouping change. At 1080p, turning
shadows off in 18 additional captures changed pixels in all 16 views
with casters. The two aerial Greatfield controls had zero shadow
draws and unchanged pixels. They cannot establish shadow fidelity.
The thin geometry extending past the district boundary in the aerial
captures is present on both builds.
Tests also cover off-camera casters, two cameras, motion, component and
entity visibility, hiding and publishing a region, mesh reload and
slot reuse.

<details>
<summary>Mean work per frame in the primary timed cuts</summary>

GL and VK agreed at each resolution. Camera visits count static owners
reached after the tree traversal. Camera calls and triangles include
the depth pass. Reduced counts meshes drawn at a lower detail level.
Shadow visits and draws are separate. In Greatfield the resolution
changes depth and group counts. In Millbrook it changes detail choices.
Compare across builds at the same resolution.

| View | Camera visits | Camera calls | Depth calls | Camera tris | Reduced | Shadow visits | Shadow calls | Shadow tris |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| Aerial 720 | 5,453.3 | 537.6 | 117.8 | 377,662 | 0.0 | 0.0 | 0.0 | 0 |
| Aerial 1080 | 5,453.3 | 676.6 | 213.7 | 413,544 | 0.0 | 0.0 | 0.0 | 0 |
| Street 720 | 835.3 | 312.3 | 125.6 | 101,184 | 0.0 | 687.0 | 687.0 | 71,022 |
| Street 1080 | 835.3 | 419.5 | 176.5 | 102,094 | 0.0 | 687.0 | 687.0 | 71,022 |
| Lane 720 | 967.5 | 382.2 | 133.8 | 278,995 | 0.0 | 1,755.5 | 1,596.2 | 441,685 |
| Lane 1080 | 967.5 | 621.8 | 266.8 | 315,698 | 0.0 | 1,755.5 | 1,596.2 | 441,685 |
| Rise 720 | 890.7 | 390.2 | 143.4 | 264,217 | 0.0 | 1,910.7 | 1,737.0 | 480,694 |
| Rise 1080 | 890.7 | 743.8 | 332.8 | 316,496 | 0.0 | 1,910.7 | 1,737.0 | 480,694 |
| Crane 720 | 859.5 | 242.0 | 60.8 | 234,253 | 0.0 | 1,811.4 | 1,643.9 | 454,944 |
| Crane 1080 | 859.5 | 716.7 | 316.9 | 304,914 | 0.0 | 1,811.4 | 1,643.9 | 454,944 |
| Drive 720 | 797.0 | 169.0 | 28.0 | 1,213,643 | 0.0 | 2,626.1 | 101.3 | 3,119,721 |
| Drive 1080 | 797.0 | 169.0 | 28.0 | 1,213,643 | 0.0 | 2,626.1 | 101.3 | 3,119,721 |
| Collapse 720 | 799.1 | 169.0 | 28.0 | 1,283,030 | 0.0 | 2,618.2 | 100.3 | 3,032,989 |
| Collapse 1080 | 799.1 | 169.0 | 28.0 | 1,283,030 | 0.0 | 2,618.2 | 100.3 | 3,032,989 |
| Approach 720 | 801.0 | 169.0 | 28.0 | 1,290,951 | 0.0 | 2,630.0 | 98.5 | 2,985,474 |
| Approach 1080 | 801.0 | 169.0 | 28.0 | 1,290,951 | 0.0 | 2,630.0 | 98.5 | 2,985,474 |
| Market 720 | 1,843.0 | 787.5 | 0.0 | 983,887 | 167.0 | 5,529.0 | 2,775.9 | 3,541,279 |
| Market 1080 | 1,843.0 | 796.7 | 0.0 | 1,006,715 | 125.6 | 5,529.0 | 2,782.1 | 3,544,440 |

</details>

<details>
<summary>Startup, memory and the worst frame on each route</summary>

First frame is the median time to the first presentation, including
startup. RSS is the peak process resident set. GPU memory is the largest
one-second process sample. Each launch supplies all timed sections of
that route.

| Route | First frame s | RSS MiB | Sampled GPU MiB |
| --- | ---: | ---: | ---: |
| Aerial GL 720 | 1.91 → 1.96 | 417.30 → 421.70 | 138.00 → 138.00 |
| Aerial GL 1080 | 2.01 → 1.96 | 417.70 → 421.60 | 152.00 → 152.00 |
| Aerial VK 720 | 1.71 → 1.71 | 415.90 → 419.30 | 164.00 → 164.00 |
| Aerial VK 1080 | 1.71 → 1.71 | 415.80 → 419.70 | 178.00 → 178.00 |
| Crane GL 720 | 0.80 → 0.85 | 218.00 → 222.40 | 99.00 → 99.00 |
| Crane GL 1080 | 0.85 → 0.85 | 219.50 → 224.50 | 113.00 → 113.00 |
| Crane VK 720 | 0.60 → 0.60 | 249.00 → 254.00 | 140.00 → 140.00 |
| Crane VK 1080 | 0.60 → 0.60 | 254.50 → 256.20 | 154.00 → 154.00 |
| Drive GL 720 | 4.41 → 4.37 | 1000.20 → 1007.80 | 490.00 → 490.00 |
| Drive GL 1080 | 4.47 → 4.46 | 1000.00 → 1000.30 | 532.00 → 532.00 |
| Drive VK 720 | 4.16 → 4.21 | 1178.20 → 1178.20 | 440.00 → 464.00 |
| Drive VK 1080 | 4.21 → 4.21 | 1183.00 → 1183.90 | 495.00 → 471.00 |
| Market GL 720 | 4.32 → 4.31 | 766.40 → 767.60 | 555.00 → 555.00 |
| Market GL 1080 | 4.41 → 4.26 | 788.60 → 770.70 | 624.00 → 623.00 |
| Market VK 720 | 4.11 → 4.11 | 923.80 → 928.10 | 457.00 → 457.00 |
| Market VK 1080 | 4.06 → 4.11 | 936.70 → 926.60 | 569.00 → 569.00 |

Each entry below identifies the run and frame, followed by the peak
interval and up to two neighbours on either side, in chronological
order. Times are milliseconds.

| Peak | Before | After |
| --- | ---: | ---: |
| Aerial GL 720 | 1/1897 · 19.77 / 15.41 / 20.99 / 16.53 / 11.31 | 1/1550 · 9.31 / 10.26 / 12.41 / 8.16 / 7.57 |
| Aerial GL 1080 | 1/1332 · 13.43 / 16.08 / 20.98 / 19.55 / 16.07 | 2/1168 · 7.04 / 7.05 / 10.42 / 8.34 / 7.96 |
| Aerial VK 720 | 2/1207 · 14.71 / 13.46 / 23.19 / 14.71 / 10.17 | 3/1919 · 7.47 / 9.94 / 10.68 / 9.27 / 8.32 |
| Aerial VK 1080 | 3/1543 · 12.23 / 13.70 / 18.55 / 14.53 / 12.59 | 1/1183 · 7.57 / 8.05 / 10.39 / 8.86 / 7.52 |
| Street GL 720 | 1/939 · 5.95 / 10.80 / 13.56 / 11.02 / 10.97 | 2/724 · 12.00 / 9.85 / 18.71 / 8.32 / 10.92 |
| Street GL 1080 | 1/306 · 13.35 / 14.92 / 17.28 / 9.12 / 10.24 | 2/423 · 8.42 / 6.51 / 10.62 / 7.01 / 9.82 |
| Street VK 720 | 3/173 · 6.70 / 6.21 / 12.04 / 7.28 / 6.76 | 1/461 · 3.95 / 4.36 / 5.27 / 4.15 / 4.10 |
| Street VK 1080 | 3/369 · 7.60 / 6.15 / 8.24 / 5.97 / 7.42 | 2/138 · 4.58 / 6.42 / 6.92 / 5.75 / 5.83 |
| Lane GL 720 | 1/174 · 10.90 / 10.87 / 11.55 / 10.74 / 9.90 | 1/88 · 10.30 / 10.58 / 13.87 / 10.24 / 9.46 |
| Lane GL 1080 | 1/171 · 10.87 / 10.41 / 12.39 / 10.61 / 10.18 | 2/204 · 10.32 / 10.25 / 11.39 |
| Lane VK 720 | 3/155 · 4.32 / 4.82 / 6.93 / 5.37 / 4.74 | 3/99 · 3.49 / 3.47 / 4.13 / 3.49 / 3.96 |
| Lane VK 1080 | 3/168 · 4.75 / 4.65 / 5.15 / 4.64 / 4.69 | 2/130 · 3.77 / 3.73 / 5.55 / 3.89 / 3.89 |
| Rise GL 720 | 2/271 · 9.66 / 9.74 / 9.82 / 9.81 / 9.61 | 2/267 · 9.00 / 9.04 / 9.76 / 8.91 / 9.00 |
| Rise GL 1080 | 3/249 · 12.58 / 12.22 / 13.60 / 11.64 / 11.63 | 2/250 · 10.55 / 10.99 / 12.05 / 10.55 / 10.52 |
| Rise VK 720 | 2/249 · 4.40 / 4.43 / 4.56 / 4.44 / 4.46 | 2/274 · 3.58 / 4.05 / 4.75 / 3.61 / 3.82 |
| Rise VK 1080 | 3/313 · 5.21 / 6.74 / 6.80 / 5.77 / 5.48 | 1/217 · 3.98 / 4.60 / 4.02 / 4.00 |
| Crane GL 720 | 3/504 · 8.42 / 9.08 / 9.60 / 9.04 / 8.50 | 1/422 · 7.70 / 7.93 / 8.07 / 8.04 / 7.99 |
| Crane GL 1080 | 2/421 · 13.81 / 12.68 / 18.32 / 14.84 / 13.30 | 2/475 · 9.62 / 10.70 / 11.82 / 10.93 / 9.05 |
| Crane VK 720 | 1/508 · 4.17 / 4.01 / 5.60 / 4.72 / 5.08 | 3/370 · 3.80 / 4.19 / 5.20 / 3.56 / 3.51 |
| Crane VK 1080 | 3/354 · 5.24 / 5.39 / 6.27 / 4.86 / 4.81 | 1/434 · 7.71 / 6.62 / 8.00 / 7.83 / 7.67 |
| Drive GL 720 | 2/210 · 8.82 / 8.64 / 10.43 / 7.78 / 8.75 | 3/210 · 8.90 / 8.89 / 10.10 / 8.35 / 8.61 |
| Drive GL 1080 | 2/198 · 10.85 / 10.69 / 11.93 / 10.82 / 10.88 | 3/227 · 10.86 / 10.89 / 11.92 / 11.03 / 10.79 |
| Drive VK 720 | 2/216 · 8.33 / 7.09 / 9.14 / 7.91 / 8.24 | 3/284 · 8.36 / 8.53 / 8.70 / 8.31 / 8.52 |
| Drive VK 1080 | 2/260 · 10.52 / 10.40 / 11.16 / 10.16 / 10.18 | 3/275 · 10.29 / 10.15 / 11.04 / 10.11 / 9.36 |
| Market GL 720 | 3/131 · 45.62 / 29.85 / 29.40 | 3/131 · 46.11 / 29.85 / 30.04 |
| Market GL 1080 | 1/131 · 49.89 / 33.16 / 33.36 | 3/131 · 50.14 / 34.29 / 33.84 |
| Market VK 720 | 2/131 · 53.43 / 23.24 / 23.25 | 1/131 · 51.94 / 23.27 / 23.25 |
| Market VK 1080 | 2/131 · 66.89 / 24.10 / 23.43 | 2/131 · 58.72 / 24.36 / 23.65 |

</details>

## Combined gameplay

The first comparison used an OpenGL terrain workshop with 32 supported
actors, 5,000 live GPU particles, physics and UI. Each side had three
25-second unprofiled runs per resolution after at least two seconds
of warm-up, with one extra set of three per side at 1080p in the opposite
order. Each capture advanced 1,500 or 1,501 simulation steps. There were
no background frames, resource failures, script faults, capped steps or
discarded time. The last row combines both 1080p sets.

| GL | Before | After | p99 Δ | Frames | Over 5 ms | Over 16.67 ms |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| 720p | 3.05 / 4.52 / 5.08 / 7.36 | 3.02 / 4.52 / 5.01 / 8.05 | -1.2% | 25,559 → 25,580 | 309 → 264 | 0 → 0 |
| 1080p | 4.07 / 6.26 / 7.55 / 10.01 | 4.22 / 6.78 / 7.94 / 10.25 | +5.1% | 18,648 → 18,209 | 4,234 → 4,622 | 0 → 0 |
| 1080p reversed | 4.06 / 6.22 / 7.31 / 10.00 | 4.19 / 6.75 / 7.99 / 10.00 | +9.4% | 18,743 → 18,346 | 4,249 → 4,599 | 0 → 0 |
| 1080p all six | 4.06 / 6.24 / 7.43 / 10.01 | 4.20 / 6.77 / 7.96 / 10.25 | +7.2% | 37,391 → 36,555 | 8,483 → 9,221 | 0 → 0 |

| GL | Preparation s | Peak RSS MiB | Device MiB | Worst sequence after in ms |
| --- | ---: | ---: | ---: | ---: |
| 720p | 0.038 → 0.036 | 192 → 192 | 466 → 459 | 3.00 / 3.81 / 8.05 / 3.07 / 2.89 |
| 1080p | 0.039 → 0.012 | 200 → 200 | 470 → 471 | 7.43 / 5.53 / 10.25 / 7.61 / 8.63 |
| 1080p reversed | 0.039 → 0.012 | 202 → 200 | 483 → 484 | 4.66 / 1.66 / 10.00 / 1.32 / 4.47 |

**The first patch increased the 1080p tail.** The six-run p99 increased 7.2%. Both
sets passed the 10% relative regression gate. The new median p99 was
still within 8.33 ms. Individual frames exceeded that budget, and the
5 ms engine goal remains open.

A separate fixed-clock control through the player matched all counters
across four 1,500-frame pairs. It visited all 33 static owners per frame,
below the 256 required for the index. It drew 205 camera calls and
13,184 camera triangles per frame with zero grouped commands.
For frames 48–1499 the intervals were 3.38 / 4.25 / 4.95 / 7.00 ms
before and 3.35 / 3.85 / 4.76 / 5.77 ms after. Two additional 90-frame
diagnostic cuts at frames 745–834 and 1395–1484 put CPU culling and
submission at 0.66–0.68 ms and GPU opaque around 2.00 ms in both builds.
These fixed-step results do not explain the live timing difference.

### Live 1080p follow-up

Four ten-second profiled launches used the same project, player builds
and controls with profiler depth four. Each row excludes seven trailing
frames without a complete GPU result. No additional truncation or
event loss occurred. Paired counts include only resolved frames. The
last three columns compare the median across those frames to the
median of their slowest 1%. Tail with step counts how many of those
slow frames included a simulation step.

| Capture | Paired | p99 | Tail with step | Swap wait | CPU submit | GPU opaque |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| Before 1 | 2466 | 7.54 | 1 / 24 | 1.27 → 6.87 | 0.66 → 0.61 | 1.97 → 1.96 |
| After 1 | 2171 | 8.10 | 4 / 21 | 1.35 → 6.38 | 0.68 → 0.65 | 1.97 → 2.14 |
| After 2 | 2265 | 8.02 | 6 / 22 | 1.19 → 6.36 | 0.66 → 0.65 | 1.97 → 2.11 |
| Before 2 | 2282 | 7.96 | 12 / 22 | 1.23 → 4.21 | 0.67 → 0.63 | 1.97 → 1.97 |

Most of the extra time on slow frames was in the swap wait. Camera
submission remained close to its typical cost. A wait can reflect
prior GPU work or presentation scheduling, so the underlying cause of
the live difference is unresolved.

### Both changes in the combined workload

A fresh comparison ran `3a0da351` against `8ece0d00`. The same capture
tool, workload, warm-up, 25-second interval and p99 checks were used.
The launcher ran each verified binary in place. Three pairs per size
alternated order and the first pair started on opposite builds at the
two resolutions. Preparation is time displaying the loading screen.
Device memory includes other desktop clients.

| GL | Before | After | p99 Δ | Frames | Over 5 ms | Over 8.33 ms | Over 16.67 ms |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| 720p | 3.03 / 4.54 / 5.06 / 15.96 | 3.02 / 4.55 / 5.05 / 7.88 | -0.2% | 25,540 → 25,587 | 298 → 314 | 1 → 0 | 0 → 0 |
| 1080p | 4.17 / 6.72 / 7.97 / 10.00 | 4.12 / 6.57 / 7.83 / 10.01 | -1.7% | 18,539 → 18,352 | 4,240 → 4,531 | 31 → 57 | 0 → 0 |

| GL | Preparation s | Peak RSS MiB | Device MiB | Worst sequence after in ms |
| --- | ---: | ---: | ---: | ---: |
| 720p | 0.031 → 0.004 | 194 → 192 | 460 → 473 | 3.50 / 3.16 / 7.88 / 3.13 / 1.90 |
| 1080p | 0.012 → 0.039 | 201 → 199 | 487 → 482 | 5.06 / 1.94 / 10.01 / 4.85 / 5.14 |

At 1080p the run p99 values were 7.21 / 7.97 / 8.02 ms before and
8.19 / 7.83 / 7.04 ms after. Which build was slower varied by pair.
The earlier 7.2% increase did not reproduce in the median. More frames
still exceeded 8.33 ms (31 → 57) and 5 ms (4,240 → 4,531). These
results do not establish a combined gameplay speedup.

Both resolutions passed the 10% relative p99 gate. All 12 runs had
zero inactive samples, script faults, resource failures, capped steps
and discarded simulation time. Each advanced 1,500 or 1,501 steps.
All 43,939 frames on the new build met 16.67 ms. The longest baseline
frame was sample 5,700 in the third 720p run. The five intervals
around it measured 3.68 / 2.63 / **15.96** / 7.11 / 2.90 ms.

## Scope of validation

The first patch passed 17 desktop test runs from the
[validation manifest](../tools/validation/suites.json). These covered
cameras, shadows, asset residency, submission, submission keys and
resource handoff. Four more submission checks disabled the solid shader,
including a pair with depth filtering for single instances and distant
grouping both disabled.
The streaming patch passed the camera, shadow and residency checks on
modern GL, portable GL and VK. Vulkan validation reported no errors.
The streaming test moves an invisible mesh into view, reveals it, then
moves it out again and verifies eviction.

Each patch also ran four automated Play and Stop checks through the
normal editor toolbar. On the first patch, Greatfield advanced 17 steps
on GL and 16 on VK. Freight advanced 16 and 15 respectively. Each
reported zero diagnostics and returned to the unchanged document. The first Game
frame arrived 106–531 ms after pressing Play. Editor measurements are
separate from standalone timings.

On the second patch, Greatfield advanced 17 steps on GL and 16 on VK.
Freight advanced 16 on both. The first Game frame took 109–534 ms.
All four checks finished without diagnostics or scene edits.

The four changed translation units passed syntax checks with Android
NDK 28.2 for ARM64 and x86-64 and with Emscripten. The rendering
comparisons cover the Linux desktop GPU above. No Android or browser
runtime, other driver, networked game or human-play acceptance is
established by these results.

## Repeat the independent check

Use the [Freight generator and export commands](DISTANT_GROUPS_23.md#reproducing-the-independent-test).
Make **one export per clean revision** from identical inputs. Use the
matching source root and build for each exporter. Leave
`JUDAS_DISTANT_GROUPS` and `JUDAS_STATIC_VISIBILITY` unset on both sides.
Compare the two exported players in alternating order. Never compare
the previous ungrouped control to the new default.

For example, set `FREIGHT` to the generated project directory and
`BEFORE` and `AFTER` to the two absolute export paths. From the engine
source root, run the following for each renderer and height.

```sh
set -eu
mkdir -p "$PWD/.cache"
api=opengl
h=720
w=$((h * 16 / 9))
logdir=$(mktemp -d "$PWD/.cache/visible.XXXXXX")
cp "$FREIGHT/$h.txt" "$logdir/route.txt"
tail -n 1 "$FREIGHT/$h.txt" >> "$logdir/route.txt"
unset JUDAS_STATIC_VISIBILITY JUDAS_DISTANT_GROUPS JUDAS_RENDER_BATCHING
for game in "$BEFORE" "$AFTER" "$AFTER" "$BEFORE" "$BEFORE" "$AFTER"
do
  log=$(mktemp "$logdir/$api-$h.XXXXXX")
  python3 -B tools/workspace_storage.py run -- env \
    SDL_VIDEODRIVER=x11 SDL_AUDIODRIVER=dummy __GL_SYNC_TO_VBLANK=0 \
    JUDAS_GRAPHICS="$api" JUDAS_WINDOW_SIZE="${w}x${h}" \
    JUDAS_SHADOWS=1 JUDAS_PROFILE=0 JUDAS_TEST_SCRIPT="$logdir/route.txt" \
    "$game/judas" > "$log.stdout" 2> "$log"
done
```

The repeated viewport assertion reproduces the measured route hash.
Use `vulkan` for the second backend and `1080` for the other height.
Match every `[HarnessPresent]` field apart from `intervalMs` and `activeMs`.
Use `intervalMs` for the frame times in the ranges above. Check images
in separate runs. The [combined matrix](WHOLE_ENGINE_PERFORMANCE.md)
uses `--cases combined --seconds 25 --repeats 3 --cap 0 --no-profile`.

<details>
<summary>Build and input identities</summary>

These SHA-256 digests identify binaries, inputs and normalised scripts.
Git rows use commit IDs. The prior player predates a documentation-only
commit. All three measured revisions were clean. The version stamp in the
binaries still used the prior alpha version during development.

| Build | Before | After |
| --- | ---: | ---: |
| Git | `3a0da3513d0545a23c2c43d74f5b522cf8cf4da9` | `1f3bcda5864e60108a77214c47d65f8827a8b4c2` |
| Desktop player | `be11bd6519ec84a2ca019464b68c27d8e76cd417d51fcc8d7a3c723c0a9296a7` | `01a8d105e8bc15809822978f71cadfb98dd0e5e308747f5a9e51e78629317484` |
| Editor | `b5ac40fe8d85ba9970a93da34fd5659f13255d9e871bb264e692b82ecbd281ca` | `87bd21fd2ad2c6db8b0979d969c3d1550a3270ad6f166aac56f0ce3721893c5f` |
| Exporter | `98d778b5cc605ebd81c749002f354d3726f8368b5bb6d531ebba8b07cd868417` | `ed8d860f9e8585be3e20636f41f174702f3bd2d46b4d31cbf18f2d1ea600534d` |
| Application benchmark | `984c5f7b64854cc06d1fb719cddd0eeaea7e94f2f2e32ac95d72b76e672b6ddb` | `753dd5e22f184414dceb095184b07739cb4bc839d2e7c68565d6fb3fd9eee049` |
| Greatfield export | `8cb54dec8a2114774e2ae0af16bdc3e3a8f8095bedfa564729ac3ceb548b2fc4` | `c96c5b2a7a090bb9772a71add6505471903db41a9b1699091077c59578096ba8` |
| Freight export | `90e3d01000a0d2d1587f5de366832231f770a9470476bfb165281bf591292f70` | `da260f234761d35e81be1a8712a7d41b4bc8f9f723550c557c6f5c8734ec09a0` |

| Input | Digest |
| --- | ---: |
| Greatfield (13,719 files) | `5b70d41ea414c3831a1656d3a07a0ad31bc0d09af62e847be02276c66918ab0f` |
| Greatfield 720 route | `da3817b5dc7e57e4ec1cecc8d92a210be90fabe950644fac8b977741977595c4` |
| Greatfield 1080 route | `4bf077f8b642a3071667feeede161159b5fd17595b8a90e552e8b6988759d89e` |
| Freight (2,102 files) | `0d0b06069f46b2b5a37b595d8e9c65973fa758d528257a7d760fda2288954fb8` |
| Freight 720 route | `9b56bf0381945046dbf4e07e114b63e297d60fa82fac45f56bb688874f294443` |
| Freight 1080 route | `5f3d28ded4f7855758dc3a5786c9763c2cddcabdf2ac545f3939bda9ba3e1e0e` |
| Carnage (215 files) | `5f4d88e5eccdfa8a14d07c97d12ab3d77db086a1392b9d216cf8fb5cc57fbe8e` |
| Carnage 720 route | `bf51814e409790e8d8586b3239fd470a61823fae452f754cccb5e83a79c1fdcb` |
| Carnage 1080 route | `05a379be15d0fef0627cabf599b0301d67fcdbadda534cbba0d345f474e0703e` |
| Millbrook (1,472 files) | `db769b398995504068625bbb9fd93682616cf56abbfd220ed229bcc7d0f6bb35` |
| Millbrook 720 route | `aac27224c5133532ffffde42946f17c46566b34bafef45c1682d57ffda37001c` |
| Millbrook 1080 route | `f89c16d1d21aa63fa72dbd8b48026dcc48fb5ce717c761a23dd2e096f132a1a6` |
| Carnage launcher | `cd184824ad17254c44164b3fff5c1a86490b42e688caf38a6549f724f4d39e6d` |
| Millbrook launcher | `718ed66f324c4244a1978648f4dc1f2676ac6fe4818fed0627d1d09fe9ffeb40` |
| Market test save | `49d16e648f15c76d90fe618f511a90a464e9827e280283a4cd6802032064a39d` |
| Combined workload | `6afdf83fd476915be3239028c70f8c4bb93494251951e874e62298b6f6086eb1` |
| Combined project | `e45a62984282f67b0359e60e2f5981abf2cd4bbcca287738b979e06649f50305` |
| Combined fixed route | `0ca65942b43cd2e5edfafd5a730810256ad271a5b6a6d893c3dd402604cfedc4` |

| Follow-up | Identity |
| --- | ---: |
| Git | `8ece0d001d459a94fd655028b89d1363278b2bd2` |
| Player | `78a67373cb398be481333bce3d8773a86ce55a34ebba035e56cb2e73c8d2eca5` |
| Editor | `435d62062ab5225bccf1c81a8b0c3ed49ff5ddc5746f514c5526053f6a1e0996` |
| Exporter | `55c62e76f635e2a576cbbb2278623b4f9ad2d45f4d138d0b45666ce290e4fb38` |
| Combined benchmark | `15f3b0ce7b07dbaa891f44bae99be82ddf9e985cb6c4cddb9a7b966f00a3d9dd` |
| Streaming trial player | `4985f04e8fbb692b1490377eeddd18b1237c0abc5e05f2fe2b766c9bb2ffe5de` |
| Trial demand log | `dbf827311febae6061bf7268c257226ecd8d59b20e52014840f713833705a8b6` |

</details>
