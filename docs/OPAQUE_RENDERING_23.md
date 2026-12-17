# Opaque mesh rendering at 720p and 1080p

Experimental `2879b6ff`, 17 December 2026. **Keep the shader for fully opaque
meshes and the size filter for extra depth draws.** Median frame time fell
8–13% on the Carnage drive. Greatfield's aerial median dropped by
32–41%, although every aerial frame still missed 60 FPS. The Millbrook
walk had no reliable whole-frame gain. The main costs were a longer cold
GL start and a slower GL 1080p walk in the main three pairs.

[Final game comparisons](#both-changes-in-the-player) ·
[CPU and GPU timings](#where-the-time-went) ·
[Checks and limits](#checks-and-limits) ·
[Reproduction](#reproduction-notes)

## What ran

- Linux 7.0.0-48, Ryzen 5 5600, 16 GB, GTX 970 4 GB, NVIDIA 580.196.07,
  GCC 15.2 Release. GL means OpenGL 4.6 and VK means Judas's Vulkan bridge.
  Desktop modern policy, shadows and batching enabled, default quality.
  The separate experimental native Vulkan mesh path was outside this test.
- [Scripted player](TEST_HARNESS.md) on SDL X11 under Wayland. Hidden
  windows drew real frames at 1280×720 or 1920×1080, with blocking loads,
  swap interval zero, no cap, dummy audio, `PRESENT_ALL` and one 1/60 s
  simulation step per frame. No clipped input time or discarded simulation
  backlog in the measured windows. Storage monitoring, per-frame logging
  and 1 Hz GPU process sampling were enabled on both sides.
- Intervals between swap returns in ms. Timing columns list **p50 / p95 /
  p99 / maximum**. Percentiles are medians of individual process percentiles
  (nearest rank). Maxima and missed budgets span every repeat. Short replays
  describe those particular events. Only the longer runs have at least
  1,000 samples per process and view. Startup, screenshots, traces and
  Editor Play are outside the measured intervals.
- Compare each frame's actual viewport, steps, visibility, draws, triangles,
  mesh LOD choices, terrain grids, edge strides, fades and shadow work.
  The hash counters supplement draw counts and image checks. When the
  depth policy changes, subtract **only** its counted draws and triangles
  from the totals. Keep the rest of the camera and shadow work identical.

## First experiment · no discard on fully opaque meshes

Same diagnostic executable, same depth prepass, three pairs, alternating
order. Carnage used the tank and simplified shadows on Breakwater, garage
selection at 22, throttle from 100, impact input at 210 and one Deck 8057
release. The drive covers frames 100–419. Millbrook used a disposable
market checkpoint with the resident scripts, restore at 40, turn at 131,
then W and S for 180 frames each. The walk includes the turn at 131 and
ends at 490. Original projects and player saves stayed separate.

| View | Before | After | Median Δ |
| --- | ---: | ---: | ---: |
| Drive GL 720 | 9.68 / 9.99 / 10.36 / 10.59 | 8.85 / 9.13 / 9.29 / 9.64 | -8.5% |
| Drive GL 1080 | 12.12 / 13.02 / 13.32 / 13.54 | 10.53 / 11.14 / 11.57 / 11.78 | -13.1% |
| Drive VK 720 | 8.91 / 9.23 / 9.32 / 9.48 | 8.22 / 8.51 / 8.60 / 9.09 | -7.8% |
| Drive VK 1080 | 10.95 / 11.81 / 12.14 / 12.52 | 9.86 / 10.29 / 10.66 / 10.95 | -10.0% |
| Walk GL 720 | 24.94 / 28.31 / 31.47 / 47.31 | 25.13 / 29.25 / 31.93 / 51.51 | +0.8% |
| Walk GL 1080 | 25.26 / 30.61 / 34.59 / 52.87 | 24.79 / 28.31 / 32.95 / 51.47 | -1.9% |
| Walk VK 720 | 22.80 / 26.22 / 29.23 / 53.73 | 22.62 / 25.51 / 28.05 / 53.22 | -0.8% |
| Walk VK 1080 | 23.11 / 26.54 / 28.62 / 59.88 | 22.80 / 25.93 / 27.42 / 59.85 | -1.4% |

Carnage had 141 eligible colour draws per frame and 28 repeated depth
draws. Camera and shadow geometry matched across sizes. Millbrook had
378 eligible draws on average, including a workload with mixed opaque and
masked tree primitives. There was no dense depth pass there. Overall walk
medians changed by −1.9% to +0.8%, despite less GPU time in the opaque pass.

### Separate 90-frame traces

Median ms. CPU submission includes world culling and depth submission.
GPU other opaque is the inclusive opaque interval less its depth child
**in each frame**, including terrain. These clocks overlap. GL timestamps
can also span gaps waiting for commands. Do not add columns to predict
a frame. The profiler used depth 6 with script instrumentation off.
Gameplay scripts still ran. The selected
records had complete GPU results attributed to the same source frame and
no increments in dropped or truncated records. Carnage covers frames
147–236, Millbrook 135–224 and the shorter Greatfield flight 334–423.

| Route | CPU submission | CPU depth | GPU depth | GPU other opaque |
| --- | ---: | ---: | ---: | ---: |
| Carnage GL 720 | 1.11 → 1.19 | 0.20 → 0.22 | 0.36 → 0.36 | 5.27 → 4.02 |
| Carnage GL 1080 | 1.07 → 1.23 | 0.19 → 0.22 | 0.49 → 0.49 | 7.34 → 5.84 |
| Carnage VK 720 | 0.80 → 0.80 | 0.15 → 0.15 | 0.27 → 0.39 | 4.37 → 3.74 |
| Carnage VK 1080 | 0.74 → 0.82 | 0.14 → 0.15 | 0.33 → 0.32 | 6.44 → 5.29 |
| Millbrook GL 720 | 4.28 → 4.30 | 0.00 → 0.00 | 0.00 → 0.00 | 5.67 → 5.13 |
| Millbrook GL 1080 | 4.38 → 4.32 | 0.00 → 0.00 | 0.00 → 0.00 | 8.37 → 7.20 |
| Millbrook VK 720 | 3.35 → 3.26 | 0.00 → 0.00 | 0.00 → 0.00 | 4.68 → 4.08 |
| Millbrook VK 1080 | 3.32 → 3.25 | 0.00 → 0.00 | 0.00 → 0.00 | 6.60 → 6.15 |

**Why the two Millbrook sizes need a control.** Out of 191 multi-level
meshes, an average 167 used reduced detail at 720p against 126 at 1080p.
Terrain grids increased from 51 to 60. Colour work rose from about
788 draws and 983,887 triangles to 797 and 1,006,715. For a diagnostic
at 1080p we held mesh and terrain selection at 720p and kept the actual
drawable at 1920×1080. Over 109 walk frames all compared work counters
matched the 720p control except the dimensions. GPU opaque medians on GL
were 5.67 ms at 720p, 8.33 ms at 1080p with that control and 8.37 ms at
normal 1080p. VK measured 4.68, 6.52 and 6.60 ms respectively. The larger
output accounted for most of the GPU increase in this view. The control
was confined to the diagnostic player.

## Second experiment · one-instance depth draws

The Greatfield replay used four WMP tiles and 6,846 individually submitted
meshes. Hold the general shader fixed and omit every one-instance depth
draw. Three pairs, switch to the 845 m aerial view at frame 260, measure
308–517. This earlier switch shows more buildings than the long export
below. Camera work fell from 12,389 to 6,232 draws, all 6,157 removed draws
coming from the prepass. Visible and shadow work matched. The unique panel
control covers the screen eight times back to front with 432 separate
meshes and the same total of 864 colour triangles at both sizes.

| View | Before | After | Median Δ |
| --- | ---: | ---: | ---: |
| Aerial GL 720 | 81.35 / 86.41 / 89.41 / 100.35 | 46.19 / 49.60 / 52.36 / 55.74 | -43.2% |
| Aerial GL 1080 | 81.68 / 87.32 / 89.24 / 109.64 | 47.14 / 50.77 / 53.21 / 64.32 | -42.3% |
| Aerial VK 720 | 35.01 / 37.96 / 40.24 / 47.97 | 22.79 / 25.02 / 26.12 / 39.05 | -34.9% |
| Aerial VK 1080 | 34.96 / 38.28 / 40.54 / 44.63 | 22.86 / 24.56 / 25.41 / 28.83 | -34.6% |
| Unique GL 720 | 4.90 / 5.74 / 6.66 / 8.38 | 3.77 / 4.56 / 5.44 / 7.16 | -23.0% |
| Unique GL 1080 | 9.02 / 9.18 / 9.54 / 10.07 | 7.97 / 8.19 / 8.56 / 8.99 | -11.7% |
| Unique VK 720 | 2.20 / 2.26 / 2.71 / 3.97 | 2.48 / 3.03 / 3.19 / 3.91 | +12.9% |
| Unique VK 1080 | 2.18 / 2.27 / 3.16 / 3.88 | 5.60 / 6.00 / 6.08 / 6.61 | +156.3% |

| Route | CPU submission | CPU depth | GPU depth | GPU other opaque |
| --- | ---: | ---: | ---: | ---: |
| Greatfield GL 720 | 79.09 → 46.54 | 33.70 → 0.03 | 33.72 → 0.00 | 34.00 → 34.49 |
| Greatfield GL 1080 | 79.52 → 44.52 | 33.72 → 0.03 | 33.64 → 0.00 | 34.09 → 33.67 |
| Greatfield VK 720 | 32.95 → 20.53 | 11.32 → 0.03 | 3.39 → 0.00 | 4.09 → 4.83 |
| Greatfield VK 1080 | 33.24 → 20.81 | 11.41 → 0.03 | 3.45 → 0.00 | 4.32 → 4.14 |
| Distinct GL 720 | 4.64 → 2.33 | 2.13 → 0.00 | 1.37 → 0.00 | 3.83 → 3.52 |
| Distinct GL 1080 | 4.66 → 2.97 | 2.28 → 0.00 | 0.97 → 0.00 | 7.89 → 7.85 |
| Distinct VK 720 | 1.64 → 0.94 | 0.73 → 0.00 | 0.19 → 0.00 | 0.46 → 2.10 |
| Distinct VK 1080 | 1.60 → 1.20 | 0.71 → 0.00 | 0.37 → 0.00 | 0.75 → 5.26 |

Omitting every singleton regressed the unique panel test on Vulkan.
With the new opaque shader enabled, removing the entire prepass on the
equivalent **two repeated batches** also regressed both sizes and both APIs.
The next table shows two pairs with that shader held fixed. Shared has two
216-instance batches. Medium has 768 one-instance batches. Removing their
depth draws helps Medium at 720p but hurts VK at 1080p.

| View | Before | After | Median Δ |
| --- | ---: | ---: | ---: |
| Shared GL 720 | 0.63 / 1.10 / 1.20 / 1.32 | 1.75 / 2.36 / 2.45 / 2.61 | +177.6% |
| Shared GL 1080 | 1.16 / 1.84 / 1.92 / 1.93 | 3.83 / 4.38 / 4.44 / 4.75 | +231.3% |
| Shared VK 720 | 0.61 / 0.63 / 0.84 / 0.92 | 1.36 / 2.17 / 2.20 / 2.27 | +122.9% |
| Shared VK 1080 | 0.98 / 1.76 / 1.83 / 1.91 | 3.24 / 3.79 / 3.92 / 4.06 | +232.0% |


| View | Before | After | Median Δ |
| --- | ---: | ---: | ---: |
| Medium GL 720 | 8.73 / 9.54 / 11.65 / 14.01 | 5.07 / 5.50 / 7.85 / 10.27 | -41.9% |
| Medium GL 1080 | 8.91 / 9.67 / 12.18 / 14.29 | 8.26 / 8.49 / 9.31 / 12.21 | -7.3% |
| Medium VK 720 | 3.98 / 4.56 / 5.17 / 5.71 | 2.64 / 3.07 / 3.79 / 5.18 | -33.6% |
| Medium VK 1080 | 3.92 / 4.10 / 5.05 / 5.73 | 5.46 / 5.97 / 6.09 / 6.68 | +39.0% |
| Fine GL 720 | 25.06 / 26.55 / 28.55 / 49.74 | 19.70 / 21.56 / 23.97 / 26.44 | -21.4% |
| Fine GL 1080 | 25.23 / 27.84 / 28.97 / 31.55 | 19.57 / 20.29 / 21.49 / 23.16 | -22.4% |
| Fine VK 720 | 10.06 / 10.70 / 11.72 / 12.28 | 8.20 / 8.80 / 9.14 / 9.87 | -18.5% |
| Fine VK 1080 | 10.14 / 10.70 / 10.99 / 11.83 | 7.88 / 8.25 / 8.57 / 9.17 | -22.4% |

Keep the existing cheap-mesh and render-state requirements. Retain repeated
batches, unknown bounds and bounds crossing the eye. Skip only individual
draws with a projected area estimate below **16,384 pixels**. The fine
panels still benefited at about 14,700 pixels per panel. The unique case
started to lose on VK around 17,500 pixels. This threshold is a heuristic
from this machine. It preserves colour submission order and never removes
geometry from a shadow pass. Neither grouping nor occlusion was enabled.

## Both changes in the player

The game rows compare the pre-change renderer with added counters
to the committed renderer. The launched project copies used their ordinary
`Play.sh` and `Play Game.sh` with pinned binaries.
The 50 frames around the deck release (210–259) are part of the drive.
Millbrook includes the initial camera turn.
Greatfield compares the **same standalone export** with both switches off
and then default, alternating which launches first. It switches at frame
1,050, with 48 warm-up frames per view, then 1,000 samples and two excluded
frames for capture and settling. Three pairs give 960 drive frames, 150
release frames, 1,080 walk frames and 3,000 per Greatfield view on each side.

| View | Before | After | Median Δ | Over 8.33 / 16.67 after |
| --- | ---: | ---: | ---: | ---: |
| Drive GL 720 | 9.68 / 9.99 / 10.29 / 10.81 | 8.85 / 9.12 / 9.30 / 9.42 | -8.5% | 854 / 0 |
| Drive GL 1080 | 12.13 / 13.07 / 13.36 / 13.51 | 10.61 / 11.23 / 11.57 / 11.85 | -12.5% | 960 / 0 |
| Drive VK 720 | 8.93 / 9.22 / 9.42 / 10.33 | 8.19 / 8.50 / 8.61 / 9.78 | -8.3% | 263 / 0 |
| Drive VK 1080 | 10.97 / 11.75 / 12.21 / 12.45 | 9.81 / 10.30 / 10.63 / 11.17 | -10.5% | 960 / 0 |
| Release GL 720 | 9.73 / 10.08 / 10.29 / 10.51 | 8.89 / 9.20 / 9.39 / 9.42 | -8.7% | 135 / 0 |
| Release GL 1080 | 12.23 / 13.24 / 13.35 / 13.51 | 10.75 / 11.32 / 11.61 / 11.62 | -12.1% | 150 / 0 |
| Release VK 720 | 8.96 / 9.34 / 9.46 / 9.92 | 8.29 / 8.56 / 8.63 / 9.78 | -7.5% | 55 / 0 |
| Release VK 1080 | 11.28 / 12.15 / 12.42 / 12.45 | 9.93 / 10.40 / 10.43 / 11.17 | -12.0% | 150 / 0 |
| Walk GL 720 | 24.98 / 28.47 / 31.41 / 48.65 | 24.74 / 27.82 / 29.81 / 44.61 | -1.0% | 1,080 / 1,080 |
| Walk GL 1080 | 24.90 / 29.24 / 34.38 / 50.96 | 26.10 / 30.70 / 36.93 / 52.79 | +4.8% | 1,080 / 1,080 |
| Walk VK 720 | 22.73 / 25.79 / 30.81 / 53.63 | 22.58 / 25.92 / 32.69 / 54.15 | -0.6% | 1,080 / 1,080 |
| Walk VK 1080 | 23.42 / 26.58 / 31.53 / 62.10 | 23.21 / 26.54 / 29.71 / 58.53 | -0.9% | 1,080 / 1,080 |

| View | Before | After | Median Δ | Over 8.33 / 16.67 after |
| --- | ---: | ---: | ---: | ---: |
| Street GL 720 | 15.76 / 17.77 / 18.98 / 34.08 | 12.73 / 14.65 / 15.93 / 21.42 | -19.2% | 3,000 / 29 |
| Street GL 1080 | 16.03 / 18.32 / 19.81 / 30.19 | 12.73 / 14.27 / 16.15 / 23.17 | -20.6% | 3,000 / 10 |
| Street VK 720 | 7.33 / 8.45 / 9.77 / 12.39 | 6.08 / 7.12 / 8.05 / 11.19 | -17.1% | 21 / 0 |
| Street VK 1080 | 7.36 / 8.31 / 9.16 / 9.91 | 6.17 / 7.00 / 7.95 / 9.50 | -16.2% | 11 / 0 |
| Aerial GL 720 | 67.96 / 72.53 / 73.97 / 102.65 | 40.24 / 43.90 / 46.32 / 76.59 | -40.8% | 3,000 / 3,000 |
| Aerial GL 1080 | 68.29 / 73.29 / 75.22 / 90.20 | 40.57 / 43.56 / 44.93 / 72.73 | -40.6% | 3,000 / 3,000 |
| Aerial VK 720 | 27.96 / 30.38 / 32.36 / 48.99 | 19.06 / 21.58 / 23.36 / 36.08 | -31.8% | 3,000 / 3,000 |
| Aerial VK 1080 | 27.61 / 30.17 / 31.90 / 47.24 | 18.80 / 20.44 / 21.67 / 30.56 | -31.9% | 3,000 / 3,000 |

**Keep both changes with the size filter.** The shader cut the Carnage
drive median by 8–13% without removing depth work on the drive. All 3,840
candidate drive frames stayed below 16.67 ms. VK 720p came close to the
120 FPS target but still missed 8.33 ms on 263 of 960 frames.

The Greatfield street view now fits 16.67 ms at p99 on GL and 8.33 ms at
p99 on VK. All eight Greatfield size, API and view comparisons passed
the repository's relative p99 check. The aerial median improved 32–41%,
yet **every** timed aerial frame still exceeded 16.67 ms. Reducing
individual submissions is the next aerial priority. This checkpoint
makes no grouping or occlusion changes.

### Follow-up on the two slower Millbrook tails

The first three pairs gave a slower GL 1080p median and p99, and a slower
VK 720p p99. Keep those results. A further 36 launches covered all six
orders of the starting renderer, committed binary with both switches off
and that same binary at defaults. Each group used the same walk, all 502
frames matched, and the 360 measured frames had no dense depth draws.
Medians of the six process percentiles follow in ms (p50 / p95 / p99).

| Millbrook | Starting renderer | New build, switches off | New build, default |
| --- | ---: | ---: | ---: |
| GL 1080 | 24.90 / 28.49 / 35.02 | 25.43 / 29.77 / 34.25 | 25.58 / 29.98 / 33.08 |
| VK 720 | 23.06 / 26.16 / 29.50 | 23.22 / 26.14 / 28.64 | 23.17 / 26.18 / 29.13 |

On GL, the median within-pair difference in p50 was +0.19 ms against the
starting binary and +0.05 ms against the same binary with both switches off.
The new build still lost some ground at p50 and p95 against the original.
All six GL p99 comparisons improved against either control. On VK the
default was within 0.51% at p50 against either control and lost 0.49 ms
at p99 against its own switches-off control. No reliable whole-frame win
here. The fourth slowest sample sets p99 in this walk. In the three main
VK 720p pairs that sample occurred at six different frames. The camera
turn at 131 consistently dominated, with a median 53.06 → 53.18 ms.

### Work submitted

Rounded per-frame means. Colour means camera submissions less the extra
opaque depth pass. Solid counts only draws using the new program. The
remaining colour work includes objects that cannot use that program.
All paired LOD hashes, colour draws and triangles, shadow draws and
triangles and simulation steps matched frame by frame. Greatfield and the Carnage drive also
matched across sizes before depth filtering. In the long Greatfield
flight, colour submission averaged 5,453 draws and 327,175 triangles from
above. The candidate retained 118 depth draws at 720p and 214 at 1080p,
so the final aerial timings include slightly different prepass workloads.
There were no aerial shadow draws at this altitude with the tested camera.
The same project averaged 687 shadow draws per street frame.

| View | Colour draws | Colour triangles | Solid draws | Depth draws | Depth triangles | Shadow draws / triangles |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| Drive GL 720 | 141 | 1,129,063 | 141 | 28 → 28 | 84,580 → 84,580 | 101 / 3,119,721 |
| Drive GL 1080 | 141 | 1,129,063 | 141 | 28 → 28 | 84,580 → 84,580 | 101 / 3,119,721 |
| Drive VK 720 | 141 | 1,129,063 | 141 | 28 → 28 | 84,580 → 84,580 | 101 / 3,119,721 |
| Drive VK 1080 | 141 | 1,129,063 | 141 | 28 → 28 | 84,580 → 84,580 | 101 / 3,119,721 |
| Walk GL 720 | 788 | 983,887 | 378 | 0 → 0 | 0 → 0 | 2,776 / 3,541,279 |
| Walk GL 1080 | 797 | 1,006,715 | 378 | 0 → 0 | 0 → 0 | 2,782 / 3,544,440 |
| Walk VK 720 | 788 | 983,887 | 378 | 0 → 0 | 0 → 0 | 2,776 / 3,541,279 |
| Walk VK 1080 | 797 | 1,006,715 | 378 | 0 → 0 | 0 → 0 | 2,782 / 3,544,440 |

| View | Colour draws | Colour triangles | Solid draws | Depth draws | Depth triangles | Shadow draws / triangles |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| Street GL 720 | 835 | 68,467 | 835 | 822 → 126 | 40,615 → 32,717 | 687 / 71,022 |
| Street GL 1080 | 835 | 68,467 | 835 | 822 → 177 | 40,615 → 33,627 | 687 / 71,022 |
| Street VK 720 | 835 | 68,467 | 835 | 822 → 126 | 40,615 → 32,717 | 687 / 71,022 |
| Street VK 1080 | 835 | 68,467 | 835 | 822 → 177 | 40,615 → 33,627 | 687 / 71,022 |
| Aerial GL 720 | 5,453 | 327,175 | 5,453 | 5,388 → 118 | 198,740 → 50,488 | 0 / 0 |
| Aerial GL 1080 | 5,453 | 327,175 | 5,453 | 5,388 → 214 | 198,740 → 86,369 | 0 / 0 |
| Aerial VK 720 | 5,453 | 327,175 | 5,453 | 5,388 → 118 | 198,740 → 50,488 | 0 / 0 |
| Aerial VK 1080 | 5,453 | 327,175 | 5,453 | 5,388 → 214 | 198,740 → 86,369 | 0 / 0 |

### Where the time went

These compare the starting renderer and the committed renderer on the same
short trace routes as above. Greatfield's shorter flight is for attribution
only. Its submission counts differ from the longer export route.

| Route | CPU submission | CPU depth | GPU depth | GPU other opaque |
| --- | ---: | ---: | ---: | ---: |
| Carnage GL 720 | 1.20 → 1.06 | 0.22 → 0.19 | 0.36 → 0.36 | 5.33 → 4.04 |
| Carnage GL 1080 | 1.10 → 1.20 | 0.20 → 0.22 | 0.48 → 0.48 | 7.34 → 5.75 |
| Carnage VK 720 | 0.72 → 0.71 | 0.13 → 0.13 | 0.38 → 0.27 | 4.30 → 3.53 |
| Carnage VK 1080 | 0.73 → 0.75 | 0.13 → 0.14 | 0.33 → 0.33 | 6.40 → 4.89 |
| Millbrook GL 720 | 4.23 → 4.28 | 0.00 → 0.00 | 0.00 → 0.00 | 5.87 → 5.17 |
| Millbrook GL 1080 | 4.35 → 4.36 | 0.00 → 0.00 | 0.00 → 0.00 | 8.39 → 7.12 |
| Millbrook VK 720 | 3.39 → 3.26 | 0.00 → 0.00 | 0.00 → 0.00 | 4.66 → 4.20 |
| Millbrook VK 1080 | 3.33 → 3.27 | 0.00 → 0.00 | 0.00 → 0.00 | 6.52 → 6.14 |
| Greatfield GL 720 | 81.40 → 44.36 | 34.77 → 0.89 | 34.74 → 0.25 | 35.09 → 33.57 |
| Greatfield GL 1080 | 81.07 → 45.06 | 34.59 → 1.49 | 34.32 → 0.48 | 34.76 → 33.22 |
| Greatfield VK 720 | 33.01 → 19.72 | 11.20 → 0.46 | 3.39 → 0.13 | 4.01 → 3.71 |
| Greatfield VK 1080 | 32.98 → 20.72 | 11.09 → 0.65 | 3.46 → 0.24 | 4.25 → 4.64 |

**Carnage** spent 0.77–1.59 ms less on GPU opaque work outside depth.
**Greatfield** saved 12–37 ms of CPU submission in the short flight.
On VK at 1080p the remaining 20.72 ms of CPU submission alone exceeds the
60 FPS budget. The 4.64 ms GPU interval outside depth is slightly *higher*
than the original 4.25 ms. The win comes from fewer submissions.

**Millbrook** still spent 9.15–9.50 ms per fixed step and 6.08–7.50 ms on
CPU shadow submission in the profiled sections. Its biggest turn is outside
those steady sections. Checking the neighbouring trace events separately
showed the following.

- At the 1080p turn, frame 131, CPU culling and opaque submission rose from
  2.83 to 18.00 ms on GL and 2.14 to 30.95 ms on VK. The starting build also
  spiked to 17.70 and 32.16 ms. Instance submission accounted for only
  1.64 and 2.78 ms in the candidate. Next, split first-visible material and
  texture preparation from terrain setup and driver waits at that turn.
- At frame 197 the first 15 particles appeared. The candidate's CPU scope
  covering blends, particles and water reached 6.59 ms on GL and 13.48 ms
  on VK at 1080p. The starting build measured 7.45 and 13.56 ms. These
  observations identify where to measure next. They do not isolate the
  cost of an individual particle draw.

<details>
<summary>Profiled CPU and GPU times at p50 / p95 / p99</summary>

The profiler uses linear interpolation over 90 frames. Read the upper
percentiles as short samples. The whole-frame tables above use the
unprofiled runs and the repository's nearest-rank method.

| Route | Build | CPU submission | GPU depth | GPU other opaque |
| --- | ---: | ---: | ---: | ---: |
| Carnage GL 720 | before | 1.20 / 1.89 / 2.17 | 0.36 / 0.55 / 1.05 | 5.33 / 5.75 / 5.79 |
| Carnage GL 720 | after | 1.06 / 2.34 / 2.55 | 0.36 / 0.82 / 1.05 | 4.04 / 4.64 / 4.72 |
| Carnage GL 1080 | before | 1.10 / 2.38 / 2.56 | 0.48 / 0.76 / 1.31 | 7.34 / 7.89 / 7.91 |
| Carnage GL 1080 | after | 1.20 / 2.11 / 2.40 | 0.48 / 0.99 / 1.20 | 5.75 / 6.47 / 6.63 |
| Carnage VK 720 | before | 0.72 / 0.90 / 1.02 | 0.38 / 0.97 / 0.98 | 4.30 / 5.04 / 5.18 |
| Carnage VK 720 | after | 0.71 / 0.85 / 0.93 | 0.27 / 1.09 / 1.11 | 3.53 / 4.48 / 4.56 |
| Carnage VK 1080 | before | 0.73 / 0.87 / 1.38 | 0.33 / 1.01 / 1.03 | 6.40 / 7.03 / 7.29 |
| Carnage VK 1080 | after | 0.75 / 0.87 / 0.90 | 0.33 / 1.01 / 1.02 | 4.89 / 5.51 / 5.56 |
| Millbrook GL 720 | before | 4.23 / 4.68 / 4.85 | 0.00 / 0.00 / 0.00 | 5.87 / 6.52 / 7.20 |
| Millbrook GL 720 | after | 4.28 / 4.80 / 5.42 | 0.00 / 0.00 / 0.00 | 5.17 / 5.74 / 5.86 |
| Millbrook GL 1080 | before | 4.35 / 4.50 / 4.61 | 0.00 / 0.00 / 0.00 | 8.39 / 9.01 / 9.54 |
| Millbrook GL 1080 | after | 4.36 / 4.91 / 5.44 | 0.00 / 0.00 / 0.00 | 7.12 / 7.65 / 8.28 |
| Millbrook VK 720 | before | 3.39 / 3.96 / 4.04 | 0.00 / 0.00 / 0.00 | 4.66 / 5.42 / 5.62 |
| Millbrook VK 720 | after | 3.26 / 3.62 / 3.69 | 0.00 / 0.00 / 0.00 | 4.20 / 5.01 / 5.17 |
| Millbrook VK 1080 | before | 3.33 / 3.97 / 4.26 | 0.00 / 0.00 / 0.00 | 6.52 / 7.12 / 7.16 |
| Millbrook VK 1080 | after | 3.27 / 3.49 / 3.54 | 0.00 / 0.00 / 0.00 | 6.14 / 6.61 / 6.71 |
| Greatfield GL 720 | before | 81.40 / 87.73 / 88.12 | 34.74 / 37.11 / 37.73 | 35.09 / 38.69 / 39.45 |
| Greatfield GL 720 | after | 44.36 / 46.79 / 49.60 | 0.25 / 0.25 / 0.25 | 33.57 / 34.52 / 36.35 |
| Greatfield GL 1080 | before | 81.07 / 84.50 / 89.88 | 34.32 / 36.23 / 39.40 | 34.76 / 37.07 / 38.04 |
| Greatfield GL 1080 | after | 45.06 / 46.24 / 47.08 | 0.48 / 0.48 / 0.48 | 33.22 / 33.92 / 34.00 |
| Greatfield VK 720 | before | 33.01 / 34.52 / 35.23 | 3.39 / 4.32 / 4.44 | 4.01 / 4.87 / 4.90 |
| Greatfield VK 720 | after | 19.72 / 20.96 / 21.93 | 0.13 / 0.13 / 0.13 | 3.71 / 4.78 / 4.88 |
| Greatfield VK 1080 | before | 32.98 / 34.66 / 35.55 | 3.46 / 4.33 / 4.34 | 4.25 / 5.02 / 5.03 |
| Greatfield VK 1080 | after | 20.72 / 22.02 / 22.69 | 0.24 / 0.24 / 0.24 | 4.64 / 5.37 / 5.41 |

</details>

### Loading, memory and exceptions

An initial sequential GL link took 15.75 s from process start to the first
present on the small shared panel scene with empty caches, against 8.53 s
without the variant. Queuing both links with a [two-worker hint](https://registry.khronos.org/OpenGL/extensions/ARB/ARB_parallel_shader_compile.txt) on
supporting GL drivers reduced that penalty. Two fresh cache directories per
policy at 720p gave 9.93–10.29 s against 8.68 s. On this driver the second
start was still expensive. The third took 0.55 s against 0.30–0.35 s. Peak
RSS during cold link rose from 429 MiB to about 740 MiB.

On VK the first launch took 2.66–2.71 s against 2.56–2.61 s.
Subsequent launches took 0.35–0.40 s.
Other drivers may compile synchronously.

The following tables use peak host RSS and peak sampled per-process GPU
memory across the three runs on each side. The final column shows the
candidate's worst measured interval with up to two adjacent frames on
each side, clipped at the measurement boundaries.

| View | Peak RSS MiB | Peak sampled GPU MiB | Worst after | Neighbouring frames in ms |
| --- | ---: | ---: | ---: | ---: |
| Drive GL 720 | 998 → 998 | 505 → 490 | candidate3 at 227 | 9.18 · 9.18 · 9.42 · 9.29 · 9.13 |
| Drive GL 1080 | 997 → 998 | 547 → 532 | candidate2 at 366 | 10.26 · 10.18 · 11.85 · 10.41 · 10.52 |
| Drive VK 720 | 1,183 → 1,194 | 391 → 392 | candidate3 at 210 | 7.14 · 8.16 · 9.78 · 6.72 · 7.30 |
| Drive VK 1080 | 1,178 → 1,170 | 431 → 471 | candidate1 at 226 | 9.90 · 8.86 · 11.17 · 10.03 · 10.06 |
| Walk GL 720 | 758 → 756 | 575 → 555 | candidate1 at 131 | 44.61 · 29.14 · 29.05 |
| Walk GL 1080 | 766 → 766 | 635 → 623 | candidate1 at 131 | 52.79 · 33.65 · 35.09 |
| Walk VK 720 | 926 → 919 | 457 → 457 | candidate3 at 131 | 54.15 · 23.77 · 23.68 |
| Walk VK 1080 | 925 → 923 | 569 → 569 | candidate3 at 131 | 58.53 · 24.27 · 24.15 |

| View | Peak RSS MiB | Peak sampled GPU MiB | Worst after | Neighbouring frames in ms |
| --- | ---: | ---: | ---: | ---: |
| Street GL 720 | 447 → 450 | 138 → 139 | qfast2 at 345 | 16.37 · 18.41 · 21.42 · 10.73 · 12.95 |
| Street GL 1080 | 447 → 451 | 152 → 153 | qfast1 at 131 | 21.05 · 17.52 · 23.17 · 16.79 · 16.13 |
| Street VK 720 | 424 → 424 | 164 → 164 | qfast1 at 762 | 6.03 · 8.26 · 11.19 · 8.24 · 9.83 |
| Street VK 1080 | 424 → 424 | 178 → 178 | qfast1 at 908 | 8.86 · 7.60 · 9.50 · 8.64 · 7.82 |
| Aerial GL 720 | 447 → 450 | 138 → 139 | qfast1 at 1213 | 43.23 · 46.46 · 76.59 · 57.16 · 52.99 |
| Aerial GL 1080 | 447 → 451 | 152 → 153 | qfast3 at 1563 | 40.38 · 40.98 · 72.73 · 52.34 · 53.21 |
| Aerial VK 720 | 424 → 424 | 164 → 164 | qfast1 at 1174 | 22.19 · 24.81 · 36.08 · 35.45 · 27.72 |
| Aerial VK 1080 | 424 → 424 | 178 → 178 | qfast1 at 1639 | 20.74 · 20.31 · 30.56 · 22.05 · 22.80 |

A separate live OpenGL check used the [whole-engine matrix](WHOLE_ENGINE_PERFORMANCE.md)
with the previous tree-enabled binary at `f3b794ff`, three 25 s runs per
side, no frame cap or profiler. The final observations confirmed all 32
supported actors, 705–711 contacts and 5,000 live GPU particles. Every run stayed
active with no script fault, resource failure or lost simulation time.
GPU memory in this check is device-wide.

| Size | Reference | Candidate | Frames after | Over 8.33 / 16.67 after | RSS / GPU MiB after |
| --- | ---: | ---: | ---: | ---: | ---: |
| 720p | 3.10 / 4.54 / 5.02 / 7.53 | 3.01 / 4.55 / 4.98 / 7.80 | 25551 | 0 / 0 | 733 / 447 |
| 1080p | 4.32 / 7.00 / 8.05 / 10.02 | 4.21 / 6.77 / 7.90 / 9.70 | 18239 | 77 / 0 | 201 / 485 |

720p relative p99 -0.7% (pass). 1080p relative p99 -1.9% (pass). The aggressive 5 ms p99 goal is separate from this relative check.

The desktop shortened the initial 1080p window to 1920×998. Its six runs
are excluded. Both builds were rerun with `SDL_X11_FORCE_OVERRIDE_REDIRECT=1`
at 1080p. Every accepted run reported the intended drawable and produced
a screenshot at that size. Compare builds within a size. The window manager
policy differed between sizes, and this live scene runs against real time.

## Checks and limits

All 60 pairs of game screenshots were pixel-identical within the same
backend and resolution (89,856,000 RGBA pixel comparisons). This includes
16 Carnage, 12 Millbrook, eight short Greatfield and 24 long Greatfield
captures. The 20 panel comparisons with the final filter also matched on
the pre-commit build. The complete game script log streams matched for
each route, including the deck release and market restore.

With the comparison switches off, the current Greatfield export also matched
the earlier `f3b794ff` export on the common non-timing fields across
25,200 frames and on all 24 screenshots. The comparisons cover selected
frames and settings. Cross-API pixel equality was outside this check.

Greatfield entered and stopped Play through the actual editor toolbar on GL
and VK. The game rendered in both toolbar captures and advanced 17 and 16
simulation steps respectively, with no script diagnostics.
The project file, scene and script hashes stayed unchanged. The first
standalone export wrapper was interrupted during verification. A guarded
re-export completed with the same runtime hash. Compared with the earlier
standalone package, 13,727 of 13,729 files matched byte for byte. Only
`judas` and `BUILD_PROVENANCE.json` changed.

The committed build passed the renderer submission checks on GL (84),
portable GL (84) and VK (92), with no Vulkan validation messages. A
cache-disabled VK run showed two `OpKill` instructions in the general
fragment stage, zero in the solid stage and two in the shadow stage. The
panel generator reproduced all five inputs and both camera scripts and
refused to overwrite them. The metrics (13) and CMake organisation (28)
checks passed.

The wider local selection covered 20 test names in 43 runs, with **41
green gates and two exceptions**.

- On VK, `renderer-view-uniforms` passed 43 of 45 assertions. The same
  two `gl_Position` transform feedback checks failed on the starting
  renderer at `c63442d5`. GL passed all 45. A separate diagnostic capturing
  the same value through a named output passed 45/45 on both. The original
  test and the bridge's handling of built-in capture remain unchanged.
- The CPU-only `lighting-exposure` passed all 22 checks and returned zero.
  Including it under the Vulkan profile also required a validated device.
  This test creates none, so that invocation failed its device gate.

These are automated Linux checks on one GPU. They do not qualify mobile,
browser, a separate native Vulkan path, other drivers or human play.

## Reproduction notes

See the [renderer switches](RENDERER_V2.md) and [storage guard](WORKSPACE_STORAGE.md).
Use the same route, viewport, API, shadow policy and settings for each pair.
For the shader comparison set `JUDAS_FILTER_SINGLE_DEPTH=0` on both sides
and `JUDAS_SOLID_MESH=0` only on the reference. For the proposed depth policy,
keep the new shader on and compare `JUDAS_FILTER_SINGLE_DEPTH=0` with the
default. The omit-all, omit-every-singleton and held-LOD probes were local
experiments. They are absent from the committed controls.

Carnage, Millbrook and the original WMP assets are local. The high
overdraw controls need no private assets. Generate them into a fresh
directory, then run each project at both viewport sizes on each available
API. Sample frames 48–277. This example assumes the binary path in
`$PLAYER` points to the built player and runs on a desktop with a display.

```bash
out="$PWD/.cache/opaque-panels"
python3 -B tools/workspace_storage.py run -- python3 -B tools/benchmarks/prepare_opaque_depth.py --out "$out"
python3 -B tools/workspace_storage.py run -- env JUDAS_GRAPHICS=vulkan JUDAS_WINDOW_SIZE=1280x720 \
  JUDAS_TEST_SCRIPT="$out/720.txt" JUDAS_SHADOWS=1 "$PLAYER" "$out/mid/mid.judasproj"
```

At both sizes the two shared draws, 432 unique draws and 288 wide draws
should each keep their prepass. The 1,152 fine panels should omit it at both
sizes. For `mid`, expect zero additional depth draws at 720p and 768 at
1080p. All of the corresponding colour draws must remain. The committed player passed all 60 paired controls
(27,600 sampled frames across both sides). Median time improved by 19–23%
on the fine panels and 33–43% on the 720p medium panels. Where no depth
draw was removed, p50 varied by −0.7% to +3.2% (up to +0.12 ms).
The GL 1080p unique panels had a higher p99, 6.15 → 6.63 ms.

<details>
<summary>Retain every depth draw versus the final filter, three pairs per view</summary>

| View | Before | After | Median Δ |
| --- | ---: | ---: | ---: |
| Shared GL 720 | 0.64 / 1.10 / 1.16 / 1.24 | 0.64 / 1.08 / 1.16 / 1.20 | +0.8% |
| Shared GL 1080 | 1.25 / 1.79 / 1.81 / 1.85 | 1.24 / 1.79 / 1.83 / 1.94 | -0.3% |
| Shared VK 720 | 0.61 / 0.76 / 0.84 / 1.08 | 0.61 / 0.71 / 0.83 / 1.05 | +0.2% |
| Shared VK 1080 | 1.06 / 1.66 / 1.67 / 2.11 | 1.08 / 1.67 / 1.69 / 1.81 | +1.9% |
| Unique GL 720 | 4.77 / 5.34 / 6.92 / 8.00 | 4.85 / 5.14 / 6.67 / 9.13 | +1.7% |
| Unique GL 1080 | 4.68 / 5.01 / 6.15 / 8.01 | 4.65 / 5.39 / 6.63 / 11.65 | -0.7% |
| Unique VK 720 | 2.02 / 2.12 / 2.55 / 3.03 | 2.04 / 2.16 / 2.68 / 3.79 | +1.1% |
| Unique VK 1080 | 2.03 / 2.13 / 2.92 / 3.55 | 2.04 / 2.12 / 2.98 / 3.18 | +0.8% |
| Wide GL 720 | 3.15 / 3.26 / 4.22 / 5.49 | 3.16 / 3.61 / 4.39 / 5.95 | +0.1% |
| Wide GL 1080 | 3.17 / 3.20 / 4.76 / 5.87 | 3.25 / 3.82 / 5.06 / 5.85 | +2.6% |
| Wide VK 720 | 1.40 / 1.53 / 1.77 / 2.09 | 1.39 / 1.42 / 2.04 / 2.31 | -0.5% |
| Wide VK 1080 | 1.56 / 2.20 / 2.31 / 2.61 | 1.59 / 2.18 / 2.26 / 2.56 | +1.7% |
| Medium GL 720 | 8.56 / 9.52 / 12.42 / 15.20 | 4.89 / 5.12 / 7.55 / 10.72 | -42.9% |
| Medium GL 1080 | 8.37 / 8.79 / 11.02 / 13.70 | 8.38 / 9.43 / 11.02 / 13.90 | +0.2% |
| Medium VK 720 | 3.66 / 4.37 / 5.25 / 6.56 | 2.47 / 2.82 / 3.34 / 4.53 | -32.6% |
| Medium VK 1080 | 3.64 / 4.56 / 5.35 / 6.65 | 3.75 / 4.31 / 4.98 / 6.29 | +3.2% |
| Fine GL 720 | 25.60 / 28.22 / 29.01 / 35.95 | 19.70 / 20.87 / 21.68 / 24.35 | -23.0% |
| Fine GL 1080 | 25.14 / 26.67 / 27.68 / 29.75 | 19.53 / 21.02 / 22.03 / 26.12 | -22.3% |
| Fine VK 720 | 9.52 / 10.14 / 10.58 / 12.68 | 7.71 / 7.97 / 8.22 / 8.52 | -19.1% |
| Fine VK 1080 | 9.94 / 10.57 / 10.90 / 11.53 | 7.70 / 8.00 / 8.23 / 9.33 | -22.5% |

</details>

### Identities

| Identity | Git commit or SHA-256 |
| --- | ---: |
| Original revision | `c63442d5dce92977db53f00cbbae0cdea50f8f62` |
| Code revision | `2879b6ff166a64d1d9f0ab8a5684ad992dba45e0` |
| Counters patch | `1d1036d4b97225236e09d613edbdde725948d8197765988a2ff31423210ed9dd` |
| Control CLI | `8faac4f95eb1464d8199cefbbb70f47242b623e2b133757957b5c00f2e0efb87` |
| Local experiment patch | `35b1aac9e5c937dafffab498f6bbd9619bb149331776cc515d506bc3329d100c` |
| Diagnostic CLI | `662cb7acddcba16e9ec71be7938cb7dd545bedd68ee321032fd364e55221c8ee` |
| Desktop CLI | `834e3648bd1fc1472d57498587a7b045a541e105d474a9d74f64c471e3ed5198` |
| Desktop editor | `3a0aea203998a74d86cbc328827d554092fc68db5bb67821972e323de41abf3d` |
| Exporter | `39ee9160e0237ba4d7e80f28b46f67864e82b13cc9f89210d36f95141f096e40` |
| Greatfield runtime | `9f5b9417ca01300f00feebaec272454127f7db2c6f61afa2673656ab04e0c029` |
| Greatfield package content¹ | `f8b39871af6a13a04fd523406bbb5374fd21c004df80656178257af04221a583` |
| Combined reference | `898eebea3d189160daba82bd69467edd14347e192c0a5362239d05d8b9147e81` |
| Combined candidate | `126226ae32ef100f93b7968195796b7b2c3da57a0f15fadfcd5904c2e66633de` |
| Carnage input | `5f4d88e5eccdfa8a14d07c97d12ab3d77db086a1392b9d216cf8fb5cc57fbe8e` |
| Millbrook input | `db769b398995504068625bbb9fd93682616cf56abbfd220ed229bcc7d0f6bb35` |
| Greatfield input | `5b70d41ea414c3831a1656d3a07a0ad31bc0d09af62e847be02276c66918ab0f` |
| Carnage route 720 | `bf51814e409790e8d8586b3239fd470a61823fae452f754cccb5e83a79c1fdcb` |
| Carnage route 1080 | `05a379be15d0fef0627cabf599b0301d67fcdbadda534cbba0d345f474e0703e` |
| Millbrook route 720 | `aac27224c5133532ffffde42946f17c46566b34bafef45c1682d57ffda37001c` |
| Millbrook route 1080 | `f89c16d1d21aa63fa72dbd8b48026dcc48fb5ce717c761a23dd2e096f132a1a6` |
| Long flight route 720 | `da3817b5dc7e57e4ec1cecc8d92a210be90fabe950644fac8b977741977595c4` |
| Long flight route 1080 | `4bf077f8b642a3071667feeede161159b5fd17595b8a90e552e8b6988759d89e` |
| Short flight route 720 | `457cc5b8f8f5496f389be4de32335e54b5be6ccb1f66097f5c90205fd7e3d15b` |
| Short flight route 1080 | `f5614ed00bf59576092aa48f207eb298d3a9dbc7c49eeb04f23ae231de6a44f4` |
| Panels route 720 | `67e8f6c83a697b5b0ef3067353d65fbb055fb0566ad9ef739631b810bfa73383` |
| Panels route 1080 | `a329651ce7e65641cd4620acb9141258cff10226783116346d372851960681d8` |

¹ Sorted file-to-digest JSON, excluding only the runtime and its provenance.
Route digests replace each capture directory with the same output placeholder.
Local per-process logs, image differences and trace records are under
`.cache/alpha23/opaque` in the measurement workspace.
