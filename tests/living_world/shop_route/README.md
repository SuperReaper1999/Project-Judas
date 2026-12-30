# Trace a shop visit

Generate the example outside its source tree. Follow the same actor between stops. Confirm the transition from actual movement and the recorded result.

Generate a fresh opt-in project and run its normal player entry with a display.
Use a separate results directory for each backend and size.

```sh
python3 tools/workspace_storage.py run -- python3 -B tests/living_world/shop_route/prepare.py .cache/shop build/judas_navigation_bake
python3 tools/workspace_storage.py run -- python3 -Bu tests/living_world/shop_route/verify.py build/judas .cache/shop/Community.judasproj .cache/shop-gl --graphics opengl --size 1280x720
```

The Mill Survey generator supplies the meadow, courier motor, shop and schedule.
Only one agent participates. Its destination is set once and its usual repath
interval is 60 seconds. The visible gate closes by enabling a navigation obstacle.
The game holds movement during closure, including any unfinished tile updates.
The gate is a navigation blocker only and has no collision body.

The existing district schedule parks the waiting courier when the camera leaves
and wakes it before the gate slides away. The motor rests while parked and no
abstract movement is attempted. Navigation retains ownership of the stopped
agent and the save slot records its destination. The disk continuation starts a
new player process. A fresh route is expected after loading because corridors
and revision numbers belong to each world.

The gate opens through a transform change alone. A complete route, actual
supported proximity to the counter and one available loaf are required to deliver.
Press C before reopening for the closed control. K and L save and load.
The separate native navigation tests count searches during revision churn,
cover an off-mesh destination and remove a blocker while a courier is parked.
