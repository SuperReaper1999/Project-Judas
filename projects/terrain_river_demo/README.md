# Finite river — watch-only source example

Open `terrain_river_demo.judasproj` and run its startup scene. This fixed-camera example uses a straight Advanced Water Brush river and a native Terrain V2 bed. **F** toggles the pump; **F6/F7** request a world save/load. Green marks the upstream inlet, yellow the downstream outlet, and the red box is a dynamic floating marker. The coloured signs have no collision or water role.

**R** raises, **L** lowers and **P** paints a bounded patch at the middle of the riverbed. These use the runtime Terrain V2 surface brush; wait for BED: WORKING to finish before the next edit. The existing two terrain layers have the same displayed colour, so painting is recorded but visually subtle. F6/F7 also save and restore the edited terrain and pump state.

The pump requests at most 0.3 m³/s from the east outlet. It places the actual accepted drain amount in a finite, script-owned 0.5 m³ holding tank, initially containing 0.25 m³. It returns at most 0.3 m³/s from that tank through the west inlet. If the inlet cannot accept water, the tank retains it; a full tank throttles further draining. The overlay displays cumulative accepted inlet and outlet receipts and the current held amount. F stops both calls, not the water simulation.

For this closed demonstration, with no other sources or sinks:

```
grid quantity + held = initial grid quantity + 0.25 m³
held = 0.25 m³ + removedQuantity - addedQuantity
```

The holding tank is a saved script value, not a separate fluid volume. Air uses the solver’s existing cell-mass and signed exterior accounting; this example does not add a finite external-air tank. `changeVolume` is called in `fixedUpdate` and may accept less than requested. Source and drain receipts record what actually crossed the grid boundary, not an assumption of equal rates. The current shown by this example is caused by those physical volume changes, not the Water Brush's Basic Water current field. It is not a watershed, an infinite source, or a general river solver.

The source and native asset were created by the Water Brush in Advanced River mode. Keep `Authoring/Lakes/` and the referenced generated terrain source and assets if editing the river: select the grid or terrain and use Water Brush **Edit selected**. The generated helper entities retain the brush's section identities. Controls and river points are preserved in its recipe.

Build `judas_terrain_river_flow_tests` and run its registered `terrain-river-flow` gate. For a process-cold continuation, use the same fresh directory in two separate processes:

```
judas_terrain_river_flow_tests --river-write SCRATCH_DIR
judas_terrain_river_flow_tests --river-read SCRATCH_DIR
```

The test checks the actual brush recipe, flow and float against a quiet control, grid and tank ledgers each step, F stop/restart, and an obstructed inlet that fills the tank and stops further draining. The cold run checks the saved tank, receipts and body while crossing the pump stop/restart. It is a numerical and runtime check, not visual or platform acceptance.

The `terrain-river-edit` native regression drives these same controls while the pump runs. It verifies collision publication followed by water geometry rebaking, a wet point blocked by the raised bed and wet again after lowering, retained displacement and release, finite water and air accounting, paint without a geometry rebake, and rejection of invalid or overlapping edits. Run its cold continuation in two separate processes:

```
judas_terrain_river_edit_tests --edit-write SCRATCH_DIR
judas_terrain_river_edit_tests --edit-read SCRATCH_DIR
```

A fully enclosed displaced parcel can remain stored until a route opens; this example does not delete it or promise instantaneous relocation. These checks are numerical runtime evidence; inspect and exercise the controls in the target desktop renderer for visual acceptance.
