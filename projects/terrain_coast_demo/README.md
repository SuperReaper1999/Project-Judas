# Terrain coast — watch-only source example

Open `terrain_coast_demo.judasproj` and run its startup scene. This is a fixed-camera, watch-only development example; it is not a player controller or a surf model.

- **1** requests a high local sea level (1.1 m); **2** requests a low level (0.45 m).
- **W** toggles the physical wave-maker. It starts on. **F6/F7** request a world save/load.
- Wait after changing level: exchange occurs at the western grid boundary and the shallow shoreline takes time to settle. The small red dynamic box is a floating marker.

The coastline uses the Advanced Water Brush's 0.4 m grid, west sea edge, 0.8 m initial depth, 5.5 m beach and shore controls `(2,-4)` to `(2,4)` on a 17×17, 0.5 m Terrain V2 tile. The normal native terrain asset, not its preview mesh or generated collision shells, supplies the water solver's solid occupancy. The scene's local water grid and native asset are compared with the real `LakeBrush::Coast` and `LakeBrush::BuildGrid` outputs in the native qualification test. The original editable source is in `Authoring/`.

The wave applies real `GridWater.driveWave` impulses; sea levels use `GridWater.setSeaLevel`. They are bounded by the grid and its finite air/water accounting. This is not an infinite ocean, tides model, or breaking surf. The example is intended for development inspection, with no visual quality or platform acceptance implied by headless tests.

For a separate-process continuation check from the repository root after building `judas_terrain_coast_example_tests`:

```
build/native/judas_terrain_coast_example_tests --write /tmp/judas-terrain-coast-proof
build/native/judas_terrain_coast_example_tests --read /tmp/judas-terrain-coast-proof
```

The first process records an early world snapshot and uninterrupted high/low references. The second restores the terrain, water, body and JudasJS state, then follows the same key schedule. Use a fresh output directory. The default no-argument invocation runs the forward, undriven-control, terrain-contact and accounting checks without retaining its snapshot.
