#include "TerrainPlanetPreview.h"
#include "planet/PlanetGeography.h"
#include "ResourceManager.h"
#include "PlanetMaterialTextures.h"
#include "TextureData.h"
#include "JobSystem.h"
#include "Scene.h"
#include "terrain/TerrainPlanetBinding.h"
#include "terrain/TerrainPlanetVolume.h"
#include <atomic>
#include <cmath>
#include <set>

// A single, view-independent coverage atlas. A thin ocean and the
// terrain have different mesh chord errors in orbit. Compare authored
// heights instead, then drape coverage on the prepared land triangles.
// Ground views and games continue to draw the physical sea surface.
struct TerrainPlanetPreview::SeaMap {
    static constexpr int size = 640;
    static constexpr unsigned lanes = 2;
    // Never give a worker a reference to editor state or renderer handles.
    // Discarding a preview also retires any unfinished rows of the old revision.
    struct Bake {
        explicit Bake(const PlanetSurface &s) : surface(s) {}
        const PlanetSurface surface;
        std::array<TextureData,6> images;
        std::atomic<unsigned> ready{0};
        std::atomic<bool> cancelled{false};
    };
    uint64_t owner = 0;
    unsigned uploaded = 0;
    bool failed = false;
    std::shared_ptr<Bake> pending;
    std::array<JobHandle,lanes> jobs;
    std::array<std::shared_ptr<TextureHandle>,6> faces;
    ~SeaMap() { if (pending) pending->cancelled.store(true); }

    bool Fallback() {
        pending->cancelled.store(true);
        pending.reset();
        failed = true;
        faces = {};
        return false;
    }

    bool Prepare(Renderer &renderer, JobSystem &pool, const PlanetSurface &surface, double level) {
        if (uploaded == faces.size()) return true;
        if (failed) return false;
        if (!pending) {
            pending = std::make_shared<Bake>(surface);
            for (unsigned lane=0; lane<jobs.size(); ++lane) {
                jobs[lane] = pool.Submit([batch=std::weak_ptr<Bake>(pending),level,lane](JobContext &job) {
                    auto work = batch.lock();
                    if (!work) { job.ReportCancelled(); return; }
                    for (unsigned face=lane; face<work->images.size(); face+=lanes) {
                        auto &image = work->images[face];
                        image.width = image.height = size;
                        image.pixels.assign(size*size*4,255);
                        for (int y=0; y<size; ++y) {
                            if (job.CancelRequested() || work->cancelled.load()) {
                                job.ReportCancelled();
                                return;
                            }
                            for (int x=0; x<size; ++x) {
                                const auto axis = PlanetSurface::Direction(face,2.*x/(size-1)-1,2.*y/(size-1)-1);
                                image.pixels[(y*size+x)*4+3] = work->surface.HeightAt(axis)<=level ? 255 : 0;
                            }
                        }
                        work->ready.fetch_or(1u<<face);
                    }
                },JobPriority::Low,"Map planet sea");
            }
        }
        // Upload at most one face per frame. Keep the original sea until
        // the complete new map is available, including the far hemisphere.
        if (!(pending->ready.load() & (1u<<uploaded))) {
            const auto job = jobs[uploaded % jobs.size()];
            if ((!job.IsValid() || pool.IsFinished(job)) && !(pending->ready.load() & (1u<<uploaded)))
                return Fallback();
            return false;
        }
        auto &image = pending->images[uploaded];
        const auto handle = renderer.CreateTexture(image);
        if (!handle.IsValid()) return Fallback();
        faces[uploaded++] = std::shared_ptr<TextureHandle>(new TextureHandle(handle),
            [&renderer](TextureHandle *p) { renderer.DestroyTexture(*p); delete p; });
        image = {};
        if (uploaded != faces.size()) return false;
        for (auto job : jobs) pool.Forget(job);
        pending.reset();
        return true;
    }
};

void TerrainPlanetPreview::DrawSeaMap(Renderer &renderer, Scene &scene, uint64_t id, JobSystem &jobs, bool zooming) {
    const auto *tiles = Cached(id);
    if (!tiles || !tiles->TerrainCutouts().empty()) return;
    const auto &s = tiles->surface.settings;
    if (!s.geography) return;
    for (const auto &[seaId, feature] : s.geography->Features()) {
        if (!feature->ocean) continue;
        auto *object = scene.Find(seaId);
        if (!object || !object->renderVisible || !object->basicWater ||
            !object->basicWater->enabled || !renderer.AllowsLayer(object->renderLayer)) return;
        if (!sea || sea->owner != id) {
            // Give rapid zoom and its terrain residency changes priority.
            if (zooming || tiles->State().builds) return;
            sea = std::make_shared<SeaMap>();
            sea->owner = id;
        }
        if (!sea->Prepare(renderer,jobs,tiles->surface,feature->frame.altitude)) return;

        const auto eye = glm::dvec3(glm::inverse(renderer.ViewMatrix())[3]);
        const auto &water = *object->basicWater;
        renderer.EndMeshBatch();
        renderer.FlushMaterialBlends();
        renderer.SetRenderLayer(object->renderLayer);
        renderer.BeginTransparentPass();
        std::vector<MaterialBinding> bindings(1);
        for (const auto key : tiles->Leaves()) {
            glm::dvec3 anchor;
            const auto mesh = tiles->PreviewMesh(key,anchor);
            if (!mesh.IsValid()) continue;
            // The two edge texels of adjacent cube faces sample exactly
            // the same direction. Keep their centres on the common edge.
            constexpr float n = SeaMap::size;
            const float span = (n-1)/(n*(1u<<key.level));
            bindings[0].overrides.uvScale = glm::vec2(span);
            bindings[0].overrides.uvOffset = glm::vec2(key.x,key.y)*span + glm::vec2(.5f/n);
            // Bias towards the eye on the same rays for a coincident
            // decal, without shifting the shoreline in screen space.
            constexpr float factor = .99999f;
            const auto pos = glm::mix(eye,anchor-scene.Settings().worldOrigin,double(factor));
            renderer.DrawMeshBound(mesh,glm::vec3(pos),{1,0,0,0},glm::vec3(factor),
                                   *sea->faces[key.face],water.color,water.opacity,nullptr,nullptr,bindings);
        }
        renderer.EndTransparentPass();
        object->renderVisible = false; // flattened camera copy only
        return;
    }
}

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
            if (sea && sea->owner == object.id) sea.reset();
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
    if (sea && !keep.count(sea->owner)) sea.reset();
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
    sea.reset();
    planets.clear();
    sources.clear();
}
