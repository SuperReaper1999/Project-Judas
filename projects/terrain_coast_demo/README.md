# Watch a shoreline advance and recede

Open `terrain_coast_demo.judasproj` in the editor. Switch off waves before changing sea level. Watch the edge and red marker settle. Restore wave drive to see the difference between a boundary change and a travelling disturbance.

Open `terrain_coast_demo.judasproj` and run its startup scene. This is a fixed-camera, watch-only development example; it is not a player controller or a surf model.

- **1** requests a high local sea level (1.1 m); **2** requests a low level (0.45 m).
- **W** toggles the physical wave-maker. It starts on. **F6/F7** request a world save/load. The on-screen label shows the current sea target and wave switch.
- Wait after changing level: exchange occurs at the western grid boundary and the shallow shoreline takes time to settle. The small red dynamic box is a floating marker.

The coastline uses the Advanced Water Brush's 0.4 m grid, west sea edge, 0.8 m initial depth, 5.5 m beach and shore controls `(2,-4)` to `(2,4)` on a 17×17, 0.5 m Terrain V2 tile. The normal native terrain asset, not its preview mesh or generated collision shells, supplies the water solver's solid occupancy. The scene's local water grid and native asset are compared with the real `LakeBrush::Coast` and `LakeBrush::BuildGrid` outputs in the native qualification test. The original editable source is in `Authoring/`. This sample itself has no recorded Water Brush revision; the workflow regression below creates one on a disposable copy.
