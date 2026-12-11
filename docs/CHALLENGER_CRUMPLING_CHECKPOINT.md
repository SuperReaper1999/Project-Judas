# Experimental Challenger crumpling checkpoint

The private Linux Crash Yard can run a single-chassis Challenger with a
permanent physical crush response. The official Linux Alpha and Experimental
SDK workflows include this capability. Unconfigured source builds leave the
CMake option `JUDAS_EXPERIMENTAL_CHALLENGER` off. The fixture requires explicit
runtime opt-in. The ordinary MK2 path remains available for comparison and
for unsupported material proposals.

## Play and replay

Use the `judas` executable from the Linux Alpha or Experimental SDK. For
an independent source build, configure with `-DJUDAS_EXPERIMENTAL_CHALLENGER=ON`
and `-DJUDAS_VULKAN=ON`. Use the private Crash Yard project with its compound
chassis, wheels and bonnet mounts. In the fixture directory, set `JUDAS_BIN`
to the absolute executable path. If using an extracted SDK, set
`JUDAS_ENGINE_ROOT` to that SDK directory.

The release workflow also requires a passing native CCD sled replay with
permanent deformation and rigid-equivalent forced rollback. The private
scene stays outside release artifacts and hosted qualification.

```sh
export JUDAS_CHALLENGER_HULL_CLOCK=1
export JUDAS_GRAPHICS=vulkan JUDAS_WINDOW_SIZE=1280x720
JUDAS_CHALLENGER_HULL=crumple "$JUDAS_BIN" Crash_Yard.judasproj
```

Use `JUDAS_CHALLENGER_HULL=rigid` for the same single-chassis control or
`JUDAS_CHALLENGER_HULL=reject` to exercise late rollback. Select
`JUDAS_GRAPHICS=opengl` for OpenGL or `JUDAS_WINDOW_SIZE=1920x1080` for
1080p. Use independent writable profiles for matched tests. No diagnostic CCD
overrides are required.

Press **1** to select the Challenger, **Enter** to launch, **X** to cycle
launch speed, **R** to reset, and **K/L** to save and load. The private
`Crash_oblique.judasproj` starts the same vehicle at +2.5° to the barrier.
Fixture assets and saves remain in the private project.

Use the built-in [test harness](TEST_HARNESS.md) for automated replay.
The stock-speed timing route uses the following input, with the viewport
expectation matched to the selected resolution:

```text
FRAMES 135
FRAME_SECONDS 0.016666667
LOG_EVERY 1
EXPECT_VIEWPORT 1280 720 30
ACTION launch 1 35 36
```

## Collision ownership and coverage

MK2 selects the native arrival, stages the chassis and its wheel and bonnet
responses, and publishes the new motion and permanent collider geometry
after clearance and material-work checks. A second front zone can join at
a later revalidated arrival within the affected interval. Failed proposals
discard their staged state and use the native rigid response. The fixture
adapter binds the authored chassis and barrier. The material face and load
curve are exercised separately by the native CCD sled tests.

The local source checkpoint preceding integration passed the unchanged
12-pair fixed-step timing matrix on a GTX 970 with NVIDIA driver 580.196.07.
The matrix used three paired runs per backend and resolution at native
1280×720 and 1920×1080. The limits were +0.100 ms p95 and +1.00 ms maximum,
with zero discarded simulation time. The largest measured peak delta was
+0.914 ms. Thirteen focused native suites passed.

The private +2.5° replay at 90 km/h retained 27.7 cm and 29.7 cm of crush
across the two front zones. The accepted solve included four wheel contacts
and three bonnet mounts. Forced rejection matched the rigid control, and
reset followed by reload restored the saved crush. This is automated
evidence for the tested fixture and impact envelope. Human acceptance and
arbitrary vehicle and barrier configurations require separate evidence.

Earlier sectioned and sustained-crush experiments, including their timing
misses, remain available in the repository history and local review records.
