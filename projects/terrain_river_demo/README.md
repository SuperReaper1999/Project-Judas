# Change the bed of a finite river

Open `terrain_river_demo.judasproj` in the editor. Pause the pump, raise the bed and watch the stored quantity. Lower the bed and restart the pump. The tank and the space displaced by terrain have separate accounting.

Open `terrain_river_demo.judasproj` and run its startup scene. This fixed-camera example uses a straight Advanced Water Brush river and a native Terrain V2 bed. **F** toggles the pump. **F6** saves the world and **F7** loads it. Green marks the upstream inlet, yellow the downstream outlet, and the red box is a dynamic floating marker. The coloured signs have no collision or water role.

**R** raises, **L** lowers and **P** paints a bounded patch at the middle of the riverbed. Wait for the bed to finish working before the next edit. Raising the bed forces some water into storage. Lower it to open a route out again. The HUD shows the stored volume separately from the pump tank. The existing two terrain layers have the same displayed colour, so P changes material weights without a visible colour change. F6/F7 also save and restore the edited terrain and pump state.

The pump requests at most 0.3 m³/s from the east outlet. It places the actual accepted drain amount in a finite, script-owned 0.5 m³ holding tank, initially containing 0.25 m³. It returns at most 0.3 m³/s from that tank through the west inlet. If the inlet cannot accept water, the tank retains it. A full tank throttles further draining. The overlay displays cumulative accepted inlet and outlet receipts and the current held amount. With the pump off, water still moves and settles under the solver.
