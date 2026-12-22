# Judas Engine Alpha v2.4.0

<!-- judas-update-summary:start -->
Judas 2.4 adds dedicated server saves, replicated runtime actors, road and rail splines, terrain water brushes and mesh relief. Back up projects and saves before updating.
<!-- judas-update-summary:end -->

`2.4.0-alpha.1` follows [Alpha v2.3.0](ALPHA_V2_3_0_NOTES.md).

## Launch from the Linux desktop

Play and Export can find Node.js in a user NVM installation when the desktop
does not inherit your terminal PATH. See [authoring setup](judasjs/compiled-projects.md#launching-an-installed-linux-sdk)
for explicit version selection and missing-tool troubleshooting.

## Edit landscapes

Colour-only and textured landscape previews stay visible in Scene view when
shadows are enabled, including after stopping Play. Existing projects need
no terrain conversion.

## Upgrade a multiplayer game

Rebuild the host and all clients together. [Protocol 2](NETWORKING.md)
requires matching builds. Test on copies of your projects and saves.

- The host can spawn and despawn supported single-object prefabs. Clients
  reconstruct living animation from clip state. Physical poses have a bounded
  share of the snapshot. Late joiners receive the current relevant actors.
- An avatar can become a passive ragdoll in place. Its identity stays with
  the body. Games still decide death, gear ownership and who may loot it.
- Start a dedicated host with `--checkpoint yard` to save every 300 seconds
  and on detected disconnects. Use `--autosave-seconds 0` to disable the
  timer alone. Manual checkpoints remain available. Restart with
  `--restore yard --checkpoint yard` to restore before admitting players.
  A failed requested restore stops startup. Connections are established anew.

## Build the world

- Draw [roads and railways](ROAD_SPLINES.md) with reusable profiles, repeated
  props and generated collision. Edit bends, junctions, roundabouts and rail
  turnouts. Terrain grading is a separate authoring operation.
- Use Terrain V2 Water Brush for lakes, rivers with currents and coastlines.
  Protect bridge spans while shaping the bed. Basic and Advanced modes share
  the authored footprint. Advanced simulation requires project opt-in and
  a grid within budget.
- Imported models retain UV orientation settings and source material bindings.
  Review earlier manual UV corrections on reimport to avoid flipping twice.
  Height maps add parallax and, on eligible desktop OpenGL and Vulkan paths,
  adaptive tessellation and geometric displacement. Unsupported devices keep
  the ordinary material path. Existing materials need no height map.

## Characters and frame time

Recovery Lab demonstrates physical get-up after a fall. Driven joints respond
to support, arm strength and available headroom. A blocked character can stay
low. This is opt-in and does not guarantee recovery from every landing.

Rendering changes include skinned camera and shadow detail selection, palette
reuse, earlier Vulkan water pipeline preparation and device-local Vulkan
geometry. Compiled script traces now use JudasJS labels. Network reads and
scalar script calls do less work per call.

## What the multiplayer measurements cover

A development replay ran a dedicated host and two offscreen Z-Night clients
on one GTX 970 over loopback. Both clients showed 30 moving infected. In a
ten-second uncapped Vulkan run the simultaneous 720p and 1080p clients averaged
65.6 and 59.2 FPS respectively. Their 99th-percentile frame times were 17.13
and 17.94 ms. Both exceeded the 16.67 ms budget at that percentile.

These measurements do not qualify the packaged SDK, sustained frame rates,
physical LAN play, other GPUs or public networks. Use trusted peers. See the
[Alpha support matrix](ALPHA_SUPPORT_MATRIX.md) for platform and content limits.
