#include "TerrainPlanetPreview.h"
#include "planet/PlanetGeography.h"
#include "ResourceManager.h"
#include "PlanetMaterialTextures.h"
#include "TextureData.h"
#include "Scene.h"
#include "terrain/TerrainPlanetBinding.h"
#include "terrain/TerrainPlanetVolume.h"
#include <cmath>
#include <set>

const TerrainPlanetPreview::Header &TerrainPlanetPreview::ReadHeader(const std::string &id,
                                                                     ResourceManager &resources) {
    auto &header = sources[id];
    const auto *asset = resources.Assets() ? resources.Assets()->Find(id) : nullptr;
    std::error_code error;
    const auto path = asset ? asset->path : std::string{};
    const auto modified = std::filesystem::last_write_time(path, error);
    const auto bytes = error ? 0 : std::filesystem::file_size(path, error);
    if (!error && header.path == path && header.modified == modified && header.bytes == bytes)
        return header;
    header = {};
    header.path = path;
    header.modified = modified;
    header.bytes = bytes;
    TerrainV2::AssetPages pages;
    if (error || !asset || asset->type != AssetType::Terrain || asset->missing)
        header.error = "Missing geographic terrain asset: " + id;
    else if (pages.Open(path, header.error))
        header.source = pages.Index().metadata;
    return header;
}
void TerrainPlanetPreview::Prepare(Renderer &renderer, const Scene &scene, ResourceManager &resources,
                                std::string &error) {
    std::set<uint64_t> keep;
    std::set<std::string> used;
    for (const auto &object : scene.Objects()) {
        if (!object.planet)
            continue;
        keep.insert(object.id);
        auto &preview = planets[object.id];
        auto base = *object.planet;
        base.geography.reset();
        const auto descriptor = EncodePlanetSettings(base);
        if (preview.descriptor != descriptor || !preview.tiles ||
            preview.tiles->surface.settings.paintTextures != object.planet->paintTextures ||
            preview.tiles->surface.settings.palette != object.planet->palette ||
            preview.tiles->surface.settings.geography != object.planet->geography) {
            auto next = std::make_unique<PlanetTiles>(*object.planet);
            if (preview.tiles) next->ReusePreview(*preview.tiles);
            preview.descriptor = descriptor;
            preview.tiles = std::move(next);
        }
        std::vector<PlanetTerrainCutout> cuts;
        std::string why;
        for (const auto &patch : scene.Objects()) {
            if (!patch.landscape || patch.landscape->planet != object.id)
                continue;
            used.insert(patch.landscape->asset);
            const auto &header = ReadHeader(patch.landscape->asset, resources);
            if (!header.error.empty()) {
                why = header.error;
                break;
            }
            if (!TerrainV2::ValidatePlanetBinding(patch, header.source, &object,
                                                  scene.Settings().worldOrigin, why))
                break;
            unsigned level;
            if (!TerrainV2::PlanetTerrainBoundaryLevel(*object.planet, header.source, level, why))
                break;
            cuts.push_back({header.source.chart->tile, level});
        }
        if (why.empty())
            preview.tiles->SetTerrainCutouts(cuts, why);
        if (!why.empty())
            error = "Planet preview: " + why;
        const auto eye =
            glm::dvec3(glm::inverse(renderer.ViewMatrix())[3]) + scene.Settings().worldOrigin;
        preview.tiles->Prepare(renderer, eye, scene.Settings().worldOrigin,
                               2 * std::atan(1. / double(renderer.ProjectionMatrix()[1][1])), 900,
                               1. / 60);
    }
    for (auto it = planets.begin(); it != planets.end();)
        if (!keep.count(it->first))
            it = planets.erase(it);
        else
            ++it;
    for (auto it = sources.begin(); it != sources.end();)
        if (!used.count(it->first))
            it = sources.erase(it);
        else
            ++it;
}

void TerrainPlanetPreview::DrawPrepared(Renderer &renderer, const Scene &scene, ResourceManager &resources) const {
    for (const auto &object : scene.Objects())
        if (object.planet)
            if (const auto *tiles = Cached(object.id))
                tiles->Draw(renderer, scene.Settings().worldOrigin, PlanetLayers(&resources, *object.planet));
}

// The ordinary editor mesh uses a baked display-space TGA. For painted
// planets use the same linear weight material as the globe and runtime.
// Only suppress the fallback in this frame's flattened camera scene. The
// normal authored shadow pass and any live terrain draft retain ownership.
void TerrainPlanetPreview::DrawPaintedPatches(Renderer &renderer, Scene &scene,
                                               ResourceManager &resources, std::string_view activeMesh,
                                               std::string &error) {
    for (auto &o : scene.Objects()) {
        if (!o.landscape || !o.landscape->planet || !o.renderVisible || !o.render ||
            !o.render->visible || o.render->meshAsset==activeMesh) continue;
        const auto *owner=scene.Find(o.landscape->planet);
        if (!owner || !owner->planet) continue;
        const auto entry=sources.find(o.landscape->asset);
        if (entry==sources.end() || !entry->second.error.empty()) continue;
        auto &header=entry->second;
        const auto &source=header.source;
        // Newly attached excavations on unpainted globes use the same
        // linear palette as the surrounding globe. The baked TGA would
        // make each otherwise invisible patch a bright rectangle.
        if (!PlanetGeography::Painted(*owner->planet) && !TerrainV2::PlanetVolume::Shared(source)) continue;
        if (source.layerTextures!=owner->planet->paintTextures ||
            source.materialDetail!=TerrainV2::MaterialDetail{}) continue;
        resources.RequestMesh(o.render->meshAsset);
        const auto mesh=resources.TryGetMesh(o.render->meshAsset);
        if (!mesh.IsValid()) continue;
        if (!header.paint) {
            TerrainV2::AssetPages pages;
            TerrainV2::Source samples;
            if (!pages.Open(header.path,error) || !pages.ReadAll(samples,error)) continue;
            TextureData data;
            auto &level=data.levels.emplace_back();
            data.width=level.width=samples.samplesX;
            data.height=level.height=samples.samplesZ;
            level.bytes.reserve(samples.weights.size()*4);
            for (const auto &w : samples.weights)
                for (unsigned i=0;i<4;++i)
                    level.bytes.push_back(uint8_t(std::lround(std::clamp(w[i],0.f,1.f)*255)));
            auto handle=renderer.CreateTexture(data);
            if (!handle.IsValid()) {
                error="Could not upload the planet paint preview.";
                continue;
            }
            header.paint = std::shared_ptr<TextureHandle>(new TextureHandle(handle),
                [&renderer](TextureHandle *p) { renderer.DestroyTexture(*p); delete p; });
        }
        renderer.SetRenderLayer(o.renderLayer);
        renderer.SetMaterialBindings({});
        renderer.BeginTerrainMaterial(*header.paint,PlanetLayers(&resources,*owner->planet),source.layerColours,
            HasPlanetTextures(*owner->planet) ? PlanetMaterialFrame(*owner->planet,scene.Settings().worldOrigin) :
                                               glm::mat4_cast(glm::inverse(o.transform.rotation)));
        renderer.DrawMesh(mesh,o.transform.position,o.transform.rotation,o.transform.scale,{},
                          o.render->color,o.render->alpha);
        renderer.EndTerrainMaterial();
        o.renderVisible=false;
    }
    renderer.SetRenderLayer(0);
}
void TerrainPlanetPreview::Clear() {
    planets.clear();
    sources.clear();
}
