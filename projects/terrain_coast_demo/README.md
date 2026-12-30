# Watch a shoreline advance and recede

Open `terrain_coast_demo.judasproj` in the editor. Switch off waves before changing sea level. Watch the edge and red marker settle. Restore wave drive to see the difference between a boundary change and a travelling disturbance.

Open `terrain_coast_demo.judasproj` and run its startup scene. This is a fixed-camera, watch-only development example; it is not a player controller or a surf model.

- **1** requests a high local sea level (1.1 m); **2** requests a low level (0.45 m).
- **W** toggles the physical wave-maker. It starts on. **F6/F7** request a world save/load. The on-screen label shows the current sea target and wave switch.
- Wait after changing level: exchange occurs at the western grid boundary and the shallow shoreline takes time to settle. The small red dynamic box is a floating marker.

The Advanced Water Brush coast has a 0.4 m grid, a west sea edge, 0.8 m initial depth, a 5.5 m beach and control points `(2,-4)` and `(2,4)`. Native terrain (17×17 at 0.5 m spacing) provides solid occupancy. Edit the source in `Authoring/`. The sample has no saved brush revision. Create a new draft to change the shoreline.
