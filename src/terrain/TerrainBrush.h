#pragma once
#include "TerrainSource.h"

namespace TerrainV2 {
enum class RoadLayout { Strip, Tee, Crossroads };

struct RoadGrade {
    uint64_t landscape=0, neighbour=0;
    float shoulder=2, clearance=.15f;
};
struct SurfaceBrush {
    enum class Kind { Raise, Lower, Flatten, Smooth, Paint };
    Kind kind = Kind::Raise;
    float radius = 2, strength = .25f, height = 0;
    unsigned layer = 0;
    uint64_t neighbour = 0; // gameplay only, explicit adjacent planar owner
    bool connected = false; // gameplay only, discover all live planar owners under this dab
};
// One deterministic dab. Editor gestures schedule dabs by distance and own
// undo snapshots; gameplay owns timing. Returns only affected geometry chunks.
bool ApplySurfaceBrush(Source &, glm::vec3 point, const SurfaceBrush &,
                       std::vector<ChunkKey> &dirty, std::string &);
} // namespace TerrainV2
