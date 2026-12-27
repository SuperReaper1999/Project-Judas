#pragma once
#include "MeshData.h"
namespace TerrainV2 {
// Preserve positions and surface shape while making clipped heightfield and
// tetrahedral band edges share every collinear vertex. Uses the native cook's
// geometric tolerance; this does not relax its manifold/T-junction checks.
// Callers with a shared attribute basis can also join cut visual regions
// across material ranges. A larger edge tolerance is for float paint cuts
// only. The terrain cooker keeps the exact original default.
void ConformChunkTopology(MeshData &, float binWidth, double edgeTolerance=1e-9);
} // namespace TerrainV2
