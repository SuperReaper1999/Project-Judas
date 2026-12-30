# Inspect a low-speed parking stop

Use the generated cart and record approach, first contact and final rest. Check whether any support or impact events occur after the apparent stop.

This opt-in Linux fixture exercises the existing MK2 compound chassis at a
low-speed parking stop. Generate it outside the repository from a fresh build
with `JUDAS_EXPERIMENTAL_CHALLENGER=ON` and validation enabled. For Vulkan
also set `JUDAS_VULKAN=ON`. Use the storage guard for builds and exports.

```sh
python3 tools/workspace_storage.py run -- cmake --build build -j4 --target judas judas_deformable_bake judas_export judas_editor judas_ccd_scheduling_tests
root=$(mktemp -d)
python3 tools/validation/parking/make_cart.py "$root/cart"
project="$root/cart/Parking.judasproj"
JUDAS_NATIVE_PLASTIC_ONLY=1 build/judas_ccd_scheduling_tests
JUDAS_CHALLENGER_HULL_CLOCK=1 JUDAS_CHALLENGER_HULL=parking build/judas "$project"
python3 tools/validation/parking/verify.py build/judas "$root/check" --project "$project" --control --api opengl --height 720
python3 tools/workspace_storage.py run -- build/judas_export --native "$project" "$root/game"
```

Use the same two runtime variables when opening the project with
`build/judas_editor` or launching the exported executable. For verification
pass the exported executable instead of `build/judas`, omit `--project` and
choose a fresh output directory. The verifier sets the variables itself.
Repeat with `--api vulkan` and/or `--height 1080`. The `parking-rigid` control
retains the same candidate schedule with material publication disabled.

Press Space to roll forward. After stopping, press Space to back away, wait
about half a second and press Space again to roll forward. I logs inspection,
K/L save and load, R restarts. The three pushes act on a single chassis.
No input removes a clip or changes a collider. The cover can slide on the
cart after release. The readout counts clips. Enable
`JUDAS_CHALLENGER_CLOCK_TRACE=1` for retained left/right strokes, timing,
rejection reasons and work. Section-joint diagnostics belong to the separate
sectioned model and do not measure this compound's stroke.

## Scope

The generator reuses the public Parcel Tug mesh, panel and UI. It checks
the cover against a fresh bake and compares two independent hull cooks.
There are four connected parts, two front zones, four passive wheel shafts
and one 20-node cover. The existing experimental adapter expects owner 3,
panel 9 and a stationary box named Full impact wall at 10100. Preserve the
part order and these bindings. With the adapter disabled this project is
outside the check's scope.

The soft-buffer preset uses 32 kN per front zone, a 2–5 m/s initial approach
and 1 m/s continuation threshold. These are synthetic fixture values. The
existing stroke cap leaves 25% of each zone's original depth. One opted-in
chassis may require an arrival query below the normal travel threshold when
its swept bounds overlap the stop. The solver still owns actual arrival time,
finite-face checks, material work, rollback and hard contact. A later rejected
interval preserves prior accepted shortening. This case qualifies a connected
compound with bounded axial shortening and a separate sheet. It provides no
general vehicle calibration, arbitrary obstacle support or frame-time claim.
