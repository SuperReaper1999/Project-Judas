# Compare platform jumps with grid movement

Open `2D_Traversal_Workshop.judasproj` in the editor. Jump through the underside of a platform, land on it and then try the grid scene. Inspect the blocking side of the edge and the controller assigned to each actor.

Open `2D_Traversal_Workshop.judasproj` in the editor. `Scenes/main.judas` and
`Scenes/grid.judas` are ordinary editable scenes. `Assets/platform-player.js` and
`Assets/game.js` are editable movement policies; `Assets/controls.js` owns scene
and save buttons. Gold platform collision lives in its Body component, not its
sprite. Use Body → Preview collision to see the blocking-side arrow.

Create menu → 2D one-way platform / 2D grid RPG player. New Project also provides
New 2D game - grid RPG. Keep only one script-owned camera per view. New grid
players expose followCamera so additional actors need not fight over the camera.

For a palette/tilemap workflow, use the separate Tilemap Workshop. These one-way
segments are authored independently of solid tilemap rectangles. No automatic
moving/curved one-way surfaces, drop-through input, pathfinding or turn-based
battle framework is implied. See docs/2D_TRAVERSAL.md and docs/judasjs/physics-2d.md.
