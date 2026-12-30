# Install a trusted panel or build an editor extension
<!-- judas-feature: 2.5.0-alpha.1 | Opt-in | Install trusted Linux editor panels and workers -->

Check the SDK header against the host before enabling a bundle. This Experimental editor accepts ABI 1 through 6 with different services. A newer optional callback is usable only when the host supplies the corresponding structure size and function pointer.

For a first extension open a counter panel, change a value, close it and reopen it. Then try a selection operation with Preview. Change the selection before Apply and verify the stale proposal cannot edit the new target. Keep background work separate from panel drawing.

**Enable only native code you trust.** The library runs in the editor process
with your permissions. Even library constructors run before ABI validation.
A crash, memory corruption or an infinite loop can take down the editor.
There is no sandbox. Never point the loader at an untrusted project or mod.

## Add a local bundle

Open **Window → Editor plugins** or search for **Manage editor plugins** in
the command palette. Neither requires a launch list. Click **Find Plugins**,
select the bundle's **plugin.json** next
to **plugin.so**, then click **Choose file**. Add providers first. The
manager reads metadata only. A new entry starts unchecked. Verify the
absolute library path and its origin, check the box and confirm **Enable
trusted plugin**. **Done** returns to the editor. Closing a panel only hides
it. Unchecking its box unloads it. Reload also asks for confirmation.

The manager lists external panels for this editor session across projects.
It never scans for plugins, copies code, downloads packages or writes preferences
or project settings. Restart to clear additions or replace a manifest.
Use the launch list below to offer the same bundles again, still disabled.
An invalid launch configuration or the single-library legacy mode requires
a restart without that configuration before adding bundles. Worker commands
still come exclusively from the launch environment. Built-in panels remain
in their regular Window categories.

## Linux SDK quick start

Use a Linux SDK containing `share/judas/editor-plugin/v1`, Python 3 and a
C11 compiler targeting the editor's architecture. No engine checkout, engine
link library or ImGui headers are needed. Start in a writable directory
outside the SDK. Set `sdk` and `project` to absolute paths in Bash.

```sh
set -e
python3 -B "$sdk/tools/package_sdk.py" verify "$sdk"
kit="$sdk/share/judas/editor-plugin/v1"
dest="$HOME/.local/lib/judas/editor"
mkdir -p "$dest"
mkdir "$dest/counter" "$dest/drop"
for id in counter drop; do
  cp "$kit/examples/${id^}.c" "./$id.c"
  cc -std=c11 -shared -fPIC -I"$kit/include" "./$id.c" -o "$dest/$id/plugin.so"
done
echo '{"schema":1,"id":"counter","version":1}' > "$dest/counter/plugin.json"
echo '{"schema":1,"id":"drop","version":1,"requires":{"counter":1}}' > "$dest/drop/plugin.json"
unset JUDAS_EDITOR_PLUGIN
panels=$(python3 -B "$kit/bundle.py" "$dest/counter" "$dest/drop")
JUDAS_EDITOR_PLUGINS="$panels" "$sdk/judas_editor" "$project"
```

In **Window → Editor plugins**, check each path. Enable counter then drop,
click **Run drop**, then **Add one**. Unload drop and check the count remains.
This example declares an ordering dependency to demonstrate the lock.
Omit `requires` for independent panels. For your own tool change the title,
draw function and ID. Build replacements to a new file and rename atomically
before Reload. Install outside the SDK so its receipt stays valid.

A v1 bundle directory contains regular files `plugin.so` and UTF-8
`plugin.json` (16 KiB maximum). The helper rejects linked files, duplicate
keys, unknown fields and unsupported schemas. It prints a launch list without
opening libraries. The editor checks conflicts and dependencies as described
below and validates the descriptor when explicitly enabled. Schema 1 describes
packaging, version is your plugin's compatibility number, and the descriptor
selects exactly one UI ABI. None establishes trust. Distribute only to
developers who can verify your build and its native dependencies.

AI Studio is an external consumer of the public kit. ABI 4 only runs the
bounded sphere test. ABI 5 supervises explicitly configured local workers.
Training, model execution and arbitrary scene tasks are outside the host API.

## Try the counter from source

From the checkout root, set `build` to the configured native build directory
and `project` to an existing project file. Run these commands in Bash.

```sh
python3 tools/workspace_storage.py run -- cmake --build "$build" --target judas_editor -j2
plugins="$HOME/.local/lib/judas/editor"
mkdir -p "$plugins"
python3 tools/workspace_storage.py run -- cc -std=c11 -shared -fPIC -Isrc/editor \
  tools/editor-plugin/Counter.c -o "$plugins/counter.new.so" &&
  mv "$plugins/counter.new.so" "$plugins/counter.so"
JUDAS_EDITOR_PLUGIN="$plugins/counter.so" "$build/judas_editor" "$project"
```

1. Choose **Window → Editor plugins** and check the absolute path. Check the
   box and confirm **Enable trusted plugin**. Click **Done**, then drag
   **Example counter** by its tab to dock.
2. Click **Add one**. Close the panel and select **Show panel**. The count
   survives hiding. **Reload** destroys the instance and starts at zero.
   Replace a library by renaming a complete new file as above. Never truncate
   a mapped file. Reload failures leave the panel disabled.
3. Uncheck the plugin to release the instance. Exit and launch without
   `JUDAS_EDITOR_PLUGIN` to clear the entry. No project settings or
   enablement are saved. The editor does not scan project directories.

## Several trusted panels

Build Counter, Review and Drop as above with distinct output files. Replace
the example paths with absolute paths to your own trusted libraries.

```sh
unset JUDAS_EDITOR_PLUGIN
export JUDAS_EDITOR_PLUGINS='[
  {"id":"review","path":"/opt/judas/review.so","requires":{"counter":2}},
  {"id":"counter","path":"/opt/judas/counter.so","version":2},
  {"id":"drop","path":"/opt/judas/drop.so"}
]'
python3 tools/workspace_storage.py run -- "$build/judas_editor" "$project"
```

Under **Window → Editor plugins**, enable counter, review and drop individually.
Run the drop and mark a selection for review. Disable review and undo the edit.
The counter and simulation keep their own state. The example dependency
demonstrates ordering. The Review library itself can also run alone.

- Use one launch variable at a time. Unset both for a plugin-free launch.
  The JSON list allows 1–8 entries in 16 KiB. Keep IDs stable across launches
  for docking. Use 1–64 lowercase ASCII letters, digits, dots, underscores or
  hyphens. Each ID and library must be unique.
- Versions are operator declarations (integers 1–65535, default 1).
  Each dependency requires an exact match. This describes load order and
  lifetime only. It provides no binary authentication, symbol sharing or
  automatic discovery. The loader independently checks each library's C ABI.
- Invalid lists, missing dependencies, incompatible versions and cycles
  reject the whole list before loading. The menu shows the reason. Enable
  providers first. Disable dependents before reloading or removing a provider.
  A failed panel draw unloads its dependents before the failed instance.
  Shutdown follows reverse dependency order. Project replacement clears
  all jobs. Ordinary panel unload retires only its own job.

To exercise the picker and trust prompt on Linux, build the optional
`judas_editor_plugin_manager_tests` target and run it from the build
directory. It uses the kit counter in a temporary directory.

Run `tests/editor-plugin/multiple.py` with Python through the workspace
guard, passing the desktop build directory and a fresh output directory.
The test uses X11 and both GL and Vulkan.

## ABI 1

Use `src/editor/JudasEditorPlugin.h`. Export `judas_editor_plugin` with C
linkage. Return a static descriptor with the exact ABI and size. The host
checks all callbacks before creating state. Supply a unique plain UTF-8
title without ImGui ID markers. Use only valid null-terminated strings.

The editor owns the window and calls draw only while its contents are visible.
Use the text and button functions only during that draw on the UI thread.
Return null from create or zero from draw on failure. A successful create
gets one destroy call on disable, reload, draw failure or orderly shutdown.
Finish all work before destroy returns. Do not retain host callbacks, leave
threads running or throw across the ABI. Inspect **Window → Editor plugins**
for load or callback errors.

Only the editor target includes the host. The sample is built separately.
Games do not load these libraries. ABI 1 has no document access.

## ABI 2 — review one selected object

Build `tools/editor-plugin/Review.c` using the counter instructions, replacing
`Counter.c` with `Review.c` and `counter` with `review` in both filenames
and the launch path. Enable the panel from **Window → Editor plugins**.
In Edit mode select one object, then choose **Mark for review**. The panel
adds `Review - ` to its name once. Renaming can affect scripts that look up
objects by name. Try this on a test scene. Undo and Redo work after unloading.
Use the ordinary scene Save command to keep the change.

Use `JUDAS_EDITOR_SELECTION_ABI` for the ABI 2 descriptor. The host accepts
ABIs 1 through 6 on Experimental. Older hosts reject version 2. The ABI 1 callback signature stays
the same. For version 2 only, cast the UI argument to
`const JudasSelectionUI *`. The first member is the original UI table.

- Read project and selected names during the current draw only. A missing
  project or ambiguous selection gives no selected name. The host exposes
  no document pointers or filesystem operations through this interface.
- A nonzero token authorizes one rename in this draw only. Copy it into
  `rename->token`, copy 1–200 UTF-8 bytes into `rename->name` and set
  `rename->length`. Leave the request zeroed for no change. Avoid control
  characters and blank names. No null terminator is required.
- The host discards requests from a failed draw. It checks the token, project,
  document generation and selection before committing one ordinary Inspector
  edit. Play, pause, debug stops and active edits do not issue tokens.
  Rejections appear in the editor status bar. No plugin data is serialized.

Project settings, Inspector extensions, asset services, jobs and training are
outside this interface.

## ABI 3 — assign an Audio emitter clip

Build `tools/editor-plugin/Audio.c` with the same compiler command as the
counter. Use `audio.new.so` and `audio.so` for the output and launch path.

1. Open Audio Lab. Enable the trusted **Assign sound** panel from Window.
2. Select **Moving tone** in the hierarchy. In Assets, single-click
   **audio/pulse.wav**. The panel previews the change from `tone.wav`
   to `pulse.wav`. This is a comparison of assignments, with no audio
   audition or change to the scene.
3. Click **Apply clip**. Expand **Audio emitter** in the ordinary Inspector
   to see the new **Audio clip**. Undo restores the old clip. Redo and Save
   keep the new asset ID in the scene, even if the plugin is removed.

Declare `JUDAS_EDITOR_AUDIO_ABI` and cast the UI argument to
`const JudasAudioUI *`. This version has its own view of the ABI 1 panel.
It does not include ABI 2's rename request. The emitter name and clip labels
are borrowed for this draw. The host chooses the candidate from Assets.
Only a different, registered base-project audio clip is eligible. Missing,
read-only, mod and wrong-type records are excluded.

To apply, copy the current nonzero `assignment_token` into `*apply`.
The host checks both selections again and validates the actual file inside
the project assets directory with the existing audio loader. A failed draw,
stale token or invalid file cannot commit an edit. No filesystem API or
component pointers are exposed. Native code still requires full trust.

## ABI 4 — background sphere drop

Build `tools/editor-plugin/Drop.c` with the counter command, substituting
`Drop.c`, `drop.new.so` and `drop.so`. Launch the editor with the absolute
library path. Open a project in Edit mode and choose **Window → Editor
plugins**. Check the box and confirm **Enable trusted plugin**. Dock
**Drop test** and choose **Run drop**.
Try selecting another object while progress advances, or choose **Cancel
drop**. Completion reports the sphere centre height and peak downward speed.
The experiment leaves the document and undo history alone.

Declare `JUDAS_EDITOR_SIMULATION_ABI` and cast the UI argument to
`const JudasSimulationUI *`. This is a separate view with the ABI 1 UI
prefix. Read the host snapshot synchronously. Submit by writing
`JUDAS_DROP_START`, the step count and the initial centre height into the
request slot. Write only `JUDAS_DROP_CANCEL` to its action to cancel. Keep
the slot zero to observe. Read results only in `JUDAS_DROP_COMPLETE`.
The error string, view and output slot expire when draw returns.

- One low-priority job per enabled simulation panel, 1–1,200 fixed steps at 120 Hz, finite
  height 0.25–20 m. The private headless Judas physics world contains a
  1 kg sphere of radius 0.25 m and a static level floor at zero. Acceleration
  is 9.81 m/s² downward. There is no rendering, script execution or asset I/O
  in the worker.
- The host submits at most one batch of 16 steps per panel per editor frame. Progress
  reflects finished batches. Wall time includes scheduler and frame delays.
  The ten-second deadline is cooperative, checked between steps and on poll.
  This is a fixed experiment, not a general scene runner.
- Hiding the panel preserves the job. Cancel discards its result. Leaving
  Edit mode, project replacement, plugin disable, reload and editor shutdown
  discard transient state. Workers check cancellation before each step. A
  step in flight may finish using its private data, with no callback into
  the unloaded library. Shutdown joins workers through the engine job pool.
- Plugins cannot submit arbitrary code, shell commands, files or simulation
  callbacks through this API. The in-process library itself remains trusted.

## Focused check

After building the editor, run the following from the source root.

```sh
python3 tools/workspace_storage.py run -- bash tests/editor-plugin/check.sh "$build"
```

The test docks the panel, clicks the counter and checks reload and failure
recovery in an in-memory ImGui context. Also check manual docking in the
editor and launch a relocated game with the sample absent before qualifying.


For ABI 1 and ABI 2 on a Linux desktop with X11 and Vulkan, supply a
fresh output directory outside any game project. The test uses the Delivery
scene, saves to that directory and opens the result in a fresh editor without
the plugin. It also checks rejected commands with and without a project.

```sh
python3 tools/workspace_storage.py run -- bash tests/editor-plugin/editor.sh "$build" "$output"
```

For the audio panel, use a separate fresh output directory. The test builds
a minimal emitter scene with two Audio Lab clips, verifies the preview,
assignment and invalid requests, then removes the plugins and exports the
saved scene for relocated OpenGL and Vulkan runs. It uses dummy audio.

```sh
python3 tools/workspace_storage.py run -- python3 tests/editor-plugin/audio.py "$build" "$audio_output"
```

Run the drop controls under the same guard with a fresh output directory.
The test compares repeated results on OpenGL and Vulkan and checks invalid
requests, selection during progress, cancel, unload, project replacement and
exit during a run.

```sh
python3 tools/workspace_storage.py run -- python3 tests/editor-plugin/drop.py "$build" "$drop_output"
```

## ABI 5 — supervised local process (Linux)

Use a kit whose public header declares `JUDAS_EDITOR_PROCESS_ABI`. Older
editors reject this descriptor. The first four descriptors retain their own
layouts. The panel casts its UI to `const JudasProcessUI *`. It reads
availability, state, completed units, total units, a numeric metric and
error text, and writes at most one action to the borrowed slot on a button
press. All views expire when draw returns. No executable field is available.

The packaged kit includes `examples/Process.c`, a minimal start/restore,
pause/resume and cancel panel. Build it with the same C11 command as the
counter, using `Process.c`, `process.new.so` and `process.so`. Configure the
worker owner to match the bundle ID before enabling the plugin. The example
does not provide a worker or choose an executable; the operator supplies the
reviewed worker through `JUDAS_EDITOR_WORKER` below.

Configure one reviewed worker from your launch environment alongside the
explicit plural plugin list. For example, given a panel with ID worker:

```sh
export JUDAS_EDITOR_WORKER='{"owner":"worker","argv":["/absolute/path/to/reviewed-tool","--offline"]}'
```

This is an operator trust decision. Inspect the executable, libraries,
arguments, input and output paths. Use protected absolute locations and
review replacements before launching. Never derive the setting from project
files. The host invokes the executable directly without a shell, under /
with only PATH=/usr/bin:/bin and LC_ALL=C.UTF-8. Use isolated interpreters
and absolute script paths. Configuration is limited to 8 KiB, 16 strings
of at most 2048 bytes, with an absolute executable and a configured owner.
The owner must still be explicitly enabled. Only request jobs in Edit mode.
A trusted plugin can request a job without further confirmation.

### Local protocol v1

Each generation gets a fresh private Linux AF_UNIX SOCK_SEQPACKET connection
on stdin/stdout. Use one read or write per ASCII record, no newline, no
buffered prints. Redirect subprocess streams separately. No inherited editor
descriptors. A worker must stay in its private group and close or reap its
children before success. This is fault containment for trusted tools, not
a sandbox. Descendants that deliberately detach are unsupported.

- First packet is `v1 start` or `v1 restore`. The latter requests a worker-owned
  compatible checkpoint. Further commands are `v1 pause`, `v1 resume` and
  `v1 cancel`. The worker decides safe boundaries and durability.
- Send `v1 sequence completed total metric status`, e.g. `v1 1 3 20 0.25 progress`.
  Start at sequence 1, increment exactly once per packet. Counts are
  nondecreasing integers, total fixed in 1–10000000. Metric is finite
  with absolute value ≤1e12. Use progress as heartbeat even when paused,
  without advancing paused counts. Acknowledge pause with paused. End with
  done at total or cancelled after cancel, then exit zero. A completed
  job racing cancellation can report done. Errors are failed, storage or
  checkpoint. Unexpected records or unclean exit fail the job.
- At most 128 bytes per packet, 100000 replies, 16 reads per editor frame.
  Send at least once every five seconds while active. A pause has five
  seconds to acknowledge, cancellation two. Deadline 900 seconds including
  pauses. Per-process limits are 1536 MiB address space, 900 CPU seconds,
  64 MiB per file and no core dumps. Linux close_range support is required.
  Workers must separately bound aggregate disk, memory and descendant count.
- Hidden panels continue polling. Leaving Edit, project replacement, unload,
  reload and shutdown discard the channel and terminate the group. Use
  Cancel for a cooperative stop. The host uses nonblocking IPC, then kills
  and reaps the leader at teardown. Deadlines are checked by the editor
  loop, so a blocked editor or abrupt editor process death is outside this
  guarantee. Workers should exit on EOF. No implicit retry.

Run `tests/editor-plugin/worker.py` via guarded Python with the desktop
build and a fresh evidence directory. This uses a fixture with a child
process to check cancellation, invalid messages, hangs and lifecycle.

## ABI 6 — scene authoring (Experimental)
<!-- judas-feature: Experimental | Opt-in | Preview and apply bounded scene edits from an editor plugin -->

Use a development kit with `JUDAS_EDITOR_AUTHOR_ABI` and the matching editor.
The published 2.6 SDK does not provide this interface. From the quick start
above, use a new bundle directory and a project with clear space at the origin.

```sh
mkdir "$dest/room"
cc -std=c11 -shared -fPIC -I"$kit/include" "$kit/examples/Room.c" -o "$dest/room/plugin.so"
echo '{"schema":1,"id":"room","version":1}' > "$dest/room/plugin.json"
unset JUDAS_EDITOR_PLUGIN
panels=$(python3 -B "$kit/bundle.py" "$dest/room")
JUDAS_EDITOR_PLUGINS="$panels" "$sdk/judas_editor" "$project"
```

Enable **room** in **Window → Editor plugins**. Choose **Preview room**
to review a description, then **Discard** or **Apply room**. **Frame floor**
selects the new floor. **Preview stool move** offers an independent edit
when the stool is on the first object page. Apply it, unload the plugin and
Undo twice. Redo twice, save normally and reopen without the plugin.
The Workshop root has six editable visual boxes. No colliders are added.
Each application of Preview room and Apply room creates another room at
the same origin, so avoid applying twice unless you want overlapping objects.

### Scene service v1

Cast the borrowed panel to `const JudasAuthorUI *`. Check `service` and
`size` as in Room.c. All strings, rows and request storage expire when
draw returns. The host owns object IDs and history. Copy values you need.
A zero token means editing is unavailable. Show `blocker` and wait.
The project and scene names are display labels. Never address objects by name.

- Read up to 64 object rows in scene order. `selected_id` identifies the
  primary selection and each row carries its selection bit. For another
  page request READ_PAGE with an absolute zero-based offset below total.
  Read the page on the next draw. Restart scans on a document change.
- Submit one action per draw. Echo the current token and the revision of
  the inspected scene. SELECT and FRAME accept one existing target ID.
  FRAME also selects it. Neither adds history.
- PREVIEW accepts 1–32 ordered edits. The host validates a temporary
  scene. On READY show the proposed changes and offer Apply or Discard.
  This is a data preview, with no temporary objects in the viewport.
  APPLY must use the returned ticket, the current draw token, the original
  revision and count zero. The host rechecks and applies only its stored
  operations. DISCARD drops the preview. Inspect status and message on
  the following draw. REJECTED clears the ticket. Read the scene again.
- CREATE_EMPTY and CREATE_BOX consume next_id in order, including IDs
  allocated by DUPLICATE. Later operations can refer to earlier creations.
  Names for creation and RENAME use 1–200 single-line UTF-8 bytes.
  Specify finite parent-local position in metres, Inspector XYZ rotation
  in degrees and positive scale. SET_LOCAL replaces all three vectors.
  Boxes use positive half extents in metres independent of mesh scale.
- SET_PARENT preserves the local pose. Parent zero detaches. DUPLICATE
  and REMOVE accept individual leaves only. Prefab members, landscape,
  planetary anchors and water owners are outside this first edit surface.
  Normal scene validation still applies. IDs are local to a scene and
  Undo can reuse them. Drop cached intents when the context changes.

Preview and Apply require Edit mode with a loaded project and no competing
document action, active draft or gesture. Changing selection or revision,
entering Play, unloading the plugin or switching project invalidates a pending
preview. External scene changes require reload. A changed batch creates
one ordinary scene Undo entry. Saving stays explicit.

From the engine checkout run the guarded integration check with a fresh
output directory and a native build or matching SDK.

```sh
python3 -B tools/workspace_storage.py run -- python3 -Bu tests/editor-plugin/author.py build/native build/room-check
```

### Component service v1 and contextual tools

Use the matching Experimental kit. Start with the room above at the origin
in a small 3D scene with ordinary downward gravity. Keep the default six
box names and sizes. Build a second bundle and restart the editor.

```sh
mkdir "$dest/physics"
cc -std=c11 -shared -fPIC -I"$kit/include" "$kit/examples/PhysicsRoom.c" -o "$dest/physics/plugin.so"
echo '{"schema":1,"id":"physics","version":1}' > "$dest/physics/plugin.json"
panels=$(python3 -B "$kit/bundle.py" "$dest/physics")
JUDAS_EDITOR_PLUGINS="$panels" "$sdk/judas_editor" "$project"
```

Enable **physics**, select **Floor** and choose **Open Physics room** in
Inspector or search for **Inspect with Physics room** in the command palette.
**Preview physics** prepares one transaction. **Apply changes** adds five
static colliders and a lifted dynamic stool, plus a point light, a monitor
camera and a visible character motor. Undo once to remove the entire change.
Redo, save and Play to see the stool drop. The monitor camera renders to a
texture. For player control, attach your own movement script to Walker.

To bind an asset, select a box and choose an existing material, audio clip
or script in the Asset Browser. **Preview binding** shows which operation
will run. Apply writes a shared material reference, sets a clip at half
volume or appends a script slot. This does not author the asset or initiate
playback. The sample expects at most 64 objects and one selected box. It
recognises the room by unique sibling names and addresses edits by ID.

#### Writing another tool

Check the scene service, then check `author->size >= sizeof(JudasComponentUI)`
before casting and checking `version == JUDAS_COMPONENT_SERVICE_V1`.
The original ABI 6 request layout is unchanged. Older hosts lack the suffix.
Read `rows[i]` alongside `author.objects[i]`. Check the `present` and
`writable` masks separately. A protected row supplies a reason. Supply one
`JUDAS_SET_COMPONENT` operation per component, with the target ID in the
ordinary request and the matching index in `edits` set to one kind and its
fields. Preview, revision checks and Undo work like other scene edits.

| Kind | Supported fields and boundaries |
| --- | --- |
| BOX_RENDER | Box half extents in metres and RGB in [0,1] |
| BOX_BODY | Static or dynamic 3D box, half extents in metres, positive mass in kg. Read collider size from collider_half_extents |
| CYLINDER_BODY / CAPSULE_BODY | Optional ABI 6 bits. Require the matching writable bit. Set radius and straight half_height in metres, mass in kg and dynamic_body (0 or 1). Uses local Y. Create on a free object or edit the same shape. Existing hulls cannot be silently replaced. |
| MOTOR | Capsule radius and half height in metres. Body and motor edits require unit local scale and mutually exclusive motion ownership |
| POINT_LIGHT | Intensity and range in metres for a point light |
| RENDER_CAMERA | Perspective vertical field of view in degrees |
| MATERIAL | First shared material slot on a box |
| EMITTER | Audio asset and volume |
| SCRIPT | Append a registered script once. Read count and first script ID |

Use the selected asset kind and ID or a known project ID. The host checks
local project files and sidecars and compares paths and content hashes on
Apply, including direct material texture maps. Each file is limited to
8 MiB. Script compilation and game behaviour still need Play/export checks.
This is a trusted native plugin interface. All borrowed storage expires
after draw. No new game dependency or automatic project enablement is involved.

Optionally export `judas_editor_tool_v1` with required present and writable
masks. The host copies the descriptor on enable and owns both the Inspector
button and searchable action. They open the same panel for one eligible
selection. The ordinary Window route remains available for inspecting
blockers. Unload removes the routes.

Run the integrated room, rejection, Inspector and relocated game checks
with a fresh directory on a Linux X11 desktop with both backends.

```sh
python3 -B tools/workspace_storage.py run -- python3 -Bu tests/editor-plugin/components.py build/native build/physics-room
```

### Project service v1 (Experimental)

The optional ABI 6 suffix exposes registered assets, project settings and
material authoring. Build the example with the same paths as the room above.

```sh
mkdir "$dest/palette"
cc -std=c11 -shared -fPIC -I"$kit/include" "$kit/examples/Palette.c" -o "$dest/palette/plugin.so"
echo '{"schema":1,"id":"palette","version":1}' > "$dest/palette/plugin.json"
panels=$(python3 -B "$kit/bundle.py" "$dest/palette")
JUDAS_EDITOR_PLUGINS="$panels" "$sdk/judas_editor" "$project"
```

Enable **palette**. In a base project with a saved scene, a box and a
registered texture, try the following. Every proposal needs **Apply
preview**. **Discard** leaves the document and files alone.

1. Choose the texture in Assets. Preview the game icon and the saved
   current scene as startup. Project Settings owns Undo and **Save project**.
2. Preview the texture copy. The example creates **Swatch**. Use its
   selected texture to create **Lagoon**, then make the **Copper** copy
   of Lagoon. The new material has an independent ID and shares the map.
   Choose another asset page if the new selection is beyond the first 64.
3. Select Copper and preview the shared teal draft. In Asset Details
   review the draft, Undo or Redo, then explicitly **Save shared material**
   to change all users. A dirty shared draft blocks another proposal on it.
4. With Copper selected in Assets and the box selected in Scene, preview
   the assignment. This separate Scene transaction has its own Undo.
   Save the scene and reopen without any plugins.

#### Contract and boundaries

Check the author service and its size against `sizeof(JudasProjectUI)`
before reading the project version. The component prefix remains intact.
Asset entries are frame-local and sorted by stable ID. Use
`JUDAS_LIBRARY_PAGE` with the last ID in `edit->after` to advance or
empty to restart. Treat labels as display text. Check availability and
type. The editor owns all paths, validators, metadata and new IDs.

Submit one project operation in `edit` with scene PREVIEW and zero scene
edits. Echo the current token and revision, then use the original ticket
to Apply. The host keeps the proposal and checks the project, scene,
selection, asset IDs, source bytes, sidecars and direct material maps again.
A new asset's proposed `result_id` becomes usable after successful Apply
and the asset rescan. Refresh your view after changes.

- PROJECT_ICON uses a texture ID in source or empty to clear.
  START_CURRENT_SCENE requires a clean, included project scene.
- COPY_TEXTURE copies an existing registered texture by source ID.
  NEW_MATERIAL optionally forks a saved material by source ID.
  DRAFT_MATERIAL requires the shared source ID. Both material operations
  set linear RGB, metallic and roughness. A texture ID replaces the base
  map. Empty preserves it. Other source properties and maps carry forward.
- New assets use a fresh folder under Assets, named with 1–48 ASCII letters,
  digits, hyphens or underscores. Each file is limited to 8 MiB. The Linux
  editor stages outside Assets and publishes the folder with a single
  no-replace rename on the same filesystem. Existing destinations, mods
  and unsupported filesystems are refused. Creation is a persistent asset
  operation outside Scene Undo. No automatic deletion, cross-document
  transaction, arbitrary file import or background save is provided.
- Shared material saves stage and check the bytes before replacement.
  These are optimistic local editing checks. They do not lock other
  processes or guarantee recovery after a power loss.

Run the desktop check with a fresh output folder. It exercises a separate
cold editor process and a relocated dependency-closure export.

```sh
python3 -B tools/workspace_storage.py run -- python3 -Bu tests/editor-plugin/palette.py build/native build/palette-check
```

### Checked JudasJS authoring (Experimental, ABI 6)

Use the matching Linux development kit and an ordinary base project.
Choose a saved test scene with a visible, unparented box near the origin,
no rigid body, and a small library. The sample places that box at world
coordinates (0, 2, 0) on start. Use a project without an Assets/Lift folder.

```sh
mkdir "$dest/lift"
cc -std=c11 -shared -fPIC -I"$kit/include" "$kit/examples/Lift.c" -o "$dest/lift/plugin.so"
echo '{"schema":1,"id":"lift","version":1}' > "$dest/lift/plugin.json"
panels=$(python3 -B "$kit/bundle.py" "$dest/lift")
JUDAS_EDITOR_PLUGINS="$panels" "$sdk/judas_editor" "$project"
```

1. Enable **lift**. Choose **Check new Lift script**. Inspect the proposed
   source, then cancel or **Apply checked change**. Apply creates
   `Lift/behaviour.js` and its stable asset ID together, outside Scene Undo.
2. With that script selected in Assets, **Read selected script**, then
   **Check two metre height**. This example recognises only its own original
   source on the first asset page. Compare saved and proposed text. Apply
   opens an unsaved draft in JudasJS developer tools.
3. Review and **Save source** or **Discard edit**. If you change the draft
   by hand, use **Check project scripts** again after saving. Only the exact
   proposed bytes passed the earlier compilation.
4. Select the box and the Lift asset. **Preview attachment**, apply, Undo
   and Redo. Save the scene. Disable the plugin and Play. Stop returns the
   box to the authored pose. An export uses the ordinary compiled game path.

#### Script service v1

Check the ABI 6 prefix size against `sizeof(JudasScriptUI)` and then
`version` against `JUDAS_SCRIPT_SERVICE_V1`. Echo the current author token
and revision. Use one operation per draw with zero scene edits. All
strings and the write buffer are borrowed for that draw only.

- For a revision, request `JUDAS_SCRIPT_READ` with a stable script ID.
  Read `original` and `source_id` on the next draw. Keep the same ID
  for `JUDAS_SCRIPT_CHECK`. For creation, leave the ID empty and supply a
  fresh simple folder name following the project service rules.
- Write 1–65,536 UTF-8 bytes without embedded zeroes into `edit->buffer`
  and set its byte length. The host overlays the proposal on registered
  scripts using their logical paths. Native Play's compiler checks syntax,
  imports and linking asynchronously, without calling game constructors or
  callbacks. The editor never auto-attaches, starts Play or reloads scripts.
- While `JUDAS_SCRIPT_CHECKING`, wait or request `JUDAS_SCENE_DISCARD`.
  Display `diagnostic` for compiler errors or full-world restore advice
  (up to 4096 bytes). On READY show the proposed change and let the user
  decide. Apply with the matching preview ticket. The project service
  result ID identifies the saved new asset after rescan or the existing
  asset whose draft opened. Close, unload or change context to cancel.
- Registered input is bounded to 64 modules, 1 MiB each and 2 MiB combined,
  including the proposed replacement. These are current source-check service
  limits. They do not set a project size limit or a ceiling for future Crea
  tooling. A check times out after 90 seconds.
  The normal compiler cache and exclusive compiler lock apply. Wait for an
  active build to finish before retrying. Local checks compare script bytes,
  metadata, project and document state. Rescan externally added assets first.
  An open source edit blocks new checks. Existing script writes use the
  normal explicit source save and reject a changed source or identity.
  Native plugins remain trusted. Successful checks cannot certify gameplay.

Run the guarded desktop check with a fresh directory. It includes stale
input controls, cancellation, reload, cold Play, Stop and relocated exports.

```sh
python3 -B tools/workspace_storage.py run -- python3 -Bu tests/editor-plugin/lift.py build/native build/lift-check
```

### Outdoor authoring (optional ABI 6 service v1)

Check the author prefix size against `sizeof(JudasOutdoorUI)` before reading
its version. See the [Outdoor sample](../tools/editor-plugin/Outdoor.c).
Fill the host's zeroed outdoor edit, set the project edit operation to
`JUDAS_OUTDOOR` and preview with zero object edits. Inspect the message and
apply the ticket or discard it. Each operation is a separate scene Undo.
Save the scene explicitly. Undo retains immutable cooked assets for Redo.

| Operation | Inputs and effect |
| --- | --- |
| JUDAS_RAISE | One world point inside an upright planar terrain root, radius and positive strength in metres. Keep clear of tile rims. |
| JUDAS_PLANET_HEIGHT | Planet root, one local radial direction, half width up to 128 m and signed height up to 10 m. Rebind projected patches. |
| JUDAS_ROAD | Owner zero, 2–16 world positions and 1–30 m width. New open road with collision at supplied heights. Check clearance yourself. |
| JUDAS_POND | Planar root, 3–16 convex world XZ vertices, bank width, depth and surface Y. Cuts a new Basic pond. |
| JUDAS_HUD | Independent root without UI, registered UI asset ID. Binds the document under the name `ui_<asset ID>`. |
| JUDAS_NAV_LINK | Independent root without a link, two local endpoints and 0.01–5 m tolerance. Bake navigation and implement traversal separately. |

Use a clean base project. Terrain reads use the Water Brush's fresh-bed
restrictions (up to 513 × 513, no volume cuts or existing lake recipe).
Coordinates are bounded to ±100,000 per axis. Direct local asset inputs
and their metadata are checked again on Apply (8 MiB per file). Finish
pending tools and UI drafts first. A changed scene, selection, project
or referenced terrain/UI file invalidates the proposal. Preview validates
the recipe without cooking. Apply may still fail during publication, for
example on a full disk. Unreferenced cook products can remain. There is
no transaction spanning multiple requests, navigation baking, UI element
editing, road grading or Advanced water authoring in this service.

The fixture targets Highlands and its planetary counterpart. The desktop
test prepares an unbound Explorer and adjusts its UI lookup for the generated
binding. It uses the SDK example and headers, then closes the plugin editor
and tests the planar result in a fresh editor and a relocated game.

```sh
python3 -B tools/workspace_storage.py run -- python3 -Bu tests/editor-plugin/outdoor.py build/native build/outdoor-check
```

### Supervised navigation tasks (Linux, optional ABI 6 service v1)

The [Routes panel](../tools/editor-plugin/Routes.c) uses the selected enabled
Navigation Surface. Check the author prefix size before reading `JudasTaskUI`.
Set `*start_kind` and submit `JUDAS_START_TASK` with the current token and
revision. The editor launches its own worker with a private memory file.
There are no executable, shell, file path or command-line fields for plugins.

- **Check sources** (`JUDAS_CHECK_NAVIGATION`) collects geometry from the
  current scene and reports completion. Walkability requires a real bake.
- **Bake navigation** (`JUDAS_BAKE_NAVIGATION`) also rasterizes and prepares
  the surface. During `JUDAS_TASK_RUNNING`, `completed` counts stages out
  of three. Discard cancels. A successful bake yields a layer count and a
  preview ticket. Apply publishes a fresh navigation asset and binds it.
  Undo restores the previous binding. Save the scene separately. As with
  material creation, published files survive Undo.
- Switching selection, editing the scene, leaving Edit, hiding the panel
  or unloading invalidates the job. Apply checks the scene, project settings,
  project file and asset root again. On a rejected result, start again.

This version supports a clean base project with up to 256 objects and
primitive box, compound box or sphere collision. Use the specialist tools
for prefabs, external mesh collision, planets and live landscape navigation.
The service admits up to 1,048,576 horizontal cells subject to the baker's
own limits, 2 MiB of scene and settings, 8 MiB of output and a 1.5 GiB
worker address space. The supervisor enforces a 15 s wall deadline and
5 s heartbeat. A long single stage can time out. Snapshot creation and
final publication run on the editor thread. Native plugins remain trusted.

Run both the public consumer and the shared supervisor failure controls
with fresh output directories.

```sh
python3 -B tools/workspace_storage.py run -- python3 -Bu tests/editor-plugin/routes.py build/native build/routes-check
python3 -B tools/workspace_storage.py run -- python3 -Bu tests/editor-plugin/worker.py build/native build/worker-check
```

### Game Builder walkthrough (ABI 6)

**Beacon Run** is a deterministic example of an external tool authoring a
small game. Its [starter](../tools/editor-plugin/beacon_starter.py) calls
the SDK scene author to make an empty scene. It supplies WASD and R input
bindings, a startup scene, the SDK font and licence, and a blank status
label. It supplies zero objects, scripts, level geometry or rules.

Use a fresh working directory and set `sdk` to the absolute Linux SDK path.
Review the [sample source](../tools/editor-plugin/GameBuilder.c) before
enabling this trusted native plugin.

```sh
kit="$sdk/share/judas/editor-plugin/v1"
python3 -B "$kit/examples/beacon_starter.py" "$sdk" "$PWD/Beacon"
mkdir builder
cc -std=c11 -Wall -Werror -shared -fPIC -I "$kit/include" "$kit/examples/GameBuilder.c" -o builder/plugin.so
echo '{"schema":1,"id":"builder","version":1}' >builder/plugin.json
panels=$(python3 -B "$kit/bundle.py" "$PWD/builder")
JUDAS_EDITOR_PLUGINS="$panels" "$sdk/judas_editor" "$PWD/Beacon/Beacon.judasproj"
```

Enable **Game Builder** from the editor plugin menu. Preview and apply
the arena, check and apply the rules, preview and apply the HUD, then read
the rules and preview and apply their attachment. Save. Arena and component
edits support scene Undo. The new script stays on disk independently.
The presence-only `JUDAS_BOUND_UI` bit lets the panel recover the binding
step after Undo. Finish the sample before changing object names or IDs.

Reopen without the plugin. Try moving Beacon in the Inspector. The script
reads the authored position at startup. Press Play and steer the blue
courier with WASD, collect gold, then enter the green dock. Red ends the
run. R restarts. This single-round starter sets `save-mode "off"`. It has no
checkpoint or full-world restore path. Stop and edit the ordinary scene or the generated
`Assets/Beacon/behaviour.js`. Use the normal Linux exporter to ship it.

```sh
"$sdk/judas_editor" "$PWD/Beacon/Beacon.judasproj"
"$sdk/judas_export" --native "$PWD/Beacon/Beacon.judasproj" "$PWD/build-game"
mv build-game relocated-game
./relocated-game/judas
```

The [qualification driver](../tests/editor-plugin/game_builder.py) takes
`build`, `cold` or `play` followed by SDK and working directory paths.
Copy the driver outside the checkout. Hide the source for every stage,
the bundle for cold reopen and the SDK, bundle and editable project for
standalone gameplay. The driver activates panel controls and checks source
hashes, Undo, cold Play and actual input-driven failure, delivery and reset.

This is a one-scene game with scripted proximity rules. HUD layout and
input bindings are prepared inputs. The plugin uses the current scene,
component, source and HUD-binding services. It does not create arbitrary
UI layouts, grade roads, bake terrain navigation or launch exports.
Specialist services and supervised static navigation have separate tests.

### Delayed replies and panel input (optional ABI 6 extensions)

After checking the scene service, test each suffix independently before
reading it. Older hosts can still handle immediate requests. Leave delayed
authoring disabled if the context service is missing.

```c
const JudasAuthorUI *a = (const JudasAuthorUI *)panel;
const JudasContextUI *c = (const JudasContextUI *)panel;
if (a->size < sizeof(*c) || c->version != JUDAS_CONTEXT_SERVICE_V1) return 1;
const JudasTextUI *t = (const JudasTextUI *)panel;
if (a->size >= sizeof(*t) && t->version == JUDAS_TEXT_SERVICE_V1 && t->input_text)
    t->input_text("Prompt", state->prompt, sizeof state->prompt);
```

Keep a writable, NUL-terminated single-line UTF-8 array in plugin state
(2–4096 bytes including NUL). Use a stable unique label up to 96 bytes.
The editor draws the normal text field and handles focus, caret and editing.
The callback returns 1 on edit, 0 unchanged or −1 for invalid input. Only
call it during draw. The host retains no pointer to your buffer.

Capture a nonzero `c->context_epoch` and `a->revision` when starting work.
Compare both again in the draw submitting Preview. Drop mismatches and
reject zero (editing blocked). Use that draw's fresh token and the normal
Preview/Apply ticket. Never persist epochs or compare them across processes.
They are opaque and stable across eligible draws until project replacement,
scene open/reload, selection change or leaving Edit, including while hidden.
Returning to the original object cannot recover its old epoch. A document
edit can still change revision without changing context.
