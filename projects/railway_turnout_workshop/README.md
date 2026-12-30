# Dispatch a trolley through a turnout

Select the route before dispatch. Try changing the switch while occupied. Movement follows authored routes. See [shared turnout](Shared_Turnout.md) for a second trolley.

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
