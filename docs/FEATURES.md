# Choose an engine capability

**Included** identifies the normal path. **Opt-in** means an author must
enable or configure it. **Example** points to editable game code. Check the
linked guide for its platform, asset and runtime constraints.

<!-- judas-release-status:start -->
Source identity is **Judas Engine Alpha v2.7.0** (`2.7.0-alpha.1`).
[Source notes](ALPHA_V2_7_0_NOTES.md) · [Published packages](https://github.com/SuperReaper1999/Project-Judas/releases) ·
[Support boundaries](ALPHA_SUPPORT_MATRIX.md).

Recorded release [v2.7.0-alpha.1](https://github.com/SuperReaper1999/Project-Judas/releases/tag/v2.7.0-alpha.1) from [`cdac5d23`](https://github.com/SuperReaper1999/Project-Judas/commit/cdac5d23fb7c8533ed992908db1ca41a8d171c23).
Rows link to release notes and the current guide. Experimental means the
catalogue has no recorded release for that entry. Check your SDK version.

| Availability | Use | Task and owning guide |
|---|---|---|
| [2.2.0-alpha.1](ALPHA_V2_2_0_NOTES.md) | Included | [Compile JudasJS to C++ for Play and Export](judasjs/compiled-projects.md) |
| [2.2.0-alpha.1](ALPHA_V2_2_0_NOTES.md) | Opt-in | [Tune a running script with Live Inspector](EDITOR_GUIDE.md#tune-a-running-script) |
| [2.3.0-alpha.1](ALPHA_V2_3_0_NOTES.md) | Opt-in | [Ask for permissions and use foreground location](ANDROID.md#per-game-permissions) |
| [2.3.0-alpha.1](ALPHA_V2_3_0_NOTES.md) | Included | [Choose full world, progress only or no saves](PERSISTENCE.md) |
| [2.4.0-alpha.1](ALPHA_V2_4_0_NOTES.md) | Opt-in | [Author parallax and geometric displacement](MESH_RELIEF.md) |
| [2.4.0-alpha.1](ALPHA_V2_4_0_NOTES.md) | Opt-in | [Draw roads, junctions and railways](ROAD_SPLINES.md) |
| [2.4.0-alpha.1](ALPHA_V2_4_0_NOTES.md) | Opt-in | [Replicate runtime actors and restore a dedicated checkpoint](NETWORKING.md) |
| [2.4.0-alpha.1](ALPHA_V2_4_0_NOTES.md) | Opt-in | [Shape lakes, rivers and coasts with Water Brush](PROJECT_SETTINGS_AND_WATER.md#terrain-v2-lake-basic-water) |
| [2.5.0-alpha.1](ALPHA_V2_5_0_NOTES.md) | Opt-in | [Install trusted Linux editor panels and workers](EDITOR_PLUGINS.md) |
| [2.5.0-alpha.1](ALPHA_V2_5_0_NOTES.md) | Included | [Orbit a selection and edit landscape brushes](EDITOR_GUIDE.md#move-around-and-author-objects) |
| [2.5.0-alpha.1](ALPHA_V2_5_0_NOTES.md) | Opt-in | [Run bounded seeded physics experiments](PHYSICS_RUNNER.md) |
| [2.6.0-alpha.1](ALPHA_V2_6_0_NOTES.md) | Opt-in | [Blend a baked local reflection near a doorway](MATERIALS.md#local-reflections-on-a-pbr-worktop) |
| [2.6.0-alpha.1](ALPHA_V2_6_0_NOTES.md) | Opt-in | [Check local host status and checkpoint on clean shutdown](NETWORKING.md#local-dedicated-status-on-linux) |
| [2.6.0-alpha.1](ALPHA_V2_6_0_NOTES.md) | Opt-in | [Check support and request a guarded motor return](judasjs/animation-ragdolls.md#guarded-recovery) |
| [2.6.0-alpha.1](ALPHA_V2_6_0_NOTES.md) | Included | [Choose gravity and inspect entity overrides](GRAVITY_SELECTION.md) |
| [2.6.0-alpha.1](ALPHA_V2_6_0_NOTES.md) | Opt-in | [Drive roll and skid feedback from loaded wheels](judasjs/wheels.md#surface-feedback) |
| [2.6.0-alpha.1](ALPHA_V2_6_0_NOTES.md) | Included | [Find commands, edit in context and review pending drafts](EDITOR_RENATUS.md) |
| [2.6.0-alpha.1](ALPHA_V2_6_0_NOTES.md) | Opt-in | [Grade adjacent tiles, lift a road or move a linked junction](ROAD_SPLINES.md#fit-a-route-to-a-landscape) |
| [2.6.0-alpha.1](ALPHA_V2_6_0_NOTES.md) | Opt-in | [Prepare and verify an offline Linux game patch](GAME_PATCHING.md) |
| [2.6.0-alpha.1](ALPHA_V2_6_0_NOTES.md) | Opt-in | [Read named contact surfaces including terrain paint](judasjs/physics.md#gravity-physical-materials-and-runtime-joint-configuration) |
| [2.6.0-alpha.1](ALPHA_V2_6_0_NOTES.md) | Opt-in | [Route obstructed sound through an opening](AUDIO_AUTHORING.md#sound-through-a-doorway) |
| [2.6.0-alpha.1](ALPHA_V2_6_0_NOTES.md) | Opt-in | [Trigger supported footsteps and landing dust](judasjs/effects-camera.md#motor-footsteps-and-landing-dust) |
| [2.6.0-alpha.1](ALPHA_V2_6_0_NOTES.md) | Example | [Try persistent memories, conversations, promises and daily routines](GAME_AI.md) |
| [2.6.0-alpha.1](ALPHA_V2_6_0_NOTES.md) | Opt-in | [Tune wet materials, automatic cover and drying](EDITOR_GUIDE.md#wet-surfaces) |
| [2.7.0-alpha.1](ALPHA_V2_7_0_NOTES.md) | Opt-in | [Preview and apply bounded scene edits from an editor plugin](EDITOR_PLUGINS.md) |

Source identity and publication are separate. The
[publication record](RELEASE_STATUS.json) is a dated receipt.
Check the release page for subsequently published packages.
<!-- judas-release-status:end -->

## What to expect in a project

Start with an [editable scene](FIRST_PROJECT.md), add [gameplay](JUDASJS.md)
and check a [relocated export](EXPORTS.md). For exact callable methods see
the [API inventory](judasjs/API_INVENTORY.md). A native C++ service may have
no script binding. Project examples in the source tree can depend on assets
outside the installed kit. See the [SDK inventory](../packaging/sdk-inventory.json).

## Evidence and limits

Use the [support matrix](ALPHA_SUPPORT_MATRIX.md) for deployment targets
and [current findings](CURRENT_FINDINGS.md) for known issues. The catalogue
below groups the technical references by the task they support.

## Platforms, tooling and delivery

- **Included:** Linux x86-64 editor, standalone runtime and matching SDK;
  Ubuntu 24.04 reference. OpenGL is the default; Vulkan is selectable.
  Editor window detachment has distinct backend/session requirements.
  [Linux](LINUX_BASELINE_BUILD.md) · [Vulkan](VULKAN_INTEGRATION.md)
- **Included:** relocatable Linux exports that stage cooked assets and runtime
  dependencies; mod output is separate. SDK tools cover scene, navigation,
  environment, deformable, collision, terrain and model authoring/cooking,
  exports, scripts, saves and dedicated servers. The editor can check published
  updates without installing them, and startup presentation has a bounded
  cooked frame stream and fallback.
  [Exports](EXPORTS.md) · [Distribution](DISTRIBUTION.md) · [Editor](EDITOR_GUIDE.md) · [Startup](STARTUP_LOADING.md)
- **Opt-in:** Android APK and browser exports target games. The Linux editor
  and SDK remain the official desktop workflow. Check each guide for build
  prerequisites, device coverage and platform limits.
  Windows maintenance, qualification and official packaging have ended;
  historical packages and independent build notes remain. No official macOS,
  iOS or console pipeline.
  [Android](ANDROID.md) · [Browser](BROWSER_SUPPORT.md) · [Windows](WINDOWS.md)

## Authoring, scripting and diagnostics

- **Included:** 2D/3D authoring, hierarchy, inspectors, asset browser, undo/redo,
  prefab overrides and Scene/Game views. Play/Stop shares the native runtime;
  scene authoring and live simulation are distinct. Model import covers
  FBX, glTF/GLB and OBJ, reimport recipes, animation takes, material overrides,
  LOD and cooked render/collision assets. Check older manual UV flips when
  reimporting with [2.4 or later](ALPHA_V2_4_0_NOTES.md#build-the-world).
  [Editor](EDITOR_GUIDE.md) · [Models](MODEL_IMPORT.md) · [Assets](ASSET_PIPELINE.md)
- **Included:** sprites, orthographic/pixel-perfect cameras, sorting, sprite
  sheets and events, layered tilemaps with collision, separate planar bodies
  and queries, and static one-way platforms. Editable top-down, side-view and
  grid-RPG workflows. Planar and 3D bodies cannot share a physics world.
  [2D quick start](2D_QUICKSTART.md) · [Traversal](2D_TRAVERSAL.md)
- **Included:** Compiled JudasJS modules with typed declarations, ordered frame/fixed/UI/
  presentation callbacks, authored properties, signals and script debugging.
  Deliberate reload can retain selected JSON state or reject an invalid edit.
  [Play and Export](judasjs/compiled-projects.md) compile registered JudasJS
  to C++. Linux authoring uses Node.js. Standalone games need neither Node.js
  nor QuickJS to execute scripts. Unsupported code produces a build diagnostic.
  Only [eligible independent work](judasjs/compiled-projects.md#experimental-multicore-scripting) can run in parallel. The API inventory
  checks public members separately from gameplay behaviour.
  [JudasJS](JUDASJS.md) · [API inventory](judasjs/API_INVENTORY.md) · [Debugging](SCRIPT_DEBUGGING.md)
- **Included:** runtime test harness with scripted inputs, physics event inspection, CPU/GPU
  profiling and discarded-simulation accounting.
  [Harness](TEST_HARNESS.md) · [Physics event debugger](PHYSICS_EVENT_DEBUGGER.md) · [Profiler](PROFILER.md)

## Rendering, effects and presentation

- **Included:** Renderer V2 materials, LOD, skinning and secondary camera
  targets; Lucifer cascaded sunlight, bounded point/spot shadows and gameplay
  light exposure. Off-axis projection and oblique clipping make portal views
  possible, not general teleportation or recursive portal rendering. Native
  Since [2.3](ALPHA_V2_3_0_NOTES.md#editor-and-rendering), camera and shadow
  visibility are evaluated separately. An off-camera building can cast a shadow.
  [Renderer](RENDERER_V2.md) · [Lucifer](LUCIFER_V2.md) · [Camera targets](CAMERA_TARGETS.md)
- **Included:** CPU/GPU particle paths, CPU fallback and budgeted collision or
  impact delivery. Graffiti Workshop paints on actual droplet contacts and
  uses project code for persistence; this is not a built-in decal painter.
  Hair and fur supports fitted patches and bounded guide contacts. Check the [performance limits](ALPHA_SUPPORT_MATRIX.md).
  [Particles](PARTICLES_V2.md) · [Graffiti](../projects/graffiti_workshop/README.md) · [Hair and fur](HAIR_AND_FUR.md)
- **Included:** runtime UI with player focus, input, virtual lists, drag/drop,
  item transfers and live model previews; Unicode localisation and RTL.
  Buffered and streamed audio, spatial routing and optional Doppler,
  obstruction and reverb. Inventory and equipment policies remain game-owned.
  [UI](RUNTIME_UI.md) · [Transfers](UI_TRANSFERS_AND_PREVIEWS.md) · [Localisation](LOCALIZATION.md) · [Audio](AUDIO_STREAMING.md)

## Physics, animation and vehicles

- **Included:** MK2 owns rigid bodies, contacts, CCD, kinematic motion, joints,
  sleeping, layers, sensors/events and filtered/batched queries. CharacterMotor
  provides capsule motion, steps and moving/rotating support with carry
  velocity, not motor-to-motor blocking. Exceptional physics costs are
  workload-dependent.
  [Physics](PHYSICS_V2.md) · [Queries](PHYSICS_QUERIES.md) · [CharacterMotor](CHARACTER_MOTOR.md)
- **Included:** skeletal layers, root motion, timeline events, import-time
  retargeting, IK, ragdolls and physical animation. Bounded balance/corrective
  steps use real supports with explicit character-motor handoff; not a general
  get-up system or skeletal keyframe editor.
  [Animation](ANIMATION_WORKFLOW.md) · [Retargeting](ANIMATION_RETARGETING.md) · [Balance](BALANCE.md)
- **Included:** finite-width wheels, suspension, tyres, brakes, towing and
  combustion/electric powertrains. Authored physical section hulls can carry
  wheels and drive links, yield or fracture under load, and support independent
  finite-mass panels and breakable mounts. Detached material retains its physics.
  [Vehicles](VEHICLES_V2.md) · [Powertrains](POWERTRAINS.md) · [Deformable authoring](DEFORMABLES_V2_AUTHORING.md)
- **Representation limits.** A connected hull uses physical section bodies.
  The [optional hull path](CHALLENGER_CRUMPLING_CHECKPOINT.md) requires a
  matching build and specific inputs. Neither path is a general continuous
  deformation model. Native constraint batches require C++ integration.
  [Connected hulls](DEFORMABLES_V2_AUTHORING.md#connected-vehicle-hulls) · [Native constraint batch](PHYSICAL_CONSTRAINT_BATCH.md)

## Worlds, simulation and state

- **Opt-in:** [Utility AI](GAME_AI.md) scores game-provided candidates.
  The game owns action callbacks and relationship policy. The
  [Community Workshop](../tests/living_world/README.md) uses separate projects
  and save identities for its examples. Village Shifts combines a promise,
  hunger, work and sleep for two villagers. Village Store adds a council vote
  and a shared ration. Village Harvest adds production and hunger-based rationing.
  Market Day adds bilateral barter. Harvest Pact links crops, meals, promises,
  trust and trade in one save. Valley Survey advances distant settlements in
  bounded fixed-step batches on surveyed paths.

- **Included:** Terrain V2 heightfields, sculpt/paint, local excavation and
  runtime edits, collision, LOD and residency. Planetary charts and supported
  origin shifts, navigation bakes with bounded updates, and baked maps/minimaps
  with markers. Baked maps do not automatically reflect arbitrary live edits.
  [Terrain](TERRAIN_V2.md) · [Planetary terrain](PLANETARY_TERRAIN.md) · [Navigation](NAVIGATION.md) · [Maps](WORLD_MAPS.md)
- **Included within authored limits:** local gravity fields, mutual celestial
  gravity, atmospheric density/pressure and drag, and an optional
  full/coarse/dormant fidelity policy. Authored weather includes wind, fog,
  rain, snow, thunder and tornadoes. Combustion separately models fuel, oxygen
  and heat under its bounded rules; there is no general weather/fire solver.
  [Gravity](GRAVITY_SELECTION.md) · [Scalability](SCALABILITY.md) · [Weather](WEATHER.md)
- **Included:** Basic Water and separately controlled swimming. **Opt-in:**
  Advanced Fluids V2 grid flow, pumps/drains, bounded physical buoyancy and
  separate water presentation with refraction/underwater attenuation. Respect
  composition limits for authored gravity and supported interacting shapes.
  [Water settings](PROJECT_SETTINGS_AND_WATER.md) · [Advanced Fluids](ADVANCED_FLUIDS_V2.md) · [Water rendering](WATER_V2_PRESENTATION.md)
- **Included:** local actions/rebinding, assigned devices and per-player views
  sharing one simulation, focus, touch and capability-gated rumble. Saves cover
  supported participants only, with world transitions, owned region streaming,
  bounded script state, explicit forward migration and previous-good recovery.
  [Input](INPUT.md) · [Local players](LOCAL_MULTIPLAYER.md) · [Streaming](WORLD_STREAMING.md) · [Save evolution](SAVE_EVOLUTION.md)
- **Opt-in:** trusted-session listen/dedicated networking with authored-root
  replication, supported runtime prefab replication, dedicated checkpoints
  and client interpolation. Do not assume prediction, rollback
  or safety on the public internet. Local mods and curated game kits are
  subject to the game's declared contract; executable mods are trusted code.
  [Networking](NETWORKING.md) · [Modding](MODDING.md)
