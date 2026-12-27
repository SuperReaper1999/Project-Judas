#include "../road/RoadJunction.h"
#include "SaveArchive.h"
#include "TerrainRuntime.h"
#include "CollisionAsset.h"
#include "PerformanceProfiler.h"
#include "ResourceManager.h"
#include "RuntimeWorld.h"
#include "TerrainAsset.h"
#include "TerrainPlanetBinding.h"
#include "TerrainPlanetVolume.h"
#include "PlanetTiles.h"
#include "TerrainMetadata.h"
#include "TerrainMesher.h"
#include "TerrainNavigation.h"
#include "TerrainSamples.h"
#include "WorldPresentation.h"
#include <algorithm>
#include <chrono>
#include <stdexcept>

namespace TerrainV2 {
namespace {
using Clock = std::chrono::steady_clock;
double Milliseconds(Clock::time_point start) {
    return std::chrono::duration<double, std::milli>(Clock::now() - start).count();
}
} // namespace
size_t Runtime::PayloadBytes() const {
    return residentPayloadBytes +
           (source && source->storage ? source->storage->Statistics().bytes : 0) +
           (geometryCache ? geometryCache->Statistics().bytes : 0);
}
const RuntimeTerrainStatus &Runtime::State() const {
    if (source && source->storage) {
        const auto s = source->storage->Statistics();
        status.sourcePageBytes = s.bytes;
        status.sourcePageBudget = s.budget;
        status.sourcePages = s.entries;
        status.sourceEvictions = s.evictions;
    }
    if (geometryCache) {
        const auto s = geometryCache->Statistics();
        status.collisionPageBytes = s.bytes;
        status.collisionPageBudget = s.budget;
        status.collisionPages = s.entries;
        status.collisionEvictions = s.evictions;
    }
    const auto gpu = renderPages.Statistics();
    status.gpuPageBytes = gpu.bytes;
    status.gpuPageBudget = gpu.budget;
    status.gpuPages = gpu.entries;
    status.gpuEvictions = gpu.evictions;
    status.pagePrepareMs = renderPages.prepareMs;
    status.worstPagePrepareMs = renderPages.worstPrepareMs;
    status.bytes = PayloadBytes();
    return status;
}
Runtime::Runtime(RuntimeWorld &w, uint64_t id) : world(w), owner(id) {}
Runtime::~Runtime() {
    if (group)
        FinishGroup("Connected landscape removed before publication");
    if (auto *resources = world.Resources())
        for (const auto &id : materialDemand)
            resources->ReleaseRef(id);
    if (boundPlanet)
        world.UnbindPlanetTerrain(owner, boundPlanet);
    if (navigation)
        world.Navigation().RemoveSurface(owner);
    ReleaseGraphics();
    if (job.IsValid() && world.Resources() && world.Resources()->Jobs()) {
        world.Resources()->Jobs()->Cancel(job);
        world.Resources()->Jobs()->Forget(job);
    }
    for (auto &[_, r] : chunks) {
        if (r.body.IsValid())
            world.Physics().DestroyBody(r.body);
    }
}
std::vector<BodyHandle> Runtime::Bodies() const {
    std::vector<BodyHandle> out;
    for (const auto &[_, r] : chunks)
        if (r.body.IsValid())
            out.push_back(r.body);
    return out;
}
bool Runtime::Owns(BodyHandle body) const {
    return body.IsValid() && body.world == Seed().world && bodyIds.count(body.id);
}
std::string Runtime::ContactSurface(glm::vec3 point) const {
    // Only published planar heightfields have unambiguous paint beneath a contact.
    if (!source || source->chart || !source->edits.empty() ||
        std::all_of(source->layerSurfaces.begin(), source->layerSurfaces.end(),
                    [](const auto &name) { return name.empty(); }))
        return {};
    const auto *d = Definition();
    if (!d) return {};
    const auto local = glm::inverse(d->transform.rotation) * (point - d->transform.position);
    if (!(std::abs(local.x) <= (source->samplesX - 1) * source->spacing * .5f + .001f &&
          std::abs(local.z) <= (source->samplesZ - 1) * source->spacing * .5f + .001f))
        return {};
    try {
        const auto weights = Weights(*source, local.x, local.z);
        int best = 0;
        for (int i = 1; i < 4; ++i)
            if (weights[i] > weights[best]) best = i;
        return source->layerSurfaces[best];
    } catch (const std::runtime_error &) {
        // A missing backing page must not invalidate the physical hit.
        return {};
    }
}
SolidSnapshot Runtime::Solid() const {
    const auto *d = Definition();
    if (!source || !d || !d->body || !d->body->enabled || d->body->sensor ||
        !world.IsPublished(owner))
        return {};
    return {owner,        geometryRevision, source, d->transform.position, d->transform.rotation,
            geometryEpoch};
}
const SceneObject *Runtime::Definition() const {
    auto it = world.m_scriptDefinitions.find(owner);
    return it == world.m_scriptDefinitions.end() ? nullptr : &it->second;
}
BodyHandle Runtime::Seed() const {
    auto it = world.m_entityCategories.find(owner);
    return it == world.m_entityCategories.end() ? BodyHandle{} : it->second.body;
}
void Runtime::AppendPlanetAnchors(glm::dvec3 target, std::map<uint64_t,glm::vec3> &roots,
                                  std::vector<std::pair<BodyHandle,glm::vec3>> &bodies) const {
    if (!source || !source->chart) return;
    const auto *d = Definition();
    if (!d || !d->landscape) return;
    const auto it = world.m_planets.find(d->landscape->planet);
    if (it == world.m_planets.end()) return;
    // Round the root once, then add the local anchor in the same order as
    // cold construction. Shifting the already rounded chunk directly can put
    // the capsule one float step above/below a rebuilt triangle after reload.
    const auto p = PlanetTerrainPlacement(it->second->surface.settings, *source->chart, target).position;
    roots.emplace(owner, p);
    if (const auto seed = Seed(); seed.IsValid()) bodies.emplace_back(seed, p);
    for (const auto &[_, r] : chunks)
        if (r.body.IsValid())
            bodies.emplace_back(r.body, p + d->transform.rotation * r.geometry.chunk.anchor);
}
void Runtime::Synchronize() {
    if (!source && roadRecipe.empty())
        return;
    const auto *d = Definition();
    if (!d || !d->body)
        return;
    if (source && source->chart && (!boundPlanet || bindingPublished != world.IsPublished(owner))) {
        std::string error;
        if (!world.BindPlanetTerrain(owner, *source, error)) {
            status.error = error;
            return;
        }
        boundPlanet = d->landscape->planet;
        bindingPublished = world.IsPublished(owner);
    }
    if (navigation) {
        world.Navigation().SetSurfaceTransform(owner, d->transform);
        if (world.IsPublished(owner)) {
            if (!d->body->enabled || d->body->sensor) {
                world.Navigation().RemoveSurface(owner);
                navigationInstalled = false;
            } else {
                if (!navigationInstalled) {
                    std::string error;
                    navigationInstalled = world.Navigation().LoadSurface(owner, d->transform,
                                                                         navigation, error, false);
                    if (!navigationInstalled)
                        status.error = error;
                }
                world.Navigation().PublishSurfaces({owner});
            }
            status.navigation = navigationInstalled;
        }
    }
    auto &physics = world.Physics();
    std::string material;
    float friction = d->body->friction, restitution = d->body->restitution;
    physics.GetPhysicalMaterial(Seed(), material, friction, restitution);
    physics.SetBodyEnabled(Seed(), false);
    for (auto &[_, r] : chunks)
        if (r.body.IsValid()) {
            const auto position =
                d->transform.position + d->transform.rotation * r.geometry.chunk.anchor;
            const auto pose = physics.GetTransform(r.body);
            if (pose.position != position || pose.rotation != d->transform.rotation)
                physics.ResetBody(r.body, position, d->transform.rotation);
            physics.SetBodyEnabled(r.body, world.IsPublished(owner) && d->body->enabled);
            physics.SetCollisionFilter(r.body, d->body->collisionLayer, d->body->collisionMask);
            physics.SetBodySensor(r.body, d->body->sensor);
            physics.SetBodyTags(r.body, world.TagsOf(owner));
            physics.SetPhysicalMaterial(r.body, material, friction, restitution);
        }
}
bool Runtime::Create(Source value, std::string &error) {
    if (source || pending) {
        error = "terrain already initialized";
        return false;
    }
    if (!Validate(value, error))
        return false;
    std::vector<ChunkKey> keys;
    for (unsigned z = 0; z < value.ChunksZ(); ++z)
        for (unsigned x = 0; x < value.ChunksX(); ++x)
            keys.push_back({x, z});
    return Submit(std::make_shared<const Source>(std::move(value)), std::move(keys), error);
}
bool Runtime::Submit(std::shared_ptr<const Source> value, std::vector<ChunkKey> keys,
                     std::string &error, bool replaceAll) {
    if (!ValidateSubmission(*value, error))
        return false;
    if (source && !keys.empty())
        for (const auto &[id, other] : world.m_scriptDefinitions)
            if (id != owner && (!world.IsPublished(id) || world.RuntimeDefinition(id)) &&
                !other.landscape && other.navigationSurface && other.navigationSurface->enabled &&
                (other.navigationSurface->sources &
                 CategoryBit(Definition()->body->collisionLayer))) {
                error = "terrain editing cannot update a separate static navigation bake; "
                        "use source-owned landscape navigation or exclude its physical layer";
                return false;
            }
    auto *resources = world.Resources();
    auto work = std::make_shared<Work>();
    work->baseAsset = baseAsset;
    work->baseFingerprint = baseFingerprint;
    work->replaceAll = replaceAll;
    if (!replaceAll)
        work->raster = raster;
    work->source = std::move(value);
    work->cache = geometryCache;
    if (source && source->samplesX == work->source->samplesX &&
        source->samplesZ == work->source->samplesZ &&
        source->chunkCells == work->source->chunkCells &&
        source->spacing == work->source->spacing && SameHeights(*source, *work->source))
        work->lod = lod;
    std::optional<NavigationInput> nav;
    const auto *definition = Definition();
    if (definition->navigationSurface && definition->navigationSurface->enabled) {
        if (source && keys.empty())
            work->navigation = navigation;
        else {
            nav.emplace();
            nav->settings = *definition->navigationSurface;
            nav->profile = world.Navigation().Configuration().profiles.at(nav->settings.profile);
            if (!replaceAll)
                for (const auto &[key, part] : chunks)
                    nav->chunks[key] = {part.geometry.chunk.anchor, part.geometry.collision};
            if (!replaceAll) {
                nav->previous = navigation;
                nav->previousChunks = nav->chunks;
            }
        }
    }
    const auto pendingCount = keys.size();
    work->preservePresentation =
        source && !replaceAll && source->samplesX == work->source->samplesX &&
        source->samplesZ == work->source->samplesZ && source->spacing == work->source->spacing &&
        source->chunkCells == work->source->chunkCells && source->chart == work->source->chart;
    auto previous = source;
    auto handle = resources->Jobs()->Submit(
        [work, previous, keys = std::move(keys),
         nav = std::move(nav)](JobContext &context) mutable {
            if (!PrepareGeometry(*work, keys, [&] { return context.CancelRequested(); })) {
                if (context.CancelRequested())
                    context.ReportCancelled();
                else
                    context.SetError(work->error);
                return;
            }
            if (work->preservePresentation) {
                const auto start = Clock::now();
                work->changedSamples = ChangedSampleBounds(*previous, *work->source);
                work->changedMeshes = keys;
                work->milliseconds += Milliseconds(start);
            }
            if (nav) {
                const auto start = Clock::now();
                for (const auto &part : work->chunks)
                    nav->chunks[part.chunk.key] = {part.chunk.anchor, part.collision};
                const auto cancelled = [&] { return context.CancelRequested(); };
                if (PrepareNavigation(*nav, work->navigation, work->error, cancelled))
                    work->navigationCache =
                        NavigationSystem::PrepareSurface(work->navigation, work->error, cancelled);
                if (!work->navigationCache) {
                    if (context.CancelRequested())
                        context.ReportCancelled();
                    else
                        context.SetError(work->error);
                }
                work->milliseconds += Milliseconds(start);
            }
        },
        JobPriority::High, "terrain V2 dirty chunks");
    if (!handle.IsValid()) {
        error = "terrain job queue unavailable";
        return false;
    }
    pending = std::move(work);
    job = handle;
    status.busy = true;
    status.pendingChunks = pendingCount;
    status.error.clear();
    return true;
}
bool Runtime::ValidateSubmission(const Source &value, std::string &error) const {
    if (source && !PlanetVolume::SameHistory(*source, value)) {
        error = "An individual terrain edit cannot replace a shared excavation.";
        return false;
    }
    if (!source && PlanetVolume::Shared(value)) {
        const auto *d = Definition();
        const auto *db = world.Resources() ? world.Resources()->Assets() : nullptr;
        const auto *record = db && d && d->landscape ? db->Find(d->landscape->asset) : nullptr;
        AssetPages pages;
        if (!record || !pages.Open(record->path, error) ||
            !PlanetVolume::SameHistory(pages.Index().metadata, value)) {
            error = "Excavation must match the complete authored set of terrain patches.";
            return false;
        }
    }
    if (!world.ValidatePlanetTerrain(owner, value, error))
        return false;
    // The same resident budget applies to creation, restoration and edits.
    // A valid file is not permission to bypass the current runtime budget.
    if (!ValidateActiveChunkBudget(value, error))
        return false;
    if (pending) {
        error = "terrain edit pending; retry after publication";
        return false;
    }
    auto *d = Definition();
    auto *resources = world.Resources();
    if (d && d->body && d->body->sensor) {
        error = "landscape triangle collision cannot be a volume sensor; use a separate "
                "box, sphere or capsule trigger";
        return false;
    }
    if (!d || !d->body || d->body->motion != SceneBodyMotion::Static || d->parent || d->planet ||
        d->deformable || d->transform.scale != glm::vec3(1) || !Seed().IsValid()) {
        error = "landscape requires a root unit-scale static owner with no other geometry owner";
        return false;
    }
    if (d->navigationSurface &&
        (!d->navigationSurface->asset.empty() || d->navigationSurface->includeDynamic ||
         !(d->navigationSurface->sources & CategoryBit(d->body->collisionLayer)) ||
         !world.Navigation().Configuration().profiles.count(d->navigationSurface->profile) ||
         !ValidateNavigationComponents(*d, error))) {
        error = "terrain requires valid source-owned navigation settings and a registered profile";
        return false;
    }
    if (d->navigationSurface && d->navigationSurface->enabled) {
        NavigationInput input;
        input.settings = *d->navigationSurface;
        input.profile = world.Navigation().Configuration().profiles.at(input.settings.profile);
        if (!ValidateNavigationInput(input, error))
            return false;
    }
    if (!resources || !resources->Jobs()) {
        error = "terrain requires the project job system";
        return false;
    }
    if (auto *renderer = resources->GetRenderer()) {
        const auto limit = unsigned(std::max(0, renderer->Capabilities().limits.textureSize));
        // Source dimensions no longer describe a GPU allocation. Native
        // material pages are at most257square; packed vertex pages <=195wide.
        if (limit < 257) {
            error = "landscape render page requires a texture limit of at least257";
            return false;
        }
    }
    return true;
}
bool Runtime::Install(PreparedAsset &asset, std::string &error) {
    if (source || pending || asset.consumed || !asset.geometry.source || !asset.geometry.lod ||
        !asset.geometry.error.empty() ||
        asset.geometry.chunks.size() !=
            size_t(asset.geometry.source->ChunksX()) * asset.geometry.source->ChunksZ()) {
        error = "prepared terrain is incomplete, already consumed or owner is initialized";
        return false;
    }
    if (!ValidateSubmission(*asset.geometry.source, error))
        return false;
    const auto *definition = Definition();
    const bool navigationRequired =
        definition->navigationSurface && definition->navigationSurface->enabled;
    auto preparedDefinition = *definition;
    if (asset.geometry.navigation)
        preparedDefinition.navigationSurface = asset.geometry.navigation->settings;
    if (navigationRequired != bool(asset.geometry.navigation) ||
        (asset.geometry.navigation &&
         NavigationProperties(preparedDefinition) != NavigationProperties(*definition))) {
        error = "prepared terrain navigation does not match its staged owner";
        return false;
    }
    std::set<ChunkKey> keys;
    for (const auto &part : asset.geometry.chunks)
        if (part.chunk.key.x >= asset.geometry.source->ChunksX() ||
            part.chunk.key.z >= asset.geometry.source->ChunksZ() ||
            !keys.insert(part.chunk.key).second) {
            error = "prepared terrain chunk coverage is invalid";
            return false;
        }
    auto work = std::make_shared<Work>();
    static_cast<Preparation &>(*work) = std::move(asset.geometry);
    work->baseAsset = asset.asset;
    work->baseFingerprint = asset.fingerprint;
    asset.consumed = true;
    pending = std::move(work);
    const bool ok = Publish(error);
    pending.reset();
    if (ok)
        error.clear();
    status.error = error;
    return ok;
}
bool Runtime::Brush(glm::vec3 point, const Edit &brush, std::string &error) {
    if (brush.sequence) {
        error = "Use the planet editor to change shared excavation history.";
        return false;
    }
    if (!source) {
        error = "terrain not ready";
        return false;
    }
    auto *d = Definition();
    if (!d) {
        error = "terrain owner disappeared";
        return false;
    }
    auto next = std::make_shared<Source>(*source);
    auto edit = brush;
    if (!SourcePoint(*source, glm::inverse(d->transform.rotation) * (point - d->transform.position),
                     edit.point, error))
        return false;
    next->edits.push_back(edit);
    if (!Validate(*next, error))
        return false;
    auto affected = Affected(*next, edit);
    if (affected.empty()) {
        error = "brush outside terrain";
        return false;
    }
    return Submit(std::move(next), std::move(affected), error);
}
bool Runtime::Publish(std::string &error) {
    std::vector<BodyHandle> staged;
    if(!Stage(staged,error))return false;
    Commit(staged);
    return true;
}
void Runtime::Rollback(const std::vector<BodyHandle>& staged){
    if(pending->navigation!=navigation && pending->navigation)
        world.Navigation().DiscardStagedSurface(owner);
    for(auto body:staged)if(body.IsValid())world.Physics().DestroyBody(body);
}
bool Runtime::Stage(std::vector<BodyHandle>& staged,std::string& error){
    JUDAS_PROFILE_SCOPE("Terrain V2 publish");
    const auto start = Clock::now();
    const auto *d = Definition();
    if (!d) {
        error = "terrain owner disappeared before publication";
        return false;
    }
    auto &physics = world.Physics();
    unsigned layer = 0;
    CategoryMask mask = 0;
    const auto seed = Seed();
    if (!physics.GetCollisionFilter(seed, layer, mask)) {
        error = "terrain seed body disappeared";
        return false;
    }
    const bool navigationChanged = pending->navigation != navigation;
    if (navigationChanged && pending->navigation) {
        if (!pending->navigationCache) {
            error = "terrain navigation preparation has no complete runtime cache";
            return false;
        }
        if (!world.Navigation().LoadSurface(owner, d->transform, pending->navigation, error, false,
                                            pending->navigationCache.get()))
            return false;
    }
    try {
        staged.reserve(pending->chunks.size());
        // Allocate every replacement before retiring any old support. No step
        // can observe a half-excavated boundary or an absent collision patch.
        for (const auto &p : pending->chunks) {
            staged.emplace_back();
            auto &body = staged.back(); // rollback owns partially configured bodies too
            if (p.collision) {
                body = physics.CreateShape(
                    Shape::Cooked(p.collision, ""),
                    {d->transform.position + d->transform.rotation * p.chunk.anchor,
                     d->transform.rotation},
                    false, 0, d->body->friction, d->body->restitution);
                if (!body.IsValid())
                    throw std::runtime_error("Terrain collision allocation failed");
                physics.SetCollisionFilter(body, layer, mask);
                physics.SetBodyTags(body, world.TagsOf(owner));
            }
        }
        const auto parent = d->landscape ? d->landscape->planet : 0;
        if (pending->source->chart &&
            (boundPlanet != parent || !source || source->chart != pending->source->chart ||
             bindingPublished != world.IsPublished(owner))) {
            if (!world.BindPlanetTerrain(owner, *pending->source, error))
                throw std::runtime_error(error);
            if (boundPlanet && boundPlanet != parent)
                world.UnbindPlanetTerrain(owner, boundPlanet);
            boundPlanet = parent;
            bindingPublished = world.IsPublished(owner);
        }
    } catch (const std::exception &e) {
        Rollback(staged);
        error = e.what();
        return false;
    }
    status.publishMs=Milliseconds(start);
    return true;
}
// No worker, script, physics step or navigation query runs between the
// commits of a group. All collision sets and navigation caches already exist.
void Runtime::Commit(const std::vector<BodyHandle>& staged){
    const auto start=Clock::now();
    auto& physics=world.Physics();
    const auto seed=Seed();
    const bool navigationChanged=pending->navigation!=navigation;
    // Keep the last motor contact attributable until the next sweep. Only
    // remap an existing support to its replacement in the very same chunk.
    for (auto& [id, character] : world.m_characters) {
        auto& last = character.motor.result;
        if (!last.supported || !Owns(last.support)) continue;
        for (size_t i = 0; i < pending->chunks.size(); ++i) {
            const auto old = chunks.find(pending->chunks[i].chunk.key);
            if (old == chunks.end() || old->second.body.id != last.support.id) continue;
            if (staged[i].IsValid()) last.support = staged[i];
            break;
        }
    }
    for (size_t i = 0; i < pending->chunks.size(); ++i) {
        auto &p = pending->chunks[i];
        auto &r = chunks[p.chunk.key];
        if (r.body.IsValid()) {
            bodyIds.erase(r.body.id);
            physics.DestroyBody(r.body);
        }
        r.body = staged[i];
        if (r.body.IsValid())
            bodyIds.insert(r.body.id);
        r.triangles = p.triangles;
        // Ordinary landscapes draw from a shared grid and the source height
        // image. Collision owns its immutable cook; navigation consumes that
        // cook too. Keep unique draw streams only for excavations and curved
        // patches, whose geometry cannot be reconstructed by the shared grid.
        if (!p.chunk.volumetric && !pending->source->chart)
            p.chunk.mesh = {};
        r.geometry = std::move(p);
    }
    if (pending->replaceAll) {
        std::set<ChunkKey> retained;
        for (const auto &p : pending->chunks)
            retained.insert(p.chunk.key);
        for (auto it = chunks.begin(); it != chunks.end();)
            if (!retained.count(it->first)) {
                if (it->second.body.IsValid()) {
                    bodyIds.erase(it->second.body.id);
                    physics.DestroyBody(it->second.body);
                }
                it = chunks.erase(it);
            } else
                ++it;
    }
    // The ordinary owner is only an identity/placement anchor once the first
    // terrain revision exists. Never leave an uncut heightfield underneath it.
    physics.SetBodyEnabled(seed, false);
    if (!pending->chunks.empty() || !source) {
        ++geometryRevision;
        geometryEpoch = std::make_shared<const unsigned char>(0);
    }
    CommitPresentation();
    source = pending->source;
    SyncMaterialDemand(true);
    geometryCache = pending->cache;
    baseAsset = pending->baseAsset;
    baseFingerprint = pending->baseFingerprint;
    raster = std::move(pending->raster);
    lod = pending->lod;
    navigation = pending->navigation;
    if (navigationChanged) {
        navigationInstalled = bool(navigation);
        if (!navigation)
            world.Navigation().RemoveSurface(owner);
        else if (world.IsPublished(owner))
            world.Navigation().PublishSurfaces({owner});
        world.Navigation().RequestEditedRouteRefresh(false);
    }
    status.ready = true;
    status.navigation = bool(navigation);
    ++status.revision;
    status.prepareMs = pending->milliseconds;
    status.samples = SampleCount(*source);
    status.bytes = status.samples * (sizeof(float) + sizeof(glm::vec4));
    status.triangles = 0;
    status.chunks = chunks.size();
    status.volumeChunks = 0;
    residentPayloadBytes = SourcePayloadBytes(*source, lod.get()) +
                           raster.size() * sizeof(RasterChanges::value_type) +
                           NavigationPayloadBytes(navigation.get());
    for (const auto &[_, r] : chunks) {
        const auto &c = r.geometry.chunk;
        status.triangles += r.triangles;
        status.bytes +=
            c.mesh.vertices.size() * sizeof(MeshVertex) + c.mesh.indices.size() * sizeof(uint32_t);
        status.volumeChunks += c.volumetric;
        residentPayloadBytes += r.geometry.PayloadBytes();
    }
    Synchronize();
    status.publishMs += Milliseconds(start);
}
void Runtime::FinishEdit(std::string error) {
    if (job.IsValid()) {
        auto *jobs = world.Resources()->Jobs();
        if (!jobs->IsFinished(job)) {
            jobs->Cancel(job);
            jobs->Wait(job);
        }
        jobs->Forget(job);
    }
    job = {};
    pending.reset();
    group.reset();
    status.busy = false;
    status.pendingChunks = 0;
    status.error = std::move(error);
}
void Runtime::FinishGroup(const std::string &error) {
    const auto participants = group;
    for (const auto &member : *participants)
        member.tile->FinishEdit(error);
}
void Runtime::Advance() {
    if (!pending)
        return;
    auto *jobs = world.Resources()->Jobs();
    std::string error;
    auto prepared = [&](JobHandle handle) {
        if (jobs->StateOf(handle) == JobState::Completed) return true;
        error = jobs->ErrorOf(handle);
        if (error.empty()) error = "Terrain preparation cancelled";
        return false;
    };
    if (!group) {
        if (!jobs->IsFinished(job)) return;
        if (prepared(job)) Publish(error);
        FinishEdit(std::move(error));
        return;
    }
    for (const auto &member : *group) {
        const auto handle = member.tile->job;
        if (handle.IsValid() && !jobs->IsFinished(handle)) return;
    }
    const auto *anchor = group->front().tile->Definition();
    for (const auto &member : *group) {
        const auto *tile = member.tile;
        const auto *d = tile->Definition();
        if (!anchor || !d || !d->body || !world.IsPublished(tile->owner) ||
            d->body->sensor || d->body->enabled != member.enabled ||
            d->transform.position - anchor->transform.position != member.offset ||
            d->transform.rotation.x != 0 || d->transform.rotation.y != 0 ||
            d->transform.rotation.z != 0 || d->transform.scale != glm::vec3(1)) {
            FinishGroup("Connected terrain must remain live and aligned until publication");
            return;
        }
        if (tile->job.IsValid() && !prepared(tile->job)) {
            FinishGroup(error);
            return;
        }
    }
    // Allocate every new body and stage every navigation cache before retiring
    // any support. Stage rolls its own work back on failure.
    std::vector<std::vector<BodyHandle>> staged(group->size());
    for (size_t i = 0; i < group->size(); ++i) {
        auto *tile = (*group)[i].tile;
        if (tile->job.IsValid() && !tile->Stage(staged[i], error)) {
            while (i > 0) {
                --i;
                auto *previous = (*group)[i].tile;
                if (previous->job.IsValid()) previous->Rollback(staged[i]);
            }
            FinishGroup(error);
            return;
        }
    }
    for (size_t i = 0; i < group->size(); ++i) {
        auto *tile = (*group)[i].tile;
        if (tile->job.IsValid()) tile->Commit(staged[i]);
    }
    FinishGroup({});
}
void Runtime::Wait() {
    if (!pending) return;
    auto *jobs = world.Resources()->Jobs();
    if (group) {
        for (const auto &member : *group)
            if (member.tile->job.IsValid()) jobs->Wait(member.tile->job);
    } else {
        jobs->Wait(job);
    }
    Advance();
}
} // namespace TerrainV2


// Short, synchronous gameplay edits. Keep the previous resident until both
// strips, the immutable triangle cook and a replacement body are ready.
bool TerrainV2::Runtime::SetRoad(const std::vector<glm::vec3>& points,float width,std::string& error,
                                 const std::vector<float>& banks,RoadLayout layout,Runtime* bed,Runtime* neighbour,
                                 float shoulder,float clearance) {
    const auto* d=Definition();
    if(source || pending || !d || !d->body || d->body->motion!=SceneBodyMotion::Static ||
       d->body->sensor || d->parent || d->planet || d->landscape || d->deformable ||
       d->navigationSurface || d->transform.scale!=glm::vec3(1) || !Seed().IsValid()){
        error="Road requires a dedicated static root with unit scale and no landscape, sensor or navigation bake";
        return false;
    }
    if(points.size()<2 || points.size()>32 || !(width>=4 && width<=16)){
        error="Road requires 2-32 local points and a width of 4-16 metres";
        return false;
    }
    const bool junction=layout!=RoadLayout::Strip;
    const bool crossroads=layout==RoadLayout::Crossroads;
    float length=0;
    for(size_t i=1;!junction && i<points.size();++i){
        length+=glm::distance(points[i-1],points[i]);
        if(!(length<=256) || points[i]==points.front()){
            error="Use an open road of at most 256 metres";
            return false;
        }
    }
    RoadSpline::Bend bend;
    RoadSpline::Profile profile;
    profile.width=width;
    std::vector<RoadSpline::Section> sections;
    if(!banks.empty()){
        if(banks.size()!=points.size()){error="Expected one bank per control point";return false;}
        sections.resize(points.size());
        for(size_t i=0;i<banks.size();++i)sections[i].bank=banks[i];
    }
    const bool banked=std::any_of(banks.begin(),banks.end(),[](float v){return v!=0;});
    if(junction){
        if(banked){error="Junctions require zero bank";return false;}
        if(crossroads && glm::distance(d->transform.rotation*glm::vec3(0,1,0),glm::vec3(0,1,0))>1e-5f){
            error="Crossroads require an upright owner";
            return false;
        }
        if(!RoadSpline::GenerateRuntimeJunction(crossroads?RoadSpline::Cross:RoadSpline::Tee,points,profile,bend,error))
            return false;
    }else if(!RoadSpline::Generate(points,width,bend,error,false,&profile,false,sections))return false;
    auto cook=std::make_shared<CollisionAsset>();
    if(!CookCollision(bend.surface,{},*cook,error))return false;
    SaveArchive archive;
    uint32_t count=uint32_t(points.size());
    archive(count,width);
    for(auto p:points)archive(p);
    if(banked)for(float bank:banks)archive(bank);
    auto recipe=(crossroads?"JROADX":junction?"JROADT":banked?"JROAD2":"JROAD1")+archive.bytes;
    decltype(chunks) next;
    auto& resident=next[ChunkKey{}];
    resident.geometry.collision=cook;
    resident.triangles=bend.surface.indices.size()/3;
    decltype(bodyIds) ids;
    auto& physics=world.Physics();
    try {
        resident.body=physics.CreateShape(Shape::Cooked(cook,""),
            {d->transform.position,d->transform.rotation},false,0,d->body->friction,d->body->restitution);
        if(!resident.body.IsValid()){error="Road collision allocation failed";return false;}
        ids.insert(resident.body.id);
        if(bed){
            // This actor stays invisible to queries during the synchronous
            // terrain prepare/commit. No script or step runs before the swap.
            physics.SetBodyEnabled(resident.body,false);
            if(d->transform.rotation!=glm::quat(1,0,0,0) || !d->body->enabled ||
               !world.IsPublished(owner)){
                error="Grade requires an active axis-aligned road owner";
                physics.DestroyBody(resident.body);
                return false;
            }
            if(!bed->GradeBed(bend,profile,d->transform.position,neighbour,shoulder,clearance,error)){
                physics.DestroyBody(resident.body);
                return false;
            }
        }
    }catch(const std::exception& e){
        if(resident.body.IsValid())physics.DestroyBody(resident.body);
        error=e.what();
        return false;
    }
    ReleaseGraphics();
    resident.geometry.chunk.mesh=std::move(bend.visual);
    chunks.swap(next);
    bodyIds.swap(ids);
    roadRecipe.swap(recipe);
    roadWidth = width;
    roadJunctionVertices = bend.junctionVertices;
    roadLayout = layout;
    Synchronize();
    for(auto& [_,old]:next)physics.DestroyBody(old.body);
    status.ready=true;
    ++status.revision;
    status.chunks=1;
    status.triangles=resident.triangles;
    const auto& mesh=resident.geometry.chunk.mesh;
    status.bytes=residentPayloadBytes=resident.geometry.PayloadBytes()+roadRecipe.size()+
        mesh.vertices.size()*sizeof(MeshVertex)+mesh.indices.size()*sizeof(uint32_t)+
        cook->vertices.size()*sizeof(glm::dvec3)+cook->faces.size()*sizeof(CollisionFace)+
        cook->nodes.size()*sizeof(CollisionNode)+cook->order.size()*sizeof(uint32_t);
    status.error.clear();
    return true;
}
