# Judas Engine feature index

Release snapshot: [Judas Engine Alpha v2.1.0](ALPHA_V2_1_0_NOTES.md).
This index describes engine and SDK capabilities, not every JudasJS method or
every combination of features. The [support matrix](ALPHA_SUPPORT_MATRIX.md)
sets platform policy; [development readiness](DEVELOPMENT_READINESS.md) records
what was actually tested. See the [developer index](README.md) for workflows.

- **Included:** available in the release's native Linux engine or tools, within
  the linked contract. It does not imply human acceptance of every workload.
- **Opt-in:** requires project configuration, deliberate authoring, or a
  separately enabled build path. The associated guide owns its limits.
- **Experimental, source-only or historical:** not a supported release claim.
  Examples shipped in the SDK are identified by the
  [SDK inventory](../packaging/sdk-inventory.json) in the source checkout.
  Some linked source tests and examples are not installed by the SDK.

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
- **Not officially supported:** Android APK and Experimental browser exports
  are opt-in game delivery paths, not qualified releases or editor platforms.
  Windows maintenance, qualification and official packaging have ended;
  historical packages and independent build notes remain. No official macOS,
  iOS or console pipeline.
  [Android](ANDROID.md) · [Browser](BROWSER_SUPPORT.md) · [Windows](WINDOWS.md)

## Authoring, scripting and diagnostics

- **Included:** 2D/3D authoring, hierarchy, inspectors, asset browser, undo/redo,
  prefab overrides and Scene/Game views. Play/Stop shares the native runtime;
  scene authoring and live simulation are distinct. Model import covers
  FBX, glTF/GLB and OBJ, reimport recipes, animation takes, material overrides,
  LOD and cooked render/collision assets.
  [Editor](EDITOR_GUIDE.md) · [Models](MODEL_IMPORT.md) · [Assets](ASSET_PIPELINE.md)
- **Included:** sprites, orthographic/pixel-perfect cameras, sorting, sprite
  sheets and events, layered tilemaps with collision, separate planar bodies
  and queries, and static one-way platforms. Editable top-down, side-view and
  grid-RPG workflows. Planar and 3D bodies cannot share a physics world.
  [2D quick start](2D_QUICKSTART.md) · [Traversal](2D_TRAVERSAL.md)
- **Included:** Compiled JudasJS modules with typed declarations, ordered frame/fixed/UI/
  presentation callbacks, authored properties, signals and script debugging.
  Deliberate reload can retain selected JSON state or reject an invalid edit.
  No Node/DOM runtime, shipped JS-to-native compiler or general parallel script
  execution. The API inventory maps public members, not independent features.
  [JudasJS](JUDASJS.md) · [API inventory](judasjs/API_INVENTORY.md) · [Debugging](SCRIPT_DEBUGGING.md)
- **Included:** runtime test harness with scripted inputs, physics event inspection, CPU/GPU
  profiling and discarded-simulation accounting. Synthetic tests are not
  physical-device or human acceptance.
  [Harness](TEST_HARNESS.md) · [Physics event debugger](PHYSICS_EVENT_DEBUGGER.md) · [Profiler](PROFILER.md)

## Rendering, effects and presentation

- **Included:** Renderer V2 materials, LOD, skinning and secondary camera
  targets; Lucifer cascaded sunlight, bounded point/spot shadows and gameplay
  light exposure. Off-axis projection and oblique clipping make portal views
  possible, not general teleportation or recursive portal rendering. Native
  Vulkan mesh experiments are not blanket release qualification.
  [Renderer](RENDERER_V2.md) · [Lucifer](LUCIFER_V2.md) · [Camera targets](CAMERA_TARGETS.md)
- **Included:** CPU/GPU particle paths, CPU fallback and budgeted collision or
  impact delivery. Graffiti Workshop paints on actual droplet contacts and
  uses project code for persistence; this is not a built-in decal painter.
  Hair/fur patches and bounded guide contacts are implemented; visual human
  acceptance remains open.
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
- **Not included:** a continuously deforming single chassis whose changing
  shape alters the impact that causes the crush. The shipped connected hull
  is a graph of physical section bodies. Post-impact collider shortening, by
  itself, does not establish same-impact coupling. The opt-in native constraint
  batch is experimental, not a public JudasJS API, arbitrary-time CCD, or
  whole-world rollback.
  [Connected hulls](DEFORMABLES_V2_AUTHORING.md#connected-vehicle-hulls) · [Native constraint batch](PHYSICAL_CONSTRAINT_BATCH.md)

## Worlds, simulation and state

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
  replication and client interpolation, not prediction/rollback or a
  hostile-internet security guarantee. Local mods and curated game kits are
  subject to the game's declared contract; executable mods are trusted code.
  [Networking](NETWORKING.md) · [Modding](MODDING.md)
