# Reproduce a frame-time regression

Use [the stress runner](../tools/benchmarks/stress/README.md) with the same input on both builds. Keep resolution, display mode, simulator clock and capture settings fixed. Check the first affected wall interval against its frame ID and delayed GPU results. Leave missing samples unknown.

For a collision-heavy scene, compare equal fixed ticks for work and equal elapsed time for playability. Report completed ticks, clipped time, discarded debt and wall tails. A player that silently processes less simulation is not a faster equivalent. See [whole-game measurement](WHOLE_ENGINE_PERFORMANCE.md).
