# Judas developer handbook

**New to Judas?** [Create a game and run it outside the editor](FIRST_PROJECT.md).
For an existing project, start with [editor controls](EDITOR_GUIDE.md),
[script lifecycle](judasjs/lifecycle.md) or [the API index](judasjs/API_INVENTORY.md).

<!-- judas-release-status:start -->
Source identity is **Judas Engine Alpha v2.7.0** (`2.7.0-alpha.1`).
[Source notes](ALPHA_V2_7_0_NOTES.md) · [Published packages](https://github.com/SuperReaper1999/Project-Judas/releases) ·
[Support boundaries](ALPHA_SUPPORT_MATRIX.md).

Source identity and publication are separate. The
[publication record](RELEASE_STATUS.json) is a dated receipt.
Check the release page for subsequently published packages.
<!-- judas-release-status:end -->

**Match your SDK.** Read the version and source revision in the SDK’s
`BUILD_INFO.json`. This manual describes 2.7. In the SDK, links to files
outside the package open that revision on GitHub and require network access
and repository access. The [feature index](FEATURES.md)
identifies version-specific entry points. A path beginning with `src/`
or `tests/` refers to the engine checkout. The SDK includes a selection
of projects and the [script examples](judasjs/cookbook.md).

## Create, author and deliver

- [First project](FIRST_PROJECT.md), [editor](EDITOR_GUIDE.md), [2D quick start](2D_QUICKSTART.md), [traversal](2D_TRAVERSAL.md).
- [Trusted Linux editor plugins](EDITOR_PLUGINS.md) and [headless physics runner](PHYSICS_RUNNER.md) (optional since 2.5).
- [SDK consumer workflow](V2_CONSUMER_GUIDE.md), [terrain → navigation → NPC](SDK_AUTHORING.md), [distribution](DISTRIBUTION.md), [exports](EXPORTS.md), [baked world maps](WORLD_MAPS.md).
- [Terrain and water brushes](TERRAIN_V2.md), [roads and rail](ROAD_SPLINES.md), [mesh relief](MESH_RELIEF.md).
- [Named content/CLI](NAMED_AUTHORING.md), [assets and cooking](ASSET_PIPELINE.md), [model import](MODEL_IMPORT.md), [prefabs](PREFABS.md).
- [Ownership/readiness walkthrough](DEVELOPER_WORKFLOWS.md), [startup presentation](STARTUP_LOADING.md), [project and water settings](PROJECT_SETTINGS_AND_WATER.md).

## Pick an installed example

Copy the whole example directory from `projects/` in the Linux SDK to
a writable location. Open the copy’s `.judasproj` file in the editor. Use **Play**
and **Stop** to check a small change in isolation.

| Goal | Project and controls | What to inspect |
|---|---|---|
| Collect an item in 2D | [Beacon Grove](../projects/beacon_grove/README.md) | Trigger, objective and menu state |
| Control an NPC | [AI Workshop](../projects/ai_workshop/README.md) | Candidate facts and action selection |
| Move a crate with another player | [Connected Workshop](../projects/connected_workshop/README.md) | Host ownership and reconnect |
| Change the ground | [Highlands](../projects/terrain_v2_workshop/README.md) | Surface edits and walkable openings |
| Dig into a curved world | [Planetary Workshop](../projects/terrain_v2_planet_workshop/README.md) | Local patch and gravity |
| Swim without a fluid grid | [Basic Water Lab](../projects/basic_water_lab/README.md) | Bounds and script-controlled movement |
| Check lighting in motion | [Night Watch](../projects/lucifer_workshop/README.md) | Moving lights and shadows |
| Drive a physical chassis | [Vehicle Workshop](../projects/vehicle_v2_workshop/README.md) | Steering, braking and tow joint |

Additional checkout-only examples include [finite river](../projects/terrain_river_demo/README.md),
[world editing](../tests/world02/README.md), [resident behaviour](../tests/living_world/README.md)
and [recovery](../tests/recovery_lab/README.md). They are separate projects or
generators with their own prerequisites. Source links require the matching checkout.

## Scripting and gameplay

- [Compile and diagnose a project](judasjs/compiled-projects.md), [search public API members](judasjs/API_INVENTORY.md).
- [JudasJS index](JUDASJS.md), [typed declarations](judas.d.ts), [getting started](judasjs/getting-started.md), [cookbook](judasjs/cookbook.md), [binding architecture](judasjs/scripting-v2.md), [debugging/reload](SCRIPT_DEBUGGING.md).
- [Input](INPUT.md), [local players](LOCAL_MULTIPLAYER.md), [classification](CLASSIFICATION.md), [signals](SIGNALS.md), [AI](GAME_AI.md), [navigation](NAVIGATION.md).
- [Runtime UI](RUNTIME_UI.md), [game settings](judasjs/settings.md), [drag/drop and model previews](UI_TRANSFERS_AND_PREVIEWS.md), [localization](LOCALIZATION.md).
- [Audio assets](AUDIO_AUTHORING.md), [streaming/acoustics](AUDIO_STREAMING.md), [weather](WEATHER.md), [networking](NETWORKING.md).

## Worlds, state and physical systems

- [Architecture/ownership](ARCHITECTURE.md), [physics overview](PHYSICS_V2.md), [MK2 contract](MK2_PHYSICS_ARCHITECTURE.md), [physics modules](../src/physics/WorldModules.md).
- [Collision authoring](COLLISION_AUTHORING.md), [continuity](COLLISION_CONTINUITY.md), [events](COLLISION_EVENTS.md), [queries](PHYSICS_QUERIES.md), [batches](BATCHED_QUERIES.md), [sleep/scaling](PHYSICS_SCALING.md).
- [Character motor](CHARACTER_MOTOR.md), [kinematic bodies](KINEMATIC_BODIES.md), [joints](JOINTS.md), [gravity walkthrough and owner overrides](GRAVITY_SELECTION.md#first-gravity-walkthrough).
- [Animation/pose composition](ANIMATION.md), [timeline/root motion/events](ANIMATION_WORKFLOW.md), [retargeting](ANIMATION_RETARGETING.md), [IK](MULTI_TARGET_IK.md), [ragdolls/physical modes](RAGDOLLS.md), [balance limits](BALANCE.md).
- [Hair and fur](HAIR_AND_FUR.md), [Hair and Fur Lab](../projects/hair_fur_lab/README.md).
- [Vehicles/wheels](VEHICLES_V2.md), [powertrains](POWERTRAINS.md), [structures](STRUCTURES.md), [mechanical damage](MECHANICAL_DAMAGE.md), [finite crash sections](COARSE_CRASH.md).
- [Deformable authoring](DEFORMABLES_V2_AUTHORING.md), [numerical ownership](DEFORMABLES.md), [bending](BENDING.md), [fracture](FRACTURE.md), [optional native constraint participants](PHYSICAL_CONSTRAINT_BATCH.md).
- [Terrain](TERRAIN_V2.md), [residency](TERRAIN_V2_RESIDENCY.md), [planetary precision](PLANETARY_TERRAIN.md), [origin/assembly travel](ASSEMBLY_TRAVEL.md).
- [Streaming/suspension](WORLD_STREAMING.md), [scene transitions](SCENE_TRANSITIONS.md), [save slots](PERSISTENCE.md), [migration/recovery](SAVE_EVOLUTION.md), [mods](MODDING.md), [scalability](SCALABILITY.md).

[Run a seeded physics experiment](PHYSICS_RUNNER.md) or [measure the full game](WHOLE_ENGINE_PERFORMANCE.md).
For changing simulation origins, distinguish [assembly travel](ASSEMBLY_TRAVEL.md) from [camera movement](EDITOR_GUIDE.md).

## Rendering and water

- [Linux Vulkan setup](VULKAN_INTEGRATION.md) and [OpenGL/Vulkan parity](VULKAN_PARITY.md).

- [Renderer ownership/policy](RENDERER_V2.md), [lighting/shadows/exposure](LUCIFER_V2.md), [runtime appearance/visibility](RUNTIME_RENDERING.md), [materials](MATERIALS.md), [camera targets](CAMERA_TARGETS.md), [particles](PARTICLES_V2.md).
- [Basic versus advanced water](PROJECT_SETTINGS_AND_WATER.md), [conservative grid water](ADVANCED_FLUIDS_V2.md), [playable water workflow](GAME_WATER_PREVIEW.md), [water presentation](WATER_V2_PRESENTATION.md).

For a rendering problem, first [trace a visible object](VISIBLE_OBJECTS_23.md).
Then inspect [opaque surfaces](OPAQUE_RENDERING_23.md), [distant groups](DISTANT_GROUPS_23.md),
[adaptive relief](ADAPTIVE_RELIEF.md), [diffuse probes](DIFFUSE_PROBE.md) or [rectangular lights](RECT_AREA_LIGHT.md).

## Build, qualify and contribute

- [Build identity](BUILD_RELEASES.md), [CI](CI.md), [test harness](TEST_HARNESS.md), [profiler/GPU diagnostics](PROFILER.md), [physical event debugger](PHYSICS_EVENT_DEBUGGER.md), [whole-application performance](WHOLE_ENGINE_PERFORMANCE.md).
- [Linux reference userland](LINUX_BASELINE_BUILD.md), [Unsupported Windows build notes](WINDOWS.md), [MinGW cross-build notes](WINDOWS_CROSS_BUILD.md), [Android](ANDROID.md), [browser](BROWSER_SUPPORT.md).
- [Supported scope](ALPHA_SUPPORT_MATRIX.md), [qualified baseline](DEVELOPMENT_READINESS.md), [known limitations](CURRENT_FINDINGS.md), [intentional compatibility breaks](V2_BREAKING_CHANGES.md).
- [Versioning](VERSIONING.md), [release procedure](RELEASING.md), [feature catalogue](FEATURES.md), [storage](WORKSPACE_STORAGE.md), [documentation maintenance](DOCUMENTATION_MAINTENANCE.md).

## Reference records

Use the [support matrix](ALPHA_SUPPORT_MATRIX.md) for distribution limits
and [qualification records](DEVELOPMENT_READINESS.md) for tested scope.
The one-time predecessor snapshot is stored in the source repository at
`history/2026-12-30/`. It is outside this handbook and SDK. See
[maintenance](DOCUMENTATION_MAINTENANCE.md) for verification and ownership.
