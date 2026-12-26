# Judas Engine Alpha v2.6.0

<!-- judas-update-summary:start -->
Judas 2.6 brings the Renatus editor, connected terrain and rivers, and offline Linux game patches. Back up projects and saves before upgrading.
<!-- judas-update-summary:end -->

`2.6.0-alpha.1` follows [Alpha v2.5.0](ALPHA_V2_5_0_NOTES.md).

## Build a world in Scene

Select a landscape and choose **Add neighbouring tile**. Use **Edit both tiles**
to sculpt or paint across a matching edge. Apply both tiles and save the scene.
Choose **Draw road** to place a bend, T-junction, crossroads or roundabout.
Use **View from above** to see where it fits. Grading changes the ground only
when you ask for it. Grade first if you also plan to shape a river on that ground.

In [Editor Renatus](EDITOR_RENATUS.md), press Ctrl+Shift+P to find a tool.
Expand a parent in the hierarchy to edit a child. Change just one axis across
a selection, or move between a scene object, a material and its UI document.
Check the Undo label for the active document. When work is pending, you can
review it before Play or closing the editor. Applying a draft and saving the
scene are separate steps.

<details>
<summary>Terrain, roads and water</summary>

- [Terrain](TERRAIN_V2.md) supports paired brush strokes on two compatible
  upright planar tiles. Stay clear of an unselected third tile's edge.
- [Roads](ROAD_SPLINES.md) can clear a hill across their width. Moving a
  junction reconnects explicitly joined approaches. Game scripts can also
  create and grade supported roads and junctions at runtime.
- [Water Brush](PROJECT_SETTINGS_AND_WATER.md) supports a pond or coast on
  one tile and a river across a matched pair. Connected tributaries can use
  a prescribed Basic current or share one bounded Advanced grid. Separate
  finite grids can exchange water through explicitly matched faces.
- Connected water volumes have smoother underwater transitions. Shallow
  water still shows the bed, but reflection rays reject submerged bed hits.
  Stock junction and roundabout paint is filtered as it recedes.

</details>

<details>
<summary>Materials, sound and character movement</summary>

- Tune wetness by hand or opt in to local rain, cover and drying. Use
  [baked room reflections](MATERIALS.md#local-reflections-on-a-pbr-worktop)
  to place reflections near a doorway.
- Named contact surfaces can drive footsteps, landing effects and tyre
  feedback, including mapped paint layers. Route [obstructed sound](AUDIO_AUTHORING.md#sound-through-a-doorway)
  through a doorway while keeping the real emitter in place.
- Check support, gravity and clearance before returning a physical character
  to its motor. A [guarded return](judasjs/animation-ragdolls.md#guarded-recovery)
  can refuse the handover if the ground changes.
- Source examples cover persistent NPC memories and settlements, two-wheel
  balance, sampled crawler belts and rail turnouts. Games choose their own
  rules. The bike still needs movement to balance.

</details>

<details>
<summary>Game delivery, multiplayer and tools</summary>

- [Linux game patches](GAME_PATCHING.md) build a new directory from an exact
  prior export. Keep the original and a full export available. Preserve file
  permissions. The helper needs Python 3.11+ and Linux renameat2 support.
  A matching payload hash cannot identify a publisher or migrate saves.
- [Dedicated servers](NETWORKING.md) can report local status and opt in to a
  verified final checkpoint on a clean stop. The default stays at four remote
  identities. Up to 24 are opt-in, separate from eight local player slots.
  The higher counts were exercised on loopback. Measure real network conditions
  and the game's workload before increasing capacity.
- The SDK scene tools support stable-ID additions, edits and removal.
  [Mod contracts](MODDING.md) can admit native terrain additions or permit
  appearance-only replacement while retaining the base terrain identity.

</details>

## Upgrade and known limits

**Back up the project, source assets and saves.** Test a copy through Play,
Stop, save, reopen and Export. Check [save compatibility](PERSISTENCE.md) and
use matching multiplayer builds. Rebake affected flat HDR environments to
remove old reflection bands. Recheck existing Celestial orbits after the
substep force correction. A restored body touching generated terrain can
follow a slightly different path even when water quantities match.

The Linux x86-64 SDK supports OpenGL and Vulkan. Scripted Play and Export
need the [authoring tools](judasjs/compiled-projects.md#launching-an-installed-linux-sdk).
Enable only trusted native plugins. They run with your permissions.
Field Day desktop review covered the revised workflows at `12496cbc`.
It does not qualify every example, other GPUs, physical LAN capacity, mobile
devices, browsers or prior saves. See the [support matrix](ALPHA_SUPPORT_MATRIX.md).
