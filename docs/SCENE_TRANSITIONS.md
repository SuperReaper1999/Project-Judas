# Replace a scene or add a region

Register both destinations and decide which state outlives the current world. Try A to B and back. Wait for the new owner before resolving handles. Use additive residency when the active world must remain alive.

## Registry and authoring

The existing project `scenes-dir` registers its saved `.judas` files recursively;
the configured startup scene is also registered. Paths are canonicalized inside
the project root; requests must exactly match a registered project-relative path.
Absolute paths, traversal and unknown names are rejected. The API is main/runtime-thread only. The registry is captured
at session start. Restart Play to discover newly added scene files. Project settings
shows the runtime scene list and existing startup-scene selection.
Check the [export inclusion policy](SCALABILITY.md#export-policy-and-inclusion-report) and open each destination from a relocated package. A scene available in the project may be absent from a restricted export.

## Lifetime and failure

The first valid request wins until the outer frame boundary. Later valid requests
in the same frame do not replace it. Unknown requests throw a useful JS error
without queuing. After simulation, callback delivery, UI and rendering finish,
Application and editor Play use the same `SceneSession::Apply` operation.

When the appearance catalog contributes to the save fingerprint, Judas
streams the current contents of every registered material, environment,
texture and mesh. Scripts can assign any of these after loading. World
construction can hash independent files on up to four lanes, including the
calling thread. It combines digests and reports failures in asset ID order.
Startup with a progress callback still reads one file at a time to keep
splash updates on the calling thread. No digest is reused across builds.

Loading/building and ordinary player construction are checked in an unstarted
candidate before ending the live scene. A malformed/unbuildable candidate reports
its error and leaves the live scene intact. On success, old scripts stop, scene UI
and audio stop/release, InteractivePlay detaches, and the old RuntimeWorld is destroyed.
The freshly constructed world begins normally. No additive worlds are simulated.
Requests during outgoing destruction callbacks are rejected. Force/physics order
and event generation are unchanged.

The project Reset action queues a real reload from the saved authored file; save
editor edits before testing reload. World entities, spawned prefabs,
script heaps/state, UI, audio, particles and contact history are fresh. Direct
non-project reference harnesses retain their existing manual reset operation.
Editor Stop discards the played world/session and keeps its original authored
document unchanged, even after playing other scenes.

## Session and saves

Session values are detached JSON copies, not live JS objects or entity handles.
Values support null, booleans, finite numbers, strings, arrays and plain objects.
scripting validation limits apply: depth 16, 4096 nodes, no accessors/cycles/functions;
the session is bounded to 256 keys and 64KiB total key/value bytes, key length 128.
Update nested data by getting a copy, editing it, and setting it again.

The store belongs to one project runtime/Play session and is destroyed on exit,
project change or Stop. Scene changes/reloads retain it. It is not automatically
saved, and scene-local script persistence never migrates to another scene.

Transitions load the authored baseline without automatically applying saved deltas
(reload must reset runtime state). Initial startup's existing save overlay is
unchanged. F6/F7 target the new current scene's save path; FTFT1 strict authored
baseline validation is unchanged. `JUDAS_WORLD_STATE=none` disables saves for the
whole standalone run; a custom initial override applies to initial startup only.
