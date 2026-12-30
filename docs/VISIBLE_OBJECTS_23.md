# Trace a visible object

Inspect the entity in the live scene, including the parent transform. Confirm that its resources are ready and its bounds enter the camera frustum. Then compare the number of visible instances with the number of submitted groups. One draw can cover several instances.

Move through the near and far boundaries and repeat in each active view. Inspect the shadow caster separately. A caster can affect a visible receiver while outside the colour view. Use [frame diagnostics](PROFILER.md) to distinguish a visibility problem from a slow draw.
