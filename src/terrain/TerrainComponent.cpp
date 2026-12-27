#include "TerrainComponent.h"
#include "ResourceManager.h"
#include "RuntimeWorld.h"
#include "SceneFingerprint.h"
#include "TerrainAsset.h"
#include "TerrainPlanetBinding.h"

namespace TerrainV2 {
bool ValidateOwnerPlacement(const SceneObject &o, std::string &error) {
    if (!o.landscape)
        return true;
    if (o.body && o.body->sensor) {
        error = "landscape triangle collision cannot be a volume sensor; use a separate "
                "box, sphere or capsule trigger";
        return false;
    }
    if (!o.body || o.body->motion != SceneBodyMotion::Static || o.body->shape != SceneShape::Box ||
        o.body->managed || o.parent || o.planet || o.deformable || o.characterMotor || o.ragdoll ||
        o.wheel || o.fluidVolume ||
        !o.body->compoundBoxes.empty() || o.powertrain || o.transform.scale != glm::vec3(1) ||
        !o.body->collisionAsset.empty()) {
        error = "landscape owns root unit-scale static chunk collision; remove competing "
                "geometry/motion owners";
        return false;
    }
    if (o.navigationSurface &&
        (!o.navigationSurface->asset.empty() || o.navigationSurface->includeDynamic ||
         !(o.navigationSurface->sources & CategoryBit(o.body->collisionLayer)))) {
        error = "landscape navigation is source-owned: clear its baked asset, disable dynamic "
                "sources and include the landscape's physical layer";
        return false;
    }
    error.clear();
    return true;
}
bool ValidateOwner(const SceneObject &o, const AssetDatabase *assets, std::string &error) {
    if (!o.landscape)
        return true;
    if (!ValidateOwnerPlacement(o, error))
        return false;
    const auto *asset = assets ? assets->Find(o.landscape->asset) : nullptr;
    if (!asset || asset->missing || asset->type != AssetType::Terrain) {
        error = "landscape requires a registered native terrain asset";
        return false;
    }
    AssetPages pages;
    if (!pages.Open(asset->path, error))
        return false;
    if (bool(pages.Index().metadata.chart) != bool(o.landscape->planet)) {
        error =
            "projected terrain requires terrain.planet; ordinary landscapes must leave it unset";
        return false;
    }
    auto textures = std::vector<std::string>(pages.Index().metadata.layerTextures.begin(),
                                             pages.Index().metadata.layerTextures.end());
    textures.push_back(pages.Index().metadata.materialDetail.normalTexture);
    for (const auto &id : textures)
        if (!id.empty()) {
            const auto *texture = assets->Find(id);
            if (!texture || texture->missing || texture->type != AssetType::Texture) {
                error = "landscape material requires a registered texture: " + id;
                return false;
            }
        }
    return true;
}
bool SourceFingerprint(const Scene &scene, const AssetDatabase *assets, std::string &result,
                       std::string &error) {
    std::string bytes = "Judas.TerrainSources.1";
    bool any = false;
    for (const auto &o : scene.Objects())
        if (o.landscape) {
            if (!ValidateOwner(o, assets, error))
                return false;
            AssetPages pages;
            if (!pages.Open(assets->Find(o.landscape->asset)->path, error))
                return false;
            bytes += o.landscape->asset + pages.Index().fingerprint;
            any = true;
        }
    if (!ValidatePlanetTerrains(scene, assets, error))
        return false;
    result = any ? SceneFingerprintSha256(bytes) : std::string{};
    error.clear();
    return true;
}
bool CanDetachPatch(const SceneObject &o, const AssetDatabase *assets, std::string &error) {
    if (!o.landscape || !o.landscape->planet) return true;
    const auto *asset=assets?assets->Find(o.landscape->asset):nullptr;
    AssetPages pages;
    if (!asset || !pages.Open(asset->path,error)) {
        error="Restore the attached terrain before changing its ownership.";
        return false;
    }
    for (const auto &e : pages.Index().metadata.edits) if (e.sequence) {
        error="This excavation crosses geography. Keep its patches together in the authored scene.";
        return false;
    }
    return true;
}
bool BuildAuthored(RuntimeWorld &world, const SceneObject &o, std::string &error) {
    if (!o.landscape)
        return true;
    const auto *assets = world.Resources() ? world.Resources()->Assets() : nullptr;
    if (!ValidateOwner(o, assets, error))
        return false;
    // Initial collision is ready before a normal scene starts stepping. Runtime
    // edits retain immutable preparation and safe publication boundaries.
    return world.LiveTerrain().CreateAsset(o.id, o.landscape->asset, error) &&
           world.LiveTerrain().Wait(o.id, error);
}
} // namespace TerrainV2
