# Judas Engine Alpha v2.7.0

<!-- judas-update-summary:start -->
Judas 2.7 adds connected world editing, planetary water, native cylinders and capsules, and new editor plugin tools. Back up projects and saves before upgrading.
<!-- judas-update-summary:end -->

Changes in `2.7.0-alpha.1` since [Alpha v2.6.0](ALPHA_V2_6_0_NOTES.md).

**Keep a separate 2.7 save slot if you might return to 2.6.** Full-world saves with kinematic motion use a newer format that 2.6 cannot read. Keep the original project and its 2.6 saves together.

## World and water authoring

- Sculpt and paint across compatible connected tiles without choosing tile pairs. [Extend roads or join them](ROAD_SPLINES.md) at a free end, or aim across a compatible lane to preview a T-junction. Restarting Editor Play retains the applied scene edits.
- Use the [planet Inspector](PLANETARY_TERRAIN.md) to travel from globe to ground, revisit marked sites, dig caves and place roads, foundations and independent ponds across chart seams. Basic oceans follow the terrain. Advanced water uses bounded local grids.
- [Advanced water](PROJECT_SETTINGS_AND_WATER.md) supports weather-driven waves, beach run-up and downhill flow from a finite head. [Crests and foam](WATER_V2_PRESENTATION.md) move more smoothly as the shoreline changes.

## Editor and scripting

- Open **Window → Editor plugins → Find Plugins** to add a Linux bundle. It starts unchecked. Enabling native code requires trust and lasts for the session. [ABI 6](EDITOR_PLUGINS.md) adds previewable edits, contextual tools, bounded jobs and text input. The [Beacon Run example](EDITOR_PLUGINS.md#game-builder-walkthrough-abi-6) builds a playable game from a starter using public services. The exported game runs without the plugin.
- Use [queued startup work](judasjs/lifecycle.md) and run setup after successful dispatch. Callbacks remain synchronous. [Save durable progress](judasjs/saves.md) as plain data. Saving a live task or promise fails without replacing the previous good slot.
- Author [rules from supplied facts](judasjs/scripting-diagnostics.md#data-rules), compare [live AI decisions](GAME_AI.md) and opt into [32 agents per script slot](judasjs/ai.md). The default remains 16. Failed or partial [routes](judasjs/navigation.md) can retry when navigation changes.

## Collision and primitive rendering

- New [cylinders and capsules](COLLISION_AUTHORING.md#native-axial-bodies) use native rigid collision. Set the radius and straight half-length independently of the visual mesh. Compound bodies support both shapes and ragdoll limbs can use capsules. Existing cooked hulls keep their geometry. Older readers cannot load the new shapes.
- Shape casts hold orientation fixed. Radial terrain queries use bounded surface samples. Curved visuals can change detail with distance without changing contact geometry. Dense piles of jointed bodies can still exceed the frame budget. See [hinge limits](JOINTS.md).

## Lighting, assets and gameplay

- Add a [rectangular PBR light](RECT_AREA_LIGHT.md), bake [one room’s diffuse bounce](DIFFUSE_PROBE.md) or blend [two local reflection probes](MATERIALS.md) on supported desktop hardware. The diffuse bake is static. Two reflection slots require 20 fragment texture units.
- Import [authored skinned LODs](MODEL_IMPORT.md#authored-skinned-lods) and optionally [limit cooked colour texture size](ASSET_PIPELINE.md#choosing-a-smaller-cooked-color-chain). [Terrain mods](MODDING.md) can change permitted interior heights while preserving boundary samples. Check object placement and navigation after a change.
- Try [assisted bike braking](VEHICLES_V2.md) on changing grip and the [loaded gravel delivery](../projects/crawler_haul_course/README.md). Assistance can lengthen stopping distances. The loaded crawler needs moving turns. The [recovery landing](../tests/recovery_lab/CIVILIAN.md) and [packing bench](../tools/validation/workshop_drop/README.md) are scoped examples.

## Performance and diagnostics

- The optional [frame counter](PROFILER.md) shows FPS and elapsed frame time in desktop Play and exported games.
- Desktop soft point shadows can gather depths from the selected face while keeping all 16 comparisons. Eligible resident convex collision searches can share worker threads. Dense piles can still exceed the simulation budget. See the [desktop benchmark procedure](WHOLE_ENGINE_PERFORMANCE.md#repeating-the-physical-desktop-baseline).

## Hosting, web and Android

- Linux hosts can [pause new admissions](NETWORKING.md#hold-or-resume-admissions-on-linux) while existing players continue. [Dedicated streamed worlds](NETWORKING.md#dedicated-streamed-worlds-on-linux-loopback) remain loopback-only. Keep the listener and Grid Water in the [root scene](WORLD_STREAMING.md).
- The [experimental browser player](BROWSER_SUPPORT.md) can join a native host through an explicitly enabled localhost bridge. Remote browser joins and browser hosting remain unsupported.
- [Android export](ANDROID.md) still defaults to APK. An unsigned ARM64 development bundle is optional. [Android game controls](judasjs/input.md) can open and create text documents, post local session reminders, request a camera thumbnail and show a foreground microphone level with consent.

Test permissions on the target Android device and verify native LAN play on two devices. Localhost and USB forwarding do not exercise a physical LAN.
