# Current application harness

This is the bounded `JUDAS_TEST_SCRIPT` application driver implemented in
[`src/TestHarness.cpp`](../src/TestHarness.cpp), originating in and retaining
legacy compatibility commands. It is not the entire regression suite. Use the
[current validation manifest](../tools/validation/suites.json) and
[Pre-Alpha gates](DEVELOPMENT_READINESS.md) for the
authoritative selected regression configuration.

`JUDAS_TEST_SCRIPT=SCRIPT build/judas PROJECT.judasproj`.
Outputs/captures should use fresh caller-owned paths. Errors exit nonzero.

For disposable regression fixtures, add `JUDAS_TRACE_SCRIPT_STATE=1` to a
`JUDAS_TEST_SCRIPT` run to emit `JudasJSSample` JSON lines on stderr.
These include plain stored instance fields at start, restore and fixed
updates, contact events, signal emission, session writes and save status.
The observer reads storage directly and ignores accessors and proxies.
Field names and strings are limited to 128 bytes. Each state sample visits
up to 64 fields across three levels. This is partial diagnostic data, never
a save format. Keep traces private and disable them for timing measurements.

```text
FRAMES 120
ENTITY 10
FRAME_SECONDS 0.033333333
AXIS move_y 1 5 25
LOOK 80 0 28
SCREENSHOT 30 /tmp/my-new-run/view.png
ACTION pause 1 45 46
EXPECT_PAUSED 1 47
SCREENSHOT 50 /tmp/my-new-run/menu.png
ACTION pause 1 65 66
EXPECT_PAUSED 0 67
```

Actions/axes inject the **first actual binding's physical control**, including scale
and deadzone conversion. InputSystem produces normal edges/fixed-step consumption;
no script-private intent mutation. `CONTROL token value begin end` selects an explicit
physical binding; `LOOK dx dy frame` supplies relative mouse motion, `POINTER x y frame`
supplies both the legacy UI pixel position and the normalized gameplay pointer
position, retaining its current held state. `EXPECT_AXIS name value frame`, `EXPECT_HELD name 0|1 frame`,
`EXPECT_PAUSED 0|1 frame` examine post-frame state (consumed UI actions may read zero).

### Gameplay pointer and touch injection

`POINTER_DOWN x y frame` and `POINTER_UP x y frame` move the pointer in window
pixels and press/release its primary button. The public `input.pointer` snapshot
and all logical actions bound to `mouse:Left` observe the same injected state.
`CONTROL mouse:Left ...` and mouse-bound `ACTION` commands also synchronize the
primary held state. A down/up pair on the same frame retains both logical edges;
its final pointer snapshot correctly has `down: false`. UI ownership can consume
the logical bindings without inventing a held gameplay pointer.

`TOUCH_DOWN id x y pressure frame`, `TOUCH_MOVE id x y pressure frame` and
`TOUCH_UP id x y frame` drive independent gameplay contacts. Positions/pressure
are normalized [0,1]; the caller's nonnegative ID identifies one synthetic native
finger, while public contact IDs remain engine-generated. Move/up require an
active matching contact; repeated down and malformed values fail. Touch commands
do not synthesize another mouse: use pointer commands when testing UI mouse input.
This is the main-input harness, not a per-player hardware assignment driver.

`EXPECT_POINTER x y down frame` checks normalized gameplay coordinates/held state;
`EXPECT_TOUCHES count frame` checks active contact count after the frame.

```text
FRAMES 8
POINTER_DOWN 80 60 0
POINTER 160 120 1
POINTER_UP 160 120 2
TOUCH_DOWN 7 .2 .3 .8 3
TOUCH_MOVE 7 .4 .5 .6 4
TOUCH_DOWN 8 .7 .5 1 4
EXPECT_TOUCHES 2 4
TOUCH_UP 7 .4 .5 5
TOUCH_UP 8 .7 .5 6
EXPECT_TOUCHES 0 6
```

Pointer/touch snapshots expose current state, not an ordered event history.
A complete touch lifetime between observations is therefore absent from the
snapshot. Keep a contact across an observed frame when exercising snapshot-based
gesture code. For short mouse taps, bind a logical mouse action and use its
`pressed`/`released` edges alongside the current position; polling only `down` can
miss a complete press/release between fixed updates.

`TILT x y z quarterTurns frame` injects a raw accelerometer sample in m/s²
into the main input path, using Android's screen rotations 0, 1, 2 or 3.
`TILT_CLEAR frame` returns to the unavailable state. A sample stays visible
across frames until replaced or cleared. Scripts must opt in with
`input.setTiltEnabled(true)` before injection. This exercises script routing
and axis remapping on desktop without requiring a phone.

`FRAMES` and legacy `STEPS` count application frames. Frame seconds defaults to 1/60;
0–0.25 supports paused UI clocks / several fixed steps. `REALTIME n` runs **n
application frames**, using wall time for each frame and the normal render/swap
path. The count is in frames. Simulation never receives profiler measurements.

Add `PRESENT_ALL` to a `FRAMES` route to render and swap every application
frame while retaining `FRAME_SECONDS` as the simulation clock. This is useful
for comparing the same fixed ticks at full rendering cost. Without it, fixed
routes draw on capture frames. With `REALTIME` this option adds the same
observations while retaining wall-clock simulation. The harness still requests
swap interval zero. Each `[HarnessPresent]` line on stderr gives the time
between swap returns (zero on the first), the current frame start through
swap, the clock policy outcomes, dimensions, backend interval, scene counts and
capture flag. These are CPU wall times and include driver waits. Captures,
logging, loading and service waits affect intervals. Separate those frames and
the following interval when comparing steady play. The ordinary game clock,
render path and default CSV columns are unchanged.

For dense 3D comparisons, keep the same fixed ticks, camera and shadow settings.
The `camera`, `shadow` and `caster` prefixes in each `[HarnessPresent]` row
distinguish colour views, redrawn light charts and shadow-cache snapshot work.
`Inputs` counts static draw owners before selection, summed across the relevant
passes. `Leaves` counts individual bounds tests in the tree and
`BranchesRejected` counts pruned internal nodes. `Visits` counts owners sent to
ordinary object processing, including any that cannot safely be indexed.
The camera and shadow `Visible`, `Draws` and `Triangles` fields cover geometry
submission including dynamic objects. Later transparent, UI and compositor
work can contribute to frame totals separately. A reused shadow chart has no
draw traversal. Compare actual submissions and captured pixels too.

`cameraLods` counts visible meshes with multiple levels before batching.
`cameraReduced` counts those below the finest level. `cameraLodHash` records
mesh slots and level choices in traversal order. `cameraGrids` and
`cameraGridHash` cover visible terrain grids, sample strides, seam edges and
fade intervals. The corresponding `shadow` fields describe redrawn light views.
These hashes help spot different workloads in the same replay. Slot order
can change with asset residency, so verify triangle counts and images too.

`distantGroups` counts indexed multi-draw calls in the opaque colour pass.
`distantCommands` counts the individual draws within them and
`distantTriangles` counts their original triangles. Each group contributes
one call to the draw totals and all its triangles to the triangle totals.
For a single camera, add `distantCommands - distantGroups` to `cameraDraws`
to compare logical submissions with `JUDAS_DISTANT_GROUPS=0`. Keep the
viewport, LOD choices, depth and shadow controls matched. See
[distant mesh submission](RENDERER_V2.md#distant-mesh-submission).

`depthDraws` and `depthTriangles` count the optional opaque instance depth
prepass, including the `singleDepthDraws` subset. They are already included in
the draw and triangle totals. `solidDraws` counts colour draws that used the
fully opaque shader. For CPU and GPU attribution, record a separate profile
and inspect `Opaque depth prepass` and `Opaque instance colour` inside the
opaque pass. Both are nested timings.

In an editor toolbar Play-cycle test, create `<prefix>.<cycle>.resident`
alongside the `.play` marker to wait for pending resources in Edit and Play.
The check logs loaded meshes, failures, blocking mode and camera visits/inputs
before Stop. Use this with `.capture` on large projects that would otherwise
complete the short cycle while showing placeholders.

`LOG_EVERY n` (0 disables), `ENTITY stable-id` select position/velocity/support telemetry.
CSV preserves legacy step/time/pose/up/velocity/gravity/control and objN body columns,
adding frame/fixed-step-count/paused. The first 19 fields are stable; runtime body
births may append objN values beyond the initial header. ENTITY changes the primary pose/motion columns
to that entity; gravity is sampled there. Without ENTITY, the legacy observer is used.
`SAMPLE_GRAVITY x y z` (repeatable) prints `sample,x,y,z,gx,gy,gz` from the world's
gravity resolver before the first frame and before the CSV header; it does not step.

Legacy HOLD W/A/S/D/Q/E/I/K/J/L/U/O begin end, TAP SPACE/R/F frame and LOOK remain,
using both legacy compatibility action state and normal physical input. Invalid/unbound
named input and expectations, wrong action/axis kinds, non-boolean expectations
and malformed commands fail. Test mode isolates desktop devices; ordinary
interactive mode retains normal input.

Captures run **InteractivePlay's normal renderer** after script presentationUpdate,
active view, interpolation, world and authored UI. Multiple captures and captures
while paused work. Fast deterministic frames skip only drawing when no capture is
requested. Simulation and all frame/UI/presentation callbacks continue normally.
The harness proves input/temporal routing, not human responsiveness or visual acceptance.

## Reproducibility and parsing limits

Launch with an explicit project or registered scene path. The no-argument legacy
test launch selects the old classic/terrain demonstration rather than an arbitrary
project's startup scene. Commands and file paths are whitespace-delimited; quoted
paths containing spaces are not parsed. Choose caller-owned paths without spaces
for harness scripts/captures, or use a different application's structured driver.
`#` starts a comment. Input intervals are `[begin,end)`; frame indices start at 0.
Frame count is 1–1,000,000 and frame seconds are finite 0–0.25.

Deterministic input injection deliberately does not poll desktop devices. It
cannot validate physical pointer confinement, IME, controller/touch hardware or
multi-player device assignment. A successful exit also does not prove every
physical endpoint: add an explicit oracle for the behaviour under investigation.
Any script diagnostic fails the normal harness run; output alone is not a pass.

## Shared application services (post-authoring correction)

The Application harness now uses the shipping outer boundary after each frame:
streaming, save/load publication, then queued scene replacement. A request issued
inside a callback never destroys that callback's world. Paused frames still advance
these services. Each scripted frame has its own profiler frame boundary; startup is a
separate record. Isolated callers that omit the outer callbacks remain isolated
InteractivePlay tests, not full application-service tests.

`WAIT_SERVICES scene|save|stream|terrain|network timeout-ms frame` waits at the specified
scripted frame for pending scene replacement, save/load work, streaming transactions,
runtime terrain publication or a joining client's first accepted network snapshot. The network wait fails if
there is no joining client or the client disconnects. A connection handshake alone
does not guarantee that the client has received any entity state. This wait does
not synchronize future packets or advance a remote host's simulation.
The timeout must be 1–60000 ms. Waiting uses zero-clock application frames with
normal UI callbacks and the same resource/service boundary; it does not accumulate
fixed steps. The harness logs the scripted frame's fixed-step count before each
wait. After a nonempty wait, the legacy CSV reports the last zero-clock frame's
count. Each wait frame is separately profiled and reported. A timeout names
the service and scripted frame. Use this after requesting asynchronous work rather
than assuming an arbitrary synthetic step count gives workers enough wall time.

`WAIT_REPLICA entity-id "state" timeout-ms frame` additionally waits for a
particular entity's replicated state on a connected client. Use the exact
compact JSON the client receives, up to 1024 bytes, escaping inner quotes.
For example, `WAIT_REPLICA 200 "{\"ack\":[0.75,-0.5]}" 10000 48` waits
for a host acknowledgement before logging frame 48. Use a durable value.
A state overwritten between packets might never be observed.

`EXPECT_SCENE Scenes/example.judas frame` verifies the current registered scene after an earlier bounded scene-service wait.

Frames that skip drawing still publish/update ordinary audio voices so save prefill can complete. Bounded service waits use zero-clock frames and do not invent fixed steps.

## Window size and rotation-layout tests

The desktop runtime accepts `JUDAS_WINDOW_SIZE=WIDTHxHEIGHT` at startup. Without
it, the default remains 1024×768. Dimensions must be integers from 1 to 8192;
malformed values fail before window creation. This development/test override
also works for ordinary standalone desktop launches; it does not affect the
editor's saved workspace or Android's native surface size.

`RESIZE width height frame` changes the real desktop window before that frame's
input injection and gameplay callbacks. `EXPECT_VIEWPORT width height frame`
checks both the actual window and published gameplay viewport after the frame.
Resize completes the native buffer presentation boundary before another draw
or capture; this is necessary on Mesa/Xvfb as well as ordinary desktop drivers.
`EXPECT_VIEWPORT` checks published dimensions, not image contents. The
`judas_pointer_harness_tests` regression separately verifies all captured pixels
after repeated landscape/portrait and odd-width changes.
No real input devices are polled. Pointer coordinates remain window pixels;
touch coordinates remain normalized. Resize commands execute before the frame's
pointer commands, independently of their order in the file.

```text
FRAMES 6
LOG_EVERY 0
EXPECT_VIEWPORT 800 360 0
SCREENSHOT 1 /tmp/hinge-landscape.png
RESIZE 360 800 2
EXPECT_VIEWPORT 360 800 2
SCREENSHOT 3 /tmp/hinge-portrait.png
RESIZE 800 360 4
SCREENSHOT 5 /tmp/hinge-return.png
```

```sh
JUDAS_WINDOW_SIZE=800x360 JUDAS_TEST_SCRIPT=/tmp/aspects.txt \
  build/judas path/to/hinge.judasproj
```

These exercise desktop UI/camera layout changes, not Android sensors, density,
IME, cutouts or physical-device acceptance. A window manager may refuse a size;
the harness reports that as a failure instead of silently substituting dimensions.
Android rejects `RESIZE`; its activity owns surface dimensions. SDL's offscreen
backend also rejects mid-run resize because its GL buffer retains the startup
size; use a desktop backend or Xvfb for resize tests, or separate startup-size runs.

### Quit assertions and asynchronous time

`ui.quit()` ends a harness run at the end of its current outer frame, as in the
ordinary application. `EXPECT_QUIT <frame>` asserts a deadline (an earlier quit
satisfies it). `EXPECT_NO_QUIT <frame>` asserts no quit on that frame. Missing
quit, unexpected quit, and quitting before a later required assertion,
`SCREENSHOT` or `WAIT_SERVICES` fail the run. Future quit deadlines are the only
assertions allowed to remain after early termination. Quitting while a requested
service wait is incomplete also fails rather than silently skipping it.

The harness does not automatically save or wait for disk work on quit. For a
save-and-exit test, the project must observe its required save token completing
before calling `ui.quit()`. Use `WAIT_SERVICES` for independently required service
completion; do not infer persistence from a zero process exit code alone.

`FRAME_SECONDS` controls synthetic game time, not worker or disk time. Uncapped
frames may take microseconds; asynchronous saves can span many frames while
finishing in tens of real milliseconds. Use monotonic elapsed timings from save
status and wall-clock measurements when diagnosing latency.

`HAPTICS <off|gamepad|phone|both> <frame>` configures synthetic vibration capability before that frame's callbacks. A simulated gamepad can be addressed by the token `test-pad`. Successful requests log `[TestHarness] RUMBLE <device> <low> <high> <milliseconds> <token-or-default>`. Cancellation logs `[TestHarness] RUMBLE stop`. Script tests never activate physical vibration hardware.

### Expected script faults

`EXPECT_SCRIPT_FAULT 24 66 30 1 update "Calibration gain must be positive"`
requires exactly one diagnostic on each frame from 24 through 65. The entity,
slot and callback must match, the message must contain the quoted text and
the slot must actually be faulted. Overlapping expectations fail. Outside the
interval, or during a service wait, script diagnostics still fail the run.
Use this to exercise intentional failures followed by a fresh scene reload.

### Expected service errors

`EXPECT_BOUNDARY_ERROR 3 "missing slot: No such file or directory"` requires
that exact application service error once at frame 3, including any
`WAIT_SERVICES` advances for that frame. Use the C locale for the example.
The script can then inspect the failed request on its next frame. A missing,
different or additional error fails the run. This directive only handles
errors returned by the application's outer service boundary. Callback errors,
timeouts and unexpected service failures still fail the harness.

### Project save and scene lifecycle

`SAVE_SLOT test-name frame` and `LOAD_SLOT test-name frame` submit real
requests after the scripted frame through the project's save service.
Use isolated game storage. Saving can replace a slot. The harness accepts
only IDs beginning with `test-`. Follow either command with
`WAIT_SERVICES save 30000 frame` at the same frame to wait for completion.
`RELOAD_SCENE frame` requests a fresh scene through the ordinary scene
service. Pair it with `WAIT_SERVICES scene 30000 frame`. See the
[native delivery test](../projects/native_delivery/README.md) for a
two-process restore and uninterrupted control.

## Desktop editor and SDK checks

### Renatus command coverage

| Surface | Shared actions | Evidence and limits |
| --- | --- | --- |
| Create, hierarchy and palette | 32 object kinds and three root-only world tools | Creation-menu and hierarchy tests cover filtered activation, parent placement, unknown ID, missing project, incompatible inputs, Play rejection and cancellation. The desktop probe creates a third-person player and checks one Undo. |
| Window and palette | 24 visibility-backed panels | The workspace test checks disabled phases, missing IDs and focus requests. Visibility does not guarantee that every panel has data to display. |
| Scene | Save, Undo, Redo and Focus selection | Menu and keyboard share the request path. Save, Undo and Redo also have toolbar controls. The desktop probe exercises Undo through both command routes. |
| Content | Asset tools and selected asset details | The desktop probe opens tools from Edit → Find command and checks that Redo survives. Asset-specific edits still belong to the browser. |
| Plugins | One result per enabled panel | The multi-plugin check resolves an enabled panel and rejects missing and disabled entries. Plugin activation remains in Window. |

### Renatus Inspector coverage

| Workflow | Evidence | Limits |
| --- | --- | --- |
| Typed selection | `judas_editor_inspector_workflow_tests` edits only local Y through ImGui on 20 objects, including a parent and child. Checks exact Undo/Redo, delta, cancel, stale selection, fixed planet patch, Play and invalid inputs. `judas_prefab_tests` checks override maps on two linked members. | Local Euler angles use the same representation as the single Inspector. World and shared-pivot gestures remain separate. |
| Components and bound UI | Inspector tests cover the ten clipboard keys, Body copy, removal, multi-target particle paste, Undo, actual UI navigation and missing or wrong asset types. | Does not exercise every possible clip or reference combination. The UI workspace checks below cover document editing. |
| World tools | Inspector tests request Road and Water Brush without editing. Run `JUDAS_TEST_ROAD_TERRAIN=1 python3 tools/workspace_storage.py run -- python3 tests/test_road_editor.py "$BUILD" build/road-inspector-check` for placement, paired Undo/Redo, save, reopen and driving in a relocated export. | Tool opening and actual grading are separate actions. |
| Gravity | `judas_gravity_selection_tests` checks rotated bounds, zero-G precedence and spatial versus entity samples before, during and after an override. Use [the shipped planet](GRAVITY_SELECTION.md#first-gravity-walkthrough) to test moving and jumping. | Source tests include entity API calls. The ordinary planet game does not set a test override. |

### Renatus asset coverage

- `judas_editor_asset_browser_tests` covers session collections, ID and type
  validation, independent copies, draft discard and stale source rejection.
  `judas_editor_inspector_workflow_tests` checks part-only assignment and Undo/Redo.
  `judas_editor_asset_thumbnail_tests` checks bounded demand and image retirement.
- Run `tests/test_material_workflow.py BUILD FRESH_DIRECTORY` with Python on
  each desktop backend. Set `JUDAS_RELIEF_TEST=1` for displacement and parallax
  with flat UV/AO sample patches. Set `JUDAS_TEST_MATERIAL_EXPORT=1` to also
  export after reimport and check the relocated game on both backends.
  Use a fresh sibling output location. The test temporarily renames its own
  generated project. Check the renderer logs as well as the image assertions.
- Fixture automation covers repeated source keys, explicit part precedence,
  texture orientation and animation. Issue #38 closed in 2.4.
  The new Renatus material workflow still needs separate human acceptance.

### Renatus UI workspace coverage

Run `python3 -B tests/desktop_ui_workspace.py BUILD FRESH_OUTPUT` through the
workspace guard on a desktop with GL and Vulkan. The test marks its own
Browser Player Lab fixtures, opens UI from the toolbar, creates two documents,
changes a child anchor and checks UI history independently of binding history.
It clicks the rendered portrait canvas, cancels a dirty document switch,
saves, reopens in Play and runs a relocated
export with the authored project hidden. Pointer and keyboard checks inspect
the rendered toggle and slider at desktop and portrait resolutions. These are
desktop windows, not physical phone or safe-area qualification.

### Renatus workspace coverage

| Workflow | Evidence | Limits |
| --- | --- | --- |
| Focused tasks | Desktop command routes `player-settings` and `shift-flatten` check player creation, speed entry across frames, Undo/Redo, Save, field cancel and Inspector back. Height samples check Shift released mid-stroke, the next Raise and direct Flatten. Shift + right-drag must change view direction without orbit or another terrain transaction. Inspector workflow tests exercise audio and animation toggles and a material override. | Widget activation and injected input do not prove human discoverability. |
| HUD editing | `tests/desktop_ui_workspace.py` edits the score label and anchor, checks separate history, restarts Play and tests a relocated export with the source hidden. It checks the new HUD position and the cleared old position. | Desktop phone-shaped view is not a handset test. |
| World Inspector | The desktop command suite runs `world-inspector` on Highlands. It selects a landscape, targets Inspector buttons by widget ID, places points via SDL, grades a road, adds a pond, and checks Undo, Redo and Save. `water-history` checks interrupted Play, Cancel, Review, outline, camera position and Discard. These are automated checks. Test discovery separately with a new user. |
| Renatus contextual history | Run `python3 tools/workspace_storage.py run -- python3 -B tests/desktop_editor_commands.py build/native build/r2-check` with a fresh output directory. The draft-history and water-history routes open tools via search, click the drawing control and place points. Check empty history isolation, both redo shortcuts, concealed road draft blocking Save and pending water blocking Play. | Disposable workshops, SDL pointer and ImGui key events on GL/Vulkan at 720p/1080p. Checks draft state and unchanged scene files. No human usability or cooked geometry claim. |
| Inspector landscape brush | Set `JUDAS_EDITOR_AUTOTEST_COMMANDS=landscape-brush` and `JUDAS_EDITOR_AUTOTEST` to a fresh output prefix, then open Terrain V2 Workshop. The route selects the landscape, activates Sculpt, captures the Inspector, drags in Scene, undoes and redoes the stroke with no scene history, then exits brush mode with Escape. Use `JUDAS_EDITOR_AUTOTEST_1080=1` for 1080p, otherwise 720p. | Injected button activation and SDL pointer events. The draft is intentionally left unsaved. The terrain editor tests separately check geometry, Undo and publication. |
| Task switch with an unsaved edit | `desktop_editor_commands.py` activates the toolbar popup, switches World Building → Materials → Previous → Playtest, hides and recovers Inspector, resets, compares scene, selection and camera, then undoes the rename | Injected ImGui activation, no human click timing |
| Restart | The same probe reopens the project in a new process with the same isolated profile, named preset, scale and task | Unsaved document changes only survive in-session switches |
| Docking and recovery | `judas_editor_v2_workspace_tests` compares actual panel sizes, tab visibility, serialized splits, visibility history and an off-screen window. `judas_editor_preferences_tests` covers older profiles and invalid layouts | Synthetic disconnection. Detached native windows require a supported desktop backend |
| Plugins | `tests/editor-plugin/multiple.py` covers concurrent panels, unload and unavailable dependencies | Layouts do not grant trust or enable missing plugins |

Run the desktop command check on a 1920×1080 desktop with both backends.
The workspace and restart cases run at both 100% and 150% scale.
Use a fresh output directory and the path to either the native binary directory
or a staged SDK. The test copies Browser Player Lab from the checkout as
external user content. It uses ImGui menu activation and injected keyboard
events in the real editor. It checks the drawable size, backend, scene
history, player creation and unchanged saved scene and project. It does not
measure human search time. The 1080p pass uses desktop fullscreen.

```sh
python3 tools/workspace_storage.py run -- python3 -B tests/desktop_editor_commands.py "$SDK" build/command-check
```

The baseline interaction is two menu activations (Create, then the item)
versus a shortcut, a search term and Enter with no mouse clicks. Each
`[dispatch]` log line times the final activation to the next rendered
editor frame. It includes frame scheduling, excludes typing and does not
measure asynchronous tool completion. Keep the two renderers and sizes
separate. Project dialogs, import recipes, destructive edits and individual
plugin buttons are outside this initial command inventory.

### Desktop project workflows

In the Hierarchy root creation menu or Create, search for **heightmap** to
create a landscape, **railway** for Road spline or **shoreline** for Water Brush.
Selecting an existing landscape exposes Sculpt, Paint and Materials in its
Inspector. Materials opens the palette with the brush off. Apply surface
materials updates the preview. Save and update playable terrain publishes
the source and its products. Save Scene separately for scene changes. Road
grading remains an explicit authoring operation.

For transform axes click once to insert at a digit, double-click to replace
the value, or drag to adjust. Enter confirms a typed value. The registered
`editor-transform-input` case checks pointer input and undo. The
`editor-inspector-workflow` and `editor-hierarchy-creation` cases exercise
the actual panels, including read-only Play and creation search.

Run the following opt-in checks on a Linux desktop with both backends. Use
a new output directory each time, a verified Linux SDK with the editor
plugin kit and physics runner, a C compiler, Python with Pillow and a working
Node executable available to the test driver. These are functional checks,
not benchmarks. The SDK work happens in private profiles and test projects.

```sh
python3 tools/workspace_storage.py run -- python3 tests/desktop_sdk_workflow.py "$SDK" build/sdk-desktop-check
python3 tools/workspace_storage.py run -- python3 tests/test_landscape_editor.py "$SDK" build/sdk-terrain-check
python3 tools/workspace_storage.py run -- build/native/judas_terrain_v2_editor_tests build/inline-check projects/terrain_v2_workshop --inspector
python3 tools/workspace_storage.py run -- python3 -B tests/desktop_terrain_block.py build/native build/connected-brush
```

| Workflow | Evidence | Limit |
| --- | --- | --- |
| Highlands with shadows | Textured and colour-only Edit, Game and post-Stop ground pixels, unchanged scene, negative sky and gizmo image | Fixed green landscape and cameras. Does not measure shadow quality or arbitrary materials. |
| Landscape controls | Inline source opening, brush mode, sculpted height, Undo/Redo, stale Play guard, saved source and rescan | Embedded controls in an ImGui host. Manual layout and palette review still matter. |
| Connected brush | One selected owner, four-way corner and six-tile row, stroke and scene histories, saved revisions, new process Play with nine collision probes | Automated Inspector activation and viewport drag. The row stroke touches its central seam. Native tests cover full-row sculpt and corner paint. |
| Desktop scripted Play | Vehicle Workshop cold compile with Node outside PATH, Stop, missing-Node export diagnostic | Simulated login environment, no installation or desktop launcher registration |
| Packaged extension and simulation | Drop built from SDK headers, result and document checks, runner reset/replay, invalid protocol and terminal states | Separate interfaces. No claim about every plugin or worker lifecycle. |
| Native export | Relocated car travels with throttle on both renderers after hiding the copied project, test plugin and test Node install | Single route, no multiplayer, prior saves or platform qualification |
