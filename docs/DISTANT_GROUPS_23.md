# Distant mesh submission on desktop

**Keep grouping on capable desktop renderers.** In the Greatfield aerial
replay the GTX 970 missed 16.67 ms on 22 of 12,000 frames with grouping,
down from all 12,000. At street level the count fell from 43 to zero.
Median frame times fell 51–73% from above, 19–36% at street level and
11–27% in the independent Freight project. Carnage and Millbrook
kept their original draws on the routes tested. Check the
[selection rules](RENDERER_V2.md#distant-mesh-submission) before expecting
a gain in another game.

## What changed

After visibility, detail selection and normal instancing, a city could
still need over 5,000 colour calls for different small meshes. Judas now
shares immutable GPU storage and submits adjacent compatible meshes together.
Each command still references its own indices, transform and tint. Near,
large and incompatible draws end a group. The original 2.3 measurements below kept
shadow and depth draws separate. Experimental also groups eligible
[OpenGL shadow draws](RENDERER_V2.md#distant-mesh-submission). No content-specific condition, new occlusion,
LOD reduction, simulation change or map preprocessing is required.

Each primary pair uses the **same executable**. Individual sets
`JUDAS_DISTANT_GROUPS=0` before startup, which disables both shared pages
and grouped submission. Grouped uses the default. Both use the faster lookup
for meshes without material bindings. Its separate test is below.

## Measured routes

- Clean Experimental `3a0da351`, Linux x86-64, GCC 15.2 Release, Ryzen 5 5600,
  16 GB RAM, GTX 970 4 GB, NVIDIA 580.196.07. GL is OpenGL 4.6 and VK is
  the Vulkan 1.4.312 bridge. Modern policy, default quality, batching,
  shadows, opaque shader and depth prepass enabled.
- [Player harness](TEST_HARNESS.md), SDL X11 under Wayland, hidden
  window, actual 1280×720 or 1920×1080 drawable, swap interval zero,
  uncapped, dummy audio, blocking loads and `PRESENT_ALL`. One 1/60 s tick
  per rendered frame in the measured cuts. Zero capped steps, clipping
  or discarded backlog there. Both sides include the workspace guard,
  frame logging and one-second GPU process sampling. These add overhead.
- Three fresh process pairs per setting with alternating order. Frame times
  show **p50 / p95 / p99 / maximum in ms**. Each row uses the median
  of the three per-run percentiles and the worst individual frame.
  Counts pool the three runs. Screenshots were outside timing cuts.
  The scripted clock matches gameplay across players even if wall time
  overruns a frame. Live checks follow separately.
- [Greatfield](WHOLE_ENGINE_PERFORMANCE.md#dense-3d-district-on-experimental)
  uses the local WMP district export. Frames 48–1047 at street level and
  1098–2097 from above, 3,000 samples per side per view. All eight
  comparisons passed the repository p99 regression gate. That gate needs
  at least 1,000 samples per capture. The short game sections below are
  descriptive comparisons.
- Freight is a separate exported project. It has 1,047 different cargo
  meshes, mirrored stacks, repeated posts and road markings, and directional
  shadows. Its moving camera passes the stacks at road level, rises, then
  looks down from crane height. Frames 48–204, 216–323 and 350–515 give
  471, 324 and 498 samples per side respectively.

### Greatfield and Freight frame times

| View | Individual | Grouped | p50 Δ | Over 16.67 ms | Over 8.33 ms after |
| --- | ---: | ---: | ---: | ---: | ---: |
| Aerial GL 720 | 39.44 / 42.58 / 44.58 / 65.98 | 10.47 / 11.84 / 13.00 / 17.35 | -73.4% | 3,000 → 1 | 3,000 |
| Aerial GL 1080 | 39.62 / 42.45 / 44.37 / 71.99 | 11.59 / 13.13 / 14.53 / 23.74 | -70.8% | 3,000 → 13 | 3,000 |
| Aerial VK 720 | 18.50 / 20.10 / 22.41 / 33.64 | 8.96 / 10.83 / 12.71 / 19.69 | -51.6% | 3,000 → 5 | 2,691 |
| Aerial VK 1080 | 18.54 / 20.09 / 21.28 / 31.55 | 9.09 / 10.66 / 12.30 / 22.74 | -51.0% | 3,000 → 3 | 3,000 |
| Street GL 720 | 12.13 / 14.44 / 16.51 / 25.80 | 7.80 / 8.65 / 9.71 / 12.17 | -35.7% | 26 → 0 | 484 |
| Street GL 1080 | 12.51 / 14.32 / 16.16 / 27.14 | 8.48 / 9.50 / 10.51 / 15.01 | -32.2% | 17 → 0 | 1,662 |
| Street VK 720 | 5.92 / 6.77 / 7.53 / 8.72 | 4.51 / 5.30 / 5.97 / 15.49 | -23.8% | 0 → 0 | 11 |
| Street VK 1080 | 5.96 / 6.70 / 7.33 / 9.56 | 4.83 / 5.31 / 5.88 / 7.90 | -18.9% | 0 → 0 | 0 |
| Lane GL 720 | 12.38 / 13.15 / 15.03 / 21.19 | 9.15 / 10.21 / 10.94 / 12.32 | -26.1% | 1 → 0 | 431 |
| Lane GL 1080 | 13.28 / 14.85 / 15.61 / 19.08 | 10.32 / 11.06 / 11.53 / 13.63 | -22.3% | 2 → 0 | 444 |
| Lane VK 720 | 5.15 / 5.53 / 5.77 / 7.08 | 4.40 / 5.09 / 5.65 / 5.90 | -14.5% | 0 → 0 | 0 |
| Lane VK 1080 | 5.44 / 5.98 / 6.14 / 7.14 | 4.60 / 5.08 / 5.33 / 5.82 | -15.5% | 0 → 0 | 0 |
| Rise GL 720 | 12.68 / 13.33 / 14.49 / 15.23 | 9.41 / 9.86 / 9.96 / 14.10 | -25.8% | 0 → 0 | 324 |
| Rise GL 1080 | 13.19 / 13.96 / 14.34 / 15.82 | 10.94 / 11.77 / 12.02 / 13.16 | -17.1% | 0 → 0 | 324 |
| Rise VK 720 | 5.17 / 5.35 / 5.44 / 5.80 | 4.51 / 4.99 / 5.46 / 5.54 | -12.7% | 0 → 0 | 0 |
| Rise VK 1080 | 5.64 / 6.30 / 6.58 / 7.08 | 4.91 / 5.49 / 5.89 / 6.15 | -13.0% | 0 → 0 | 0 |
| Crane GL 720 | 11.53 / 12.20 / 13.65 / 16.64 | 8.39 / 8.64 / 10.41 / 12.85 | -27.2% | 0 → 0 | 337 |
| Crane GL 1080 | 12.74 / 13.05 / 14.10 / 18.35 | 10.49 / 11.00 / 11.17 / 11.86 | -17.7% | 2 → 0 | 497 |
| Crane VK 720 | 4.88 / 5.05 / 5.18 / 5.37 | 4.07 / 4.64 / 5.60 / 7.58 | -16.7% | 0 → 0 | 0 |
| Crane VK 1080 | 5.34 / 5.74 / 6.10 / 7.47 | 4.76 / 5.06 / 5.56 / 6.14 | -10.9% | 0 → 0 | 0 |

### What made the difference

The city stayed just as detailed. From above, each frame still visited
5,453 objects on average. At 720p it sent 5,135 small meshes in 101 calls
and left the other calls alone. Total camera calls fell 90%. At 1080p
more meshes cross the existing screen-size threshold for depth draws.
The higher resolution does more geometry work even on the same route.

The terminal mixes nearby and distant objects. At 1080p the lane still
sends 267 depth calls and 1,596 shadow calls per frame. Colour batching
saved about 515 calls. Even from crane height the shadow charts remain
populated. The 720p Vulkan crane p99 rose in the first three pairs
(5.18 → 5.60 ms). Six more pairs with reversed order brought the
nine-pair median to 5.18 → 5.01 ms and pooled p99 to 5.45 → 5.34 ms.
The worst frame across all nine still rose from 6.43 to 7.58 ms.

Mean calls and triangles per frame follow. GL and VK counts agreed.
Camera totals include the depth prepass. Grouped meshes are counted
before and after combining their colour calls. One set of triangle,
visibility, detail and shadow counts applies to both modes at each size.

| View | Visits | Camera calls | Grouped meshes → calls | Camera triangles | Depth calls | Shadow calls | Shadow triangles |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| Aerial 720 | 5,453 | 5,571 → 538 | 5,135 → 101 | 377,662 | 118 | 0 | 0 |
| Aerial 1080 | 5,453 | 5,667 → 677 | 5,080 → 90 | 413,544 | 214 | 0 | 0 |
| Street 720 | 835 | 961 → 312 | 687 → 38 | 101,184 | 126 | 687 | 71,022 |
| Street 1080 | 835 | 1,012 → 420 | 634 → 42 | 102,094 | 177 | 687 | 71,022 |
| Lane 720 | 967 | 1,004 → 382 | 686 → 64 | 278,995 | 134 | 1,596 | 441,685 |
| Lane 1080 | 967 | 1,137 → 622 | 564 → 49 | 315,698 | 267 | 1,596 | 441,685 |
| Rise 720 | 891 | 952 → 390 | 619 → 57 | 264,217 | 143 | 1,737 | 480,694 |
| Rise 1080 | 891 | 1,142 → 744 | 439 → 42 | 316,496 | 333 | 1,737 | 480,694 |
| Crane 720 | 860 | 844 → 242 | 668 → 66 | 234,253 | 61 | 1,644 | 454,944 |
| Crane 1080 | 860 | 1,100 → 717 | 427 → 43 | 304,914 | 317 | 1,644 | 454,944 |
| Drive 720 | 797 | 169 → 169 | 0 → 0 | 1,213,643 | 28 | 101 | 3,119,721 |
| Drive 1080 | 797 | 169 → 169 | 0 → 0 | 1,213,643 | 28 | 101 | 3,119,721 |
| Market 720 | 1,843 | 788 → 788 | 0 → 0 | 983,887 | 0 | 2,776 | 3,541,279 |
| Market 1080 | 1,843 | 797 → 797 | 0 → 0 | 1,006,715 | 0 | 2,782 | 3,544,440 |

### Nearby objects, boundaries and shadows

Across 37,332 matched gameplay frame pairs in the four projects, the
recorded work counters agreed after expanding just the grouped call
counts. Camera detail, triangles, shadow work and simulation steps agreed
without adjustment. The approach and collapse frames count only once.

All **96 pairs** of captured images were byte-identical within each
renderer. That covers 32 Greatfield pairs, 28 Freight, 16 Carnage,
12 Millbrook and eight overdraw pairs. The earlier Greatfield executable
also matched the new one in eight more captures. The two exports share
13,727 byte-identical files. Only the executable and its provenance changed.
The roads extending beyond the tile edge are visible in both builds.

- In Freight the checks include the posts beside the camera and consecutive
  frames around the largest change in grouped mesh count during the rise
  (304–305 at 720p and 234–235 at 1080p). The images and the independent
  shadow counters agreed on each side of those changes.
- A separate shadows-off run at 1080p changed 587,522 pixels on GL and
  587,519 on VK in the lane. The original 1,643 shadow calls fell to zero.
  The short city street route changed 101,379 and 101,380 pixels. Both
  high city views had zero shadow draws in either mode. They cannot by
  themselves establish shadow correctness.
- Automated Editor Play and Stop on Greatfield and Freight advanced 16
  steps with zero diagnostics and returned to the unchanged document on
  each backend. The first Game frame arrived 115–906 ms after pressing
  Play, mixing warm and cold compilation. These automated checks are
  separate from the player timings.
- Renderer tests cover near objects of similar size, mirrored
  winding, texture and fade changes, coplanar ties, edits, clones, indirect
  binding restoration and an off-camera mesh casting into the light view.

## CPU and GPU timings

Separate profiler launches captured 90 complete frames per route and mode.
These are **median milliseconds** from the shorter Greatfield flight
(frames 334–423), the Freight crane (415–504) and the 1080p Millbrook
market (135–224). Each GPU result was resolved on its own source frame.
The diagnostics had already counted 2,046 truncated records on the first
two routes and 1,787 truncations and 47 dropped GPU records in Millbrook.
No loss, pending timing or incomplete scope occurred in the slices used.

CPU culling and submission time includes depth setup. GPU opaque includes
GPU depth. The GPU measures elapsed pass time, which can include waiting
for more commands. The large GL opaque time drop can therefore include
fewer gaps in submission. CPU and GPU overlap. Use the unprofiled table
above for the actual change in frame time.

| View | CPU cull + submit | CPU shadow | CPU simulation | GPU opaque | GPU depth | GPU shadow |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| Aerial GL 720 | 43.27 → 11.54 | 0.08 → 0.07 | 0.54 → 0.31 | 32.77 → 2.65 | 0.25 → 0.25 | 0.04 → 0.04 |
| Aerial GL 1080 | 44.87 → 12.31 | 0.09 → 0.07 | 0.62 → 0.32 | 33.96 → 3.24 | 0.48 → 0.48 | 0.03 → 0.03 |
| Aerial VK 720 | 20.37 → 9.87 | 0.04 → 0.03 | 0.47 → 0.31 | 5.10 → 1.59 | 0.14 → 0.14 | 0.06 → 0.06 |
| Aerial VK 1080 | 20.49 → 10.30 | 0.03 → 0.03 | 0.48 → 0.34 | 4.90 → 1.73 | 0.23 → 0.23 | 0.06 → 0.06 |
| Crane GL 720 | 4.29 → 1.58 | 5.96 → 5.80 | 0.07 → 0.05 | 3.42 → 1.36 | 0.16 → 0.16 | 5.76 → 5.53 |
| Crane GL 1080 | 5.40 → 3.77 | 6.09 → 5.94 | 0.08 → 0.06 | 4.49 → 3.32 | 1.35 → 1.37 | 5.79 → 5.54 |
| Crane VK 720 | 1.76 → 0.83 | 2.02 → 2.01 | 0.05 → 0.04 | 1.14 → 1.13 | 0.08 → 0.08 | 0.80 → 0.80 |
| Crane VK 1080 | 2.10 → 1.58 | 2.03 → 2.05 | 0.05 → 0.05 | 1.72 → 1.83 | 0.38 → 0.38 | 0.80 → 0.80 |
| Market GL 1080 | 4.56 → 4.48 | 8.33 → 7.84 | 9.60 → 9.44 | 7.14 → 7.11 | 0.00 → 0.00 | 9.81 → 9.26 |
| Market VK 1080 | 3.50 → 3.46 | 6.80 → 6.64 | 10.01 → 9.48 | 6.10 → 6.12 | 0.00 → 0.00 | 5.55 → 5.18 |

Grouped draws upload command data each frame. Median upload volume in the
720p flight rose from 501 to 615 KiB. The city used 23.69 MiB of 24 MiB
reserved geometry pages, Freight used 49.61 of 50 MiB and Millbrook
22,328 bytes of 64 KiB. These pages replace individual mesh buffers.
The numbers describe this load, without long-term streaming churn.

**Separate queue test.** On the way to the final build, a diagnostic switch
compared the previous lookup with direct lookup for keys with no material
slots. With grouping on, the 1080p aerial colour queue took 1.265 → 0.582 ms
on GL and 1.178 → 0.576 ms on VK in the 90-frame trace. In two pairs of
unprofiled 210-frame cuts the corresponding median frame times fell by
0.92–1.33 ms on GL and 1.08–1.38 ms on VK. The switch was removed. This
saving is common to both columns of the final test.

## Existing games and overdraw

**No grouped command occurred on either of the following gameplay routes.**
Their meshes and materials already take other paths. Individual and grouped
use the same player through each game's launcher script in a read-only
project mirror, with isolated test settings and saves.

- Carnage selects the tank at frame 22 with its simplified shadows on.
  Drive covers 100–419. Approach (100–209) and Collapse (210–259)
  are parts of that drive. The deck release and impact each fired once.
- Millbrook restores the market checkpoint at frame 40. Market covers
  131–490 including the first camera turn and 180 frames each of W and S.
  This is still well outside the 60 FPS budget. At 1080p it selected 126
  reduced meshes per frame against 167 at 720p. The two resolutions do
  different work. At the same resolution, all detail and shadow choices
  matched. Each game's script output matched through its full replay.

The first three 1080p market pairs had higher p99 on both backends.
We repeated six more pairs per backend and size. The table gives the
median of nine p99s, then p99 over all 3,240 frame intervals per side.
The direction depends on the samples. Simulation and shadow submission
cost more than camera submission in the 1080p traces. Grouping provides
no clear benefit here.

| Market | Median p99 | Pooled p99 | Max |
| --- | ---: | ---: | ---: |
| GL 720 | 31.41 → 32.47 | 31.64 → 31.62 | 48.42 → 50.32 |
| VK 720 | 31.99 → 30.35 | 34.21 → 31.05 | 57.54 → 59.55 |
| GL 1080 | 33.75 → 33.30 | 34.30 → 33.70 | 50.20 → 50.58 |
| VK 1080 | 28.98 → 29.61 | 33.31 → 32.17 | 66.90 → 61.31 |

<details>
<summary>Game comparisons including the approach and collapse</summary>

| View | Individual | Grouped | p50 Δ | Over 16.67 ms | Over 8.33 ms after |
| --- | ---: | ---: | ---: | ---: | ---: |
| Drive GL 720 | 8.83 / 9.12 / 9.27 / 14.07 | 8.84 / 9.10 / 9.30 / 10.09 | +0.1% | 0 → 0 | 849 |
| Drive GL 1080 | 10.55 / 11.25 / 11.56 / 12.14 | 10.54 / 11.18 / 11.54 / 12.20 | -0.2% | 0 → 0 | 960 |
| Drive VK 720 | 8.21 / 8.49 / 8.64 / 8.89 | 8.21 / 8.51 / 8.64 / 8.72 | 0.0% | 0 → 0 | 259 |
| Drive VK 1080 | 9.82 / 10.31 / 10.68 / 11.07 | 9.85 / 10.30 / 10.70 / 11.32 | +0.4% | 0 → 0 | 958 |
| Collapse GL 720 | 8.89 / 9.18 / 9.49 / 10.12 | 8.91 / 9.19 / 9.42 / 9.44 | +0.2% | 0 → 0 | 135 |
| Collapse GL 1080 | 10.68 / 11.49 / 11.56 / 12.14 | 10.64 / 11.26 / 11.46 / 12.20 | -0.4% | 0 → 0 | 150 |
| Collapse VK 720 | 8.24 / 8.63 / 8.66 / 8.89 | 8.29 / 8.55 / 8.62 / 8.68 | +0.5% | 0 → 0 | 57 |
| Collapse VK 1080 | 9.95 / 10.91 / 11.00 / 11.07 | 9.95 / 10.56 / 10.89 / 11.00 | +0.0% | 0 → 0 | 150 |
| Approach GL 720 | 8.85 / 9.12 / 9.27 / 14.07 | 8.86 / 9.13 / 9.24 / 10.09 | +0.1% | 0 → 0 | 288 |
| Approach GL 1080 | 10.55 / 11.33 / 11.64 / 11.81 | 10.53 / 11.18 / 11.56 / 11.85 | -0.2% | 0 → 0 | 330 |
| Approach VK 720 | 8.20 / 8.43 / 8.47 / 8.51 | 8.22 / 8.40 / 8.42 / 8.49 | +0.2% | 0 → 0 | 74 |
| Approach VK 1080 | 9.81 / 10.15 / 10.46 / 10.95 | 9.79 / 10.26 / 10.68 / 11.02 | -0.2% | 0 → 0 | 328 |
| Market GL 720 | 25.03 / 28.50 / 31.41 / 45.54 | 24.89 / 28.85 / 33.82 / 50.32 | -0.6% | 1,080 → 1,080 | 1,080 |
| Market GL 1080 | 25.84 / 29.99 / 33.81 / 50.20 | 24.92 / 29.54 / 37.06 / 48.32 | -3.6% | 1,080 → 1,080 | 1,080 |
| Market VK 720 | 23.13 / 26.71 / 34.87 / 57.54 | 23.12 / 25.90 / 30.35 / 56.33 | 0.0% | 1,080 → 1,080 | 1,080 |
| Market VK 1080 | 22.59 / 25.52 / 27.58 / 61.53 | 22.92 / 25.99 / 29.61 / 59.53 | +1.4% | 1,080 → 1,080 | 1,080 |

</details>

**Heavy overdraw.** The [overdraw scenes](OPAQUE_RENDERING_23.md#identities)
use 690 measured frames per side per setting. The 1,152 fine meshes
became six colour calls with the same 2,304 triangles and no prepass.
On VK at 1080p this barely changed the median. The repeated layers
kept both instanced colour calls and both depth draws. They serve as
a control for preserving the existing prepass.

<details>
<summary>Overlapping panel comparisons</summary>

| View | Individual | Grouped | p50 Δ | Over 16.67 ms | Over 8.33 ms after |
| --- | ---: | ---: | ---: | ---: | ---: |
| Fine GL 720 | 19.13 / 22.29 / 23.67 / 33.37 | 13.13 / 13.83 / 14.95 / 18.91 | -31.4% | 690 → 9 | 690 |
| Fine GL 1080 | 19.92 / 21.87 / 24.89 / 39.27 | 13.24 / 14.41 / 15.63 / 21.42 | -33.5% | 690 → 4 | 690 |
| Fine VK 720 | 7.66 / 8.32 / 9.58 / 11.77 | 5.50 / 5.56 / 5.68 / 6.89 | -28.1% | 0 → 0 | 0 |
| Fine VK 1080 | 7.38 / 8.42 / 8.96 / 10.83 | 7.29 / 7.56 / 7.79 / 9.12 | -1.1% | 0 → 0 | 4 |
| Layers GL 720 | 0.65 / 1.08 / 1.16 / 1.35 | 0.65 / 1.01 / 1.15 / 1.18 | -1.1% | 0 → 0 | 0 |
| Layers GL 1080 | 1.24 / 1.79 / 1.81 / 1.87 | 1.18 / 1.79 / 1.81 / 1.93 | -4.6% | 0 → 0 | 0 |
| Layers VK 720 | 0.62 / 0.68 / 0.88 / 1.05 | 0.61 / 0.64 / 0.89 / 1.06 | -0.5% | 0 → 0 | 0 |
| Layers VK 1080 | 1.08 / 1.67 / 1.69 / 1.81 | 1.08 / 1.65 / 1.67 / 1.73 | +0.1% | 0 → 0 | 0 |

</details>

### Remaining slow frames

The 22 aerial misses include a six-frame run on GL 1080p. The worst
window there was 11.88 / 19.57 / 23.74 / 22.40 / 21.05 ms around frame
1,301. On VK 720p a three-frame run at 1,321 reached 19.69 / 18.78 /
18.16 ms. VK 1080p peaked at 22.74 ms between 13.59 and 16.50 ms.
The 720p GL miss was isolated at 17.35 ms. The flight still exceeds
8.33 ms on most frames. Neither a locked 60 nor a sustained 120 FPS
is established.

Freight went from five misses in 5,172 timed frames to zero. In the
matched game controls the long market frames remain visible. The
1080p VK turn began with 59.53 / 24.61 / 24.00 ms in the slowest of
the first three runs. At 720p on GL the higher spike came later, around
frame 419 at 25.90 / 26.37 / 50.32 / 42.25 / 36.61 ms.

<details>
<summary>Startup and memory for each player route</summary>

First frame is the median wall time from launch to the first observed
presentation across three processes. RSS is the largest per-process high
water mark. Startup polling has about 50 ms resolution. Framebuffer
memory is the peak process sample seen by `nvidia-smi pmon` at one-second
intervals and can miss brief peaks.
These figures cover startup and all views of a route.

| View | First frame in s | Max RSS MiB | Sampled GPU MiB |
| --- | ---: | ---: | ---: |
| Greatfield GL 720 | 2.01 → 1.96 | 449 → 420.30 | 139 → 138 |
| Greatfield GL 1080 | 2.01 → 1.96 | 450.70 → 420.20 | 153 → 152 |
| Greatfield VK 720 | 1.81 → 1.71 | 423.80 → 418.70 | 164 → 164 |
| Greatfield VK 1080 | 1.81 → 1.71 | 423.40 → 418.90 | 178 → 178 |
| Freight GL 720 | 0.85 → 0.85 | 228.80 → 222.80 | 100 → 99 |
| Freight GL 1080 | 0.85 → 0.85 | 227.90 → 222.90 | 114 → 113 |
| Freight VK 720 | 0.65 → 0.65 | 253.70 → 253 | 140 → 140 |
| Freight VK 1080 | 0.65 → 0.65 | 254.70 → 258.30 | 154 → 154 |
| Carnage GL 720 | 4.31 → 4.36 | 1004 → 999.80 | 490 → 490 |
| Carnage GL 1080 | 4.31 → 4.36 | 1000.10 → 1014.30 | 532 → 532 |
| Carnage VK 720 | 4.21 → 4.16 | 1178.10 → 1170.20 | 440 → 464 |
| Carnage VK 1080 | 4.21 → 4.16 | 1169.80 → 1178.20 | 495 → 471 |
| Millbrook GL 720 | 4.27 → 4.26 | 765.50 → 768 | 572 → 574 |
| Millbrook GL 1080 | 4.36 → 4.26 | 772.30 → 769.50 | 623 → 623 |
| Millbrook VK 720 | 4.06 → 4.06 | 925.50 → 921.90 | 457 → 457 |
| Millbrook VK 1080 | 4.11 → 4.11 | 923.60 → 917.70 | 569 → 569 |

</details>

## Live application checks

### Greatfield with the normal frame clock

One additional pair per setting used the visible application loop and
asynchronous preparation. The startup screen finished before simulation.
The benchmark waited for resources to settle and at least two seconds of
warm-up, then held G for a ten-second flight. The sample includes the
view change. No background frames, resource failures, capped simulation or
lost simulation time occurred. The camera advances with wall time, so
these runs check real pacing separately from the matched ticks above.

| View | Individual | Grouped | Frames | Over 16.67 ms | Fixed steps |
| --- | ---: | ---: | ---: | ---: | ---: |
| GL 720 | 45.26 / 53.65 / 58.71 / 63.03 | 12.14 / 13.27 / 14.84 / 17.02 | 218 → 824 | 218 → 2 | 600 → 601 |
| GL 1080 | 44.37 / 47.33 / 49.62 / 54.56 | 12.68 / 13.92 / 15.92 / 18.18 | 224 → 782 | 224 → 1 | 599 → 600 |
| VK 720 | 20.43 / 22.71 / 25.33 / 29.29 | 10.10 / 11.35 / 13.84 / 23.58 | 482 → 975 | 482 → 5 | 600 → 600 |
| VK 1080 | 20.42 / 22.92 / 25.15 / 28.93 | 10.22 / 10.88 / 12.37 / 21.24 | 484 → 974 | 484 → 3 | 600 → 600 |

Peak RSS here includes preparation. GPU memory covers the desktop too.

| View | Preparation in s | Peak RSS MiB | Device MiB |
| --- | ---: | ---: | ---: |
| GL 720 | 8.92 → 8.48 | 415 → 396 | 551 → 542 |
| GL 1080 | 8.77 → 8.48 | 779 → 404 | 542 → 542 |
| VK 720 | 8.46 → 8.31 | 452 → 473 | 565 → 558 |
| VK 1080 | 8.58 → 8.26 | 452 → 452 | 558 → 560 |

All 1,408 individual frames were over 16.67 ms. With grouping, 11 of
3,555 exceeded it. The GL 1080p maximum came on the switch to the high
view (18.18 / 15.83 / 13.83 ms). VK 720p had the largest grouped spike
(18.94 / 14.81 / 23.58 / 16.31 / 11.35 ms). Memory readings are from
one process per setting, including a high GL 1080p reference reading.
They do not establish a repeatable memory saving.

### Combined gameplay

The ordinary whole-engine matrix compared the earlier `2879b6ff` binary
with `3a0da351`. This comparison includes the queue change. Each side had
three unprofiled, 25-second GL samples per size after two seconds of warm-up.
Late in the run, the scene had all 32 actors supported and 5,000 live GPU particles.
No lost simulation time, inactive samples, script faults or resource failures
were recorded. Each run advanced 1,500 or 1,501 fixed ticks.

| Size | Earlier build | Current build | p99 Δ | Current frames | Over 5 ms | Over 16.67 ms |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| 720p | 2.99 / 4.60 / 5.11 / 10.04 | 3.04 / 4.61 / 5.13 / 7.29 | +0.3% | 25,478 | 395 | 0 |
| 1080p | 4.14 / 6.23 / 7.41 / 10.01 | 4.11 / 6.60 / 7.87 / 15.26 | +6.1% | 18,312 | 4,631 | 0 |

Both passed the 10% relative p99 check. At 1080p, the three p99
measurements were 7.08 / 8.42 / 7.41 ms before and
7.87 / 8.20 / 7.51 ms after. The slowest frame was isolated in a sequence
of 3.84 / 4.40 / 15.26 / 1.66 / 5.86 ms. Peak RSS was 193 → 193 MiB
at 720p and 208 → 203 MiB at 1080p. Device memory including the desktop
peaked at 466 → 483 and 481 → 483 MiB respectively.

**Did the 1080p slowdown repeat?** Three more GL pairs at 1080p used
the same executable with grouping off and on. The intervals were
4.10 / 6.48 / 7.80 / 10.00 ms and 4.03 / 5.99 / 7.02 / 9.35 ms.
None of the 37,828 frames missed 16.67 ms. A separate 1,500-frame
fixed-step replay with the same scene confirmed 205 camera calls per
steady frame, zero grouped commands and identical counters. The earlier
p99 rise did not repeat. This workload cannot demonstrate a speedup
from grouped submission.

## Scope of verification

The measured binaries came from the clean Experimental revision below,
with the repository's existing 2.2 version metadata. This is 2.3
development evidence. Automated desktop renderer and resource tests
covered modern GL, the Vulkan bridge with validation, portable GL,
queue keys, pass state, streaming, resource lifetime and shadow reuse.
The tests ran against the implementation before commit. Source file
hashes were checked before the clean rebuild for the player measurements.

Android ARM64 and x86-64 and WebAssembly received syntax checks for
the affected portable units. They retain individual draws. No phone,
browser, other desktop GPU or human play session was measured. Keep
the method for eligible meshes. To address remaining city cost, profile
the surviving per-object camera setup on the same flight. The market
is a different bottleneck and needs a separate experiment.

The [compiled SDK regression job](https://github.com/SuperReaper1999/Project-Judas/actions/runs/50033942903)
first timed out on Willow Town at the 120-second limit. The same local
test passed in 94.59 seconds. The unchanged retry passed 217/217,
including Willow Town in 103.39 seconds. The timeout, fixtures and
expected results stayed unchanged.

## Reproducing the independent test

Use an empty output directory and a clean native Release build of the
same revision for `JUDAS_BUILD`. From the source root on Linux, set
`JUDAS_BUILD` to its absolute directory. The generator needs no private
assets. The resulting project can also be opened in the editor.

```sh
set -eu
mkdir -p "$PWD/.cache"
out=$(mktemp -d "$PWD/.cache/terminal-test.XXXXXX")
python3 -B tools/workspace_storage.py run -- \
  python3 -B tools/benchmarks/prepare_distant_groups.py --out "$out/project"
python3 -B tools/workspace_storage.py run -- env JUDAS_ENGINE_ROOT="$PWD" \
  "$JUDAS_BUILD/judas_export" "$out/project/Freight.judasproj" "$out/game"
api=vulkan
height=1080
width=$((height * 16 / 9))
route="$out/project/$height.txt"
for mode in 0 1 1 0 0 1
do
  log=$(mktemp "$out/$api-$height-$mode.XXXXXX")
  python3 -B tools/workspace_storage.py run -- env \
    SDL_VIDEODRIVER=x11 SDL_AUDIODRIVER=dummy __GL_SYNC_TO_VBLANK=0 \
    JUDAS_GRAPHICS="$api" JUDAS_WINDOW_SIZE="${width}x${height}" \
    JUDAS_SHADOWS=1 JUDAS_PROFILE=0 \
    JUDAS_TEST_SCRIPT="$route" JUDAS_DISTANT_GROUPS="$mode" \
    "$out/game/judas" >"$log.stdout" 2>"$log"
done
```

Repeat with `opengl` and at `height=720`. In the [present rows](TEST_HARNESS.md),
compare `intervalMs` for the same frame numbers. Check `distantCommands`,
`distantGroups` and `distantTriangles`. To recover individual camera calls,
add `distantCommands - distantGroups` to `cameraDraws`. Triangle counts
already include the commands. Leave depth, visibility and shadow counters
untouched. Verify the actual drawable, step count and uncapped interval.
Use a separate route with `SCREENSHOT` for images. For the exact route
digests below, repeat the last `EXPECT_VIEWPORT` line once. The duplicate
assertion only checks the drawable a second time.

### Build and input identities

SHA-256 unless marked Git. The
[previous workload record](OPAQUE_RENDERING_23.md#identities)
gives the unchanged Greatfield, Carnage and Millbrook inputs and camera
routes, both panel routes and the combined reference executable. The
private assets stay local.

| Input or binary | Digest |
| --- | ---: |
| Experimental Git | `3a0da3513d0545a23c2c43d74f5b522cf8cf4da9` |
| Earlier Git | `2879b6ff166a64d1d9f0ab8a5684ad992dba45e0` |
| Desktop CLI | `be11bd6519ec84a2ca019464b68c27d8e76cd417d51fcc8d7a3c723c0a9296a7` |
| Editor | `b5ac40fe8d85ba9970a93da34fd5659f13255d9e871bb264e692b82ecbd281ca` |
| Exporter | `98d778b5cc605ebd81c749002f354d3726f8368b5bb6d531ebba8b07cd868417` |
| Application benchmark | `984c5f7b64854cc06d1fb719cddd0eeaea7e94f2f2e32ac95d72b76e672b6ddb` |
| Greatfield player | `8cb54dec8a2114774e2ae0af16bdc3e3a8f8095bedfa564729ac3ceb548b2fc4` |
| Freight player | `90e3d01000a0d2d1587f5de366832231f770a9470476bfb165281bf591292f70` |
| Freight inputs | `0d0b06069f46b2b5a37b595d8e9c65973fa758d528257a7d760fda2288954fb8` |
| Fine inputs | `1e7bc855cc4a11ffe25fdb29341cffcf684c67734ea31f06122d74047f7cdcbd` |
| Layers inputs | `a4d77d485fa68ffc7951777072ed653621383c0a43b4fd9918ca919eeacc17e6` |
| Freight route 720 | `9b56bf0381945046dbf4e07e114b63e297d60fa82fac45f56bb688874f294443` |
| Freight route 1080 | `5f3d28ded4f7855758dc3a5786c9763c2cddcabdf2ac545f3939bda9ba3e1e0e` |
| Combined project | `e45a62984282f67b0359e60e2f5981abf2cd4bbcca287738b979e06649f50305` |
| Combined workload | `6afdf83fd476915be3239028c70f8c4bb93494251951e874e62298b6f6086eb1` |
| Queue diagnostic CLI | `f09beab27789f3853a90d4194dc1952f7a7ce813865b2941fa163c11980c5d09` |

The input hashes cover the sorted JSON mapping of relative paths to
file hashes. Camera route hashes replace screenshot directories with
`OUTPUT`. Local capture logs, trace slices and the offline visual comparison
are in `.cache/alpha23/group` in the measurement workspace.
