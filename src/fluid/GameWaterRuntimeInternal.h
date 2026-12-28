#pragma once
#include "GameWaterRuntime.h"
#include "Narrowphase.h"
#include "render/RenderTypes.h"
#include "GameWaterSurface.h"
#include "terrain/TerrainSolid.h"

namespace JudasWater {
struct WorldSystem::Region {
    std::uint64_t owner = 0, revision = 1, planet = 0;
    SceneFluidVolumeComponent authored;
    Grid grid, staging;
    bool paused = false;
    std::optional<float> seaLevel; // local authored units; null retains original fixed level
    bool AwaitingInterest(RuntimeWorld &);
    bool restNextStep = false;
    bool suspendRequested = false, suspended = false, wakeForMutation = false;
    std::string error;
    double runtimeMs = 0, preparationMs = 0, couplingMs = 0;
    unsigned geometryBakes = 0;
    std::vector<glm::vec3> gravitySignature;
    bool RefreshGravity(RuntimeWorld &, Grid &, std::string &);
    std::pair<glm::vec3, glm::vec3> WorldBounds(const Grid &) const;
    std::vector<BodyHandle> activityBodies;
    struct StaticGeometry {
        BodyHandle handle;
        Shape shape;
        BodyTransform pose;
    };
    std::vector<StaticGeometry> statics;
    std::vector<StaticGeometry> pendingStatics;
    std::vector<TerrainV2::SolidSnapshot> terrains, pendingTerrains;
    bool PrepareGeometry(RuntimeWorld &, Grid &, std::vector<SolidBox> &, std::vector<BodyHandle> &,
                         std::string &);
    mutable std::array<MeshHandle,3> meshes{};
    mutable std::array<std::uint64_t,3> meshRevisions{};
    mutable SurfaceField surface;
    mutable SurfaceField surfaceReference;
    mutable double surfaceTime=-1;
    mutable float surfaceStep=0;
    // Membership can change with the camera mask without a simulation step.
    mutable std::vector<std::pair<std::uint64_t,std::uint64_t>> surfaceInputs;
    mutable std::uint64_t surfaceRevision=0;
    mutable std::uint64_t surfaceTopology=0;
};
} // namespace JudasWater
