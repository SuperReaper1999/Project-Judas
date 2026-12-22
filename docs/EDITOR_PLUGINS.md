# Trusted editor panels (Experimental, Linux)

This development API adds one optional dockable panel to a source-built
editor. Use a build containing the plugin host. The frozen 2.4 SDK predates it.

**Enable only native code you trust.** The library runs in the editor process
with your permissions. Even library constructors run before ABI validation.
A crash, memory corruption or an infinite loop can take down the editor.
There is no sandbox. Never point the loader at an untrusted project or mod.

## Try the counter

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

1. Choose **Window → Editor plugin → Enable trusted plugin**. Check the
   absolute path before enabling. Drag **Example counter** by its tab to dock.
2. Click **Add one**. Close the panel and select **Show panel**. The count
   survives hiding. **Reload** destroys the instance and starts at zero.
   Replace a library by renaming a complete new file as above. Never truncate
   a mapped file. Reload failures leave the panel disabled.
3. **Disable and unload** releases the instance. Exit and launch without
   `JUDAS_EDITOR_PLUGIN` to remove the menu entirely. No project settings or
   enablement are saved. The editor does not scan project directories.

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
threads running or throw across the ABI. Inspect **Window → Editor plugin**
for load or callback errors.

Only the editor target includes the host. The sample is built separately.
Games do not load these libraries. ABI 1 has no document access.

## ABI 2 — review one selected object

Build `tools/editor-plugin/Review.c` using the counter instructions, replacing
`Counter.c` with `Review.c` and `counter` with `review` in both filenames
and the launch path. Enable the panel from **Window → Editor plugin**.
In Edit mode select one object, then choose **Mark for review**. The panel
adds `Review - ` to its name once. Renaming can affect scripts that look up
objects by name. Try this on a test scene. Undo and Redo work after unloading.
Use the ordinary scene Save command to keep the change.

Use `JUDAS_EDITOR_SELECTION_ABI` for the ABI 2 descriptor. The host accepts
both versions. Older hosts reject version 2. The ABI 1 callback signature stays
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

## Focused check

After building the editor, run the following from the source root.

```sh
python3 tools/workspace_storage.py run -- bash tests/editor-plugin/check.sh "$build"
```

The test docks the panel, clicks the counter and checks reload and failure
recovery in an in-memory ImGui context. Also check manual docking in the
editor and launch a relocated game with the sample absent before qualifying.


For both supported ABIs on a Linux desktop with X11 and Vulkan, supply a
fresh output directory outside any game project. The test uses the Delivery
scene, saves to that directory and opens the result in a fresh editor without
the plugin. It also checks rejected commands with and without a project.

```sh
python3 tools/workspace_storage.py run -- bash tests/editor-plugin/editor.sh "$build" "$output"
```
