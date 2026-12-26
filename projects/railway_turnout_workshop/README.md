# Railway Turnout Workshop

Open `Railway_Turnout_Workshop.judasproj` in the editor and press Play,
or export the project and launch its desktop player.

- **1 / 2** select the through or diverging exit.
- **Space** sends the trolley from the stem to the selected exit, or backs
  it from its current exit to the stem.
- **K / L** save and load the Workshop, including a trip in progress.

The switch locks from dispatch until the trolley reaches a berth. A
selection while occupied leaves the commanded exit in place. A parked
trolley can queue its next exit before backing to the stem.

## Authored turnout

The scene contains one baked Railway switch from the Road spline editor.
`Assets/Scripts/track.js` carries its node from **Export applied network**,
with stem port 19, through port 20, and diverging port 21. The four directed
polylines are in scene coordinates. After editing the track, export the
network again and update this module from the matching scene object and
mesh. Keep the trolley's authored stem berth aligned with the new export.

The game script interpolates along the exported polylines by distance and
sends complete poses to a kinematic box. The wheelsets are render parts,
the rail geometry is static, and ballast carries the turnout collision.
The lock covers the Workshop's single trolley trip. The saved state holds
its berth, selected exit, active movement and distance.

## Verification

Use matching Vulkan-enabled editor and exporter tools, a desktop display,
Node.js with ES module detection (tested on 20.20.2) and Pillow. Run from
the repository root with a fresh output path.

```sh
python3 tools/workspace_storage.py run -- python3 -B tests/test_railway_turnout.py build/native .cache/rail-turnout-check
```

The fixture checks Editor Play and Stop, exports the game once, relocates
it with the source moved aside, and drives it with the normal input bindings.
Each exit gets a fresh trip and a cold in-flight load on OpenGL and Vulkan at 720p and
1080p. The checks cover route selection, the occupied refusal, return to
the stem, and visible movement. Pass `--graph /path/to/export.json` to
also check the stored node against an editor network export.
