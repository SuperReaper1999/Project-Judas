# Finite river with an editable bed

Open `terrain_river_demo.judasproj` and run its startup scene. This fixed-camera example uses a straight Advanced Water Brush river and a native Terrain V2 bed. **F** toggles the pump. **F6** saves the world and **F7** loads it. Green marks the upstream inlet, yellow the downstream outlet, and the red box is a dynamic floating marker. The coloured signs have no collision or water role.

**R** raises, **L** lowers and **P** paints a bounded patch at the middle of the riverbed. Wait for the bed to finish working before the next edit. Raising the bed forces some water into storage. Lower it to open a route out again. The HUD shows the stored volume separately from the pump tank. The existing two terrain layers have the same displayed colour, so P changes material weights without a visible colour change. F6/F7 also save and restore the edited terrain and pump state.

The pump requests at most 0.3 m³/s from the east outlet. It places the actual accepted drain amount in a finite, script-owned 0.5 m³ holding tank, initially containing 0.25 m³. It returns at most 0.3 m³/s from that tank through the west inlet. If the inlet cannot accept water, the tank retains it. A full tank throttles further draining. The overlay displays cumulative accepted inlet and outlet receipts and the current held amount. With the pump off, water still moves and settles under the solver.

The closed example accounts for all water using these two balances.

```
grid quantity + held = initial grid quantity + 0.25 m³
held = 0.25 m³ + removedQuantity - addedQuantity
```

The script saves the tank volume as a number. Air uses the solver’s existing cell-mass and signed exterior accounting. The pump calls `changeVolume` during `fixedUpdate` and uses the returned amount, which may be smaller than the request. Those transfers drive the flow. The Basic Water current setting has no effect on this Advanced grid.

To change the channel, select the grid or terrain and choose **Edit selected** in Water Brush. Keep `Authoring/Lakes/` and the referenced terrain source and assets together. The brush recipe preserves the controls, points and section identities.

Build `judas_terrain_river_flow_tests` and run the registered `terrain-river-flow` gate. For a cold restart, run these commands in order using the same fresh scratch directory.

```
judas_terrain_river_flow_tests --river-write SCRATCH_DIR
judas_terrain_river_flow_tests --river-read SCRATCH_DIR
```

The test checks the actual brush recipe, flow and float against a quiet control, grid and tank ledgers each step, F stop/restart, and an obstructed inlet that fills the tank and stops further draining. The cold run checks the saved tank, receipts and body while crossing the pump stop/restart. Visual and platform acceptance are separate.

The `terrain-river-edit` native regression drives these same controls while the pump runs. It verifies collision publication followed by water geometry rebaking, a wet point blocked by the raised bed and wet again after lowering, retained displacement and release, finite water and air accounting, paint without a geometry rebake, and rejection of invalid or overlapping edits. Run its cold continuation in two separate processes using the same scratch directory.

```
judas_terrain_river_edit_tests --edit-write SCRATCH_DIR
judas_terrain_river_edit_tests --edit-read SCRATCH_DIR
```

In a fully enclosed cell, displaced water can remain stored until a route opens. The ledger still counts it. Check the appearance and controls in the target desktop renderer separately.

The `terrain-river-slope` regression uses this same scene and pump with a runtime Terrain V2 raise brush (centre x=-4 m, radius 6 m, strength 0.4 m) to form a bounded downhill bed inside the upright grid. At z=0.8 m the collision heights at x=-2, 0 and 2 m are approximately 0.281, 0.096 and 0 m. It compares a pumped slope with an identical unpumped slope and a pumped level bed, checks outside-grid dry probes, cell and finite-tank ledgers, accepted inlet/outlet receipts and a floating marker. Run these commands in order to check continuation in a fresh process.

```
judas_terrain_river_slope_tests --slope-write SCRATCH_DIR
judas_terrain_river_slope_tests --slope-read SCRATCH_DIR
```

The authored river starts with one waterline and a level bed. Only the regression changes its slope at runtime. At the five-second save, about 1.13 m³ of displaced water remained in storage with the pump running. This coarse grid measures a temporary response with gravity active in both pump trials. It cannot establish steady flow or isolate the effect of gravity alone. The dry probes check only the sampled exterior points.
