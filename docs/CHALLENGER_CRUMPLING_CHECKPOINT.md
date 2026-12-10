# Experimental Challenger crumpling checkpoint

**Playable on the local Crash Yard fixture. Timing qualification failed.**
This checkpoint is for independent review. It is behind the Linux-only
`JUDAS_EXPERIMENTAL_CHALLENGER` CMake option, which defaults to OFF.
The ordinary engine and SDK builds compile the stock physics paths.

## Reproduce with the private fixture

Use the existing Challenger Crash Yard working project. It contains the
authored Challenger, wheel carriers, bonnet and full-width barrier. The
runtime recognizes the fixture's deforming vehicle (entity 3) and full
impact wall (entity 10100). The asset files remain in the private project.

Configure the usual Linux build with
`-DJUDAS_EXPERIMENTAL_CHALLENGER=ON`. Enable `-DJUDAS_VULKAN=ON` for the
dual-backend build. Build the `judas` target. From the private fixture
directory, set `JUDAS_BIN` to the resulting absolute executable path and run:

```sh
export JUDAS_CHALLENGER_SKIP_WORKER_BOUNDS=1 JUDAS_CHALLENGER_FINE_CCD=1
export JUDAS_CHALLENGER_BORROW_BOUNDS=1 JUDAS_CHALLENGER_PRIORITIZE_ROOTS=1
export JUDAS_CHALLENGER_REUSE_START_TRUTH=1
export JUDAS_GRAPHICS=vulkan JUDAS_WINDOW_SIZE=1280x720
JUDAS_CHALLENGER_MODE=crumple "$JUDAS_BIN" Crash_Yard.judasproj
```

Press **1** to select the Challenger, **Enter** to launch at 25 m/s, and
**R** to reset. Use `JUDAS_CHALLENGER_MODE=rigid` with the same options for
the comparison. Mode `reject` exercises the rollback immediately before
publication. K and L use the private fixture's existing save/load workflow.
Use a separate writable profile for each replay. The OpenGL selector is
`JUDAS_GRAPHICS=opengl`.

Use the built-in [test harness](TEST_HARNESS.md) for automated replay.
The straight timing screen ran this input in each mode, reversing pair order
on the second repetition:

```text
FRAMES 135
FRAME_SECONDS 0.016666667
LOG_EVERY 1
EXPECT_VIEWPORT 1280 720 30
ACTION launch 1 35 36
```

The archived matches also sampled screenshots at frames 25 and 115. The
oblique and staggered replays use the private fixture's +2.5° and −4° starting
poses. The +9° fixture exercises the stock fallback. The crush transaction
uses the native arrival and publishes permanent collider shortening after
bounded clearance, work and momentum checks. Fixture-specific assumptions
include an identity static barrier, the two native front boxes, and absence
of competing contacts during the material interval. Wheel and bonnet owners
remain with their existing native bodies.

## Evidence and remaining gate

The isolated screened executable on source base
`d5b9150d7f16c628dd8f729ab8d13360bf078a03` had SHA-256
`2c0d0773346bfa474a9dac3a0a634458338c5d632facf63edb999eb87b3a17a2`.
The checkpoint retains that local executable as the timing reference.
The shared source adds the build opt-in and removes the diagnostic probes
and alternate reference search from that executable. The historic measurements
belong to the isolated executable.

| Native Vulkan 1280×720, GTX 970, driver 580.196.07 | Pair 1 | Pair 2 |
| --- | ---: | ---: |
| Whole-run fixed-step p95 delta | −0.018 ms | +0.559 ms |
| Whole-run fixed-step maximum delta | −3.526 ms | +1.602 ms |
| Tick 92 fixed-step delta | +1.678 ms | +1.602 ms |
| Crumple tick 92 inclusive CCD time | 6.113 ms | 6.096 ms |

The unchanged limits are +0.100 ms p95 and +1.00 ms peak. The second pair
failed both. The first pair's rigid maximum came from a separate spike.
The candidate kept all 75 accepted CCD events and 464 impact queries at tick
92. The earlier four-cell OpenGL/Vulkan matrix also failed on the earlier
playable build. Full native 720p/1080p performance qualification remains open.

The isolated candidate passed straight, oblique and staggered recorded
motion/contact comparisons, below-yield, reset, late rejection and unsupported
fallback controls. Straight and staggered save/restore restored both collider
shapes. The largest recorded position drift from uninterrupted play was
1.435 mm. Eight straight before/after screenshots matched the prior build.
Registered checks exercised MK2, CCD scheduling, native deformables,
structural deformables and vehicle contact. This is automated fixture evidence.

The cleaned review build relinked the changed engine units against the same
Release archive. Its SHA-256 was
`be72d4632282bb54a350fca2c1ddae2ce73ba872b220d14775b513e30d723b77`.
A fresh Vulkan 720p replay matched all 135 motion rows and both screenshots
in each of rigid, crumple and forced rejection. Forced rejection matched the
rigid reference. These are behavioural comparisons on the cleaned source.
The five registered native checks also passed after relinking with the
cleaned checkpoint sources, including 49,614,016 CCD scheduling assertions.
