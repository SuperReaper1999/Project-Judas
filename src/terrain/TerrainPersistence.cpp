#include "TerrainPersistence.h"
#include "ResourceManager.h"
#include "RuntimeWorld.h"
#include "SaveArchive.h"
#include "TerrainAsset.h"
#include "TerrainMetadata.h"
#include "TerrainPlanetVolume.h"
#include "TerrainRuntime.h"
#include "TerrainSamples.h"
#include <algorithm>
#include <set>
namespace TerrainV2 {
namespace {
bool SameLayout(const Source &a, const Source &b) {
    return a.samplesX == b.samplesX && a.samplesZ == b.samplesZ && a.chunkCells == b.chunkCells &&
           a.spacing == b.spacing && a.bottom == b.bottom && a.top == b.top && a.chart == b.chart;
}
std::vector<ChunkKey> RestoreChunks(const Source *before, const Source &after) {
    std::set<ChunkKey> dirty;
    if (!before || !SameLayout(*before, after)) {
        for (unsigned z = 0; z < after.ChunksZ(); ++z)
            for (unsigned x = 0; x < after.ChunksX(); ++x)
                dirty.insert({x, z});
    } else {
        auto add = [&](const Edit &edit) {
            const auto affected = Affected(after, edit);
            dirty.insert(affected.begin(), affected.end());
        };
        // Height interpolation and normals affect the neighbouring samples too.
        const float halfX = (after.samplesX - 1) * after.spacing * .5f,
                    halfZ = (after.samplesZ - 1) * after.spacing * .5f;
        for (auto i : ChangedHeights(*before, after))
            add({Edit::Kind::Remove,
                 {float(i % after.samplesX) * after.spacing - halfX, 0,
                  float(i / after.samplesX) * after.spacing - halfZ},
                 after.spacing});
        // Rebuild both the removed and newly affected volume bands. The journal
        // order remains authoritative; this is only dependency invalidation.
        auto sameEdit = [](const Edit &a, const Edit &b) {
            return a.kind == b.kind && a.point == b.point && a.radius == b.radius &&
                   a.sequence == b.sequence && a.model == b.model;
        };
        size_t first = 0;
        while (first < before->edits.size() && first < after.edits.size() &&
               sameEdit(before->edits[first], after.edits[first]))
            ++first;
        for (size_t i = first; i < before->edits.size(); ++i)
            add(before->edits[i]);
        for (size_t i = first; i < after.edits.size(); ++i)
            add(after.edits[i]);
    }
    std::vector<ChunkKey> keys(dirty.begin(), dirty.end());
    std::sort(keys.begin(), keys.end(),
              [](auto a, auto b) { return a.z == b.z ? a.x < b.x : a.z < b.z; });
    return keys;
}
} // namespace
void Runtime::BindAsset(std::string id, std::string fingerprint) {
    if (pending) {
        pending->baseAsset = std::move(id);
        pending->baseFingerprint = std::move(fingerprint);
    } else {
        baseAsset = std::move(id);
        baseFingerprint = std::move(fingerprint);
    }
}
bool Runtime::Capture(std::string &bytes, std::string &error) const {
    if(!roadRecipe.empty()){bytes=roadRecipe;return true;}
    if (pending) {
        error = "terrain edit pending";
        return false;
    }
    if (!source) {
        bytes.clear();
        return true;
    }
    if (!baseAsset.empty()) {
        try {
            SaveArchive archive;
            auto metadata = SerializeMetadata(*source);
            auto id = baseAsset, digest = baseFingerprint;
            archive(id, digest, metadata);
            if (!raster.empty()) {
                auto changes = raster;
                archive(changes);
            }
            if (archive.bytes.size() + ReferenceMagic.size() > MaximumSnapshotBytes)
                throw std::runtime_error("terrain reference exceeds the save string budget");
            bytes =
                std::string(raster.empty() ? ReferenceMagic : RasterReferenceMagic) + archive.bytes;
            error.clear();
            return true;
        } catch (const std::exception &e) {
            error = e.what();
            return false;
        }
    }
    std::vector<uint8_t> encoded;
    if (!EncodeAsset(*source, encoded, error))
        return false;
    if (encoded.size() > MaximumSnapshotBytes) {
        error = "terrain snapshot exceeds the save string budget; split editable terrain into "
                "streamed regions";
        return false;
    }
    bytes.assign(reinterpret_cast<const char *>(encoded.data()), encoded.size());
    return true;
}
bool Runtime::Restore(const std::string &bytes, std::string &error, bool asynchronous) try {
    if (bytes.size() > MaximumSnapshotBytes) {
        error = "terrain snapshot exceeds the 8 MiB continuation budget";
        return false;
    }
    const bool banked=bytes.compare(0,6,"JROAD2")==0;
    const bool tee=bytes.compare(0,6,"JROADT")==0;
    const bool crossroads=bytes.compare(0,6,"JROADX")==0;
    if(crossroads || tee || banked || bytes.compare(0,6,"JROAD1")==0){
        auto payload=bytes.substr(6);
        SaveArchive archive(payload);
        uint32_t count=0;
        float width=0;
        archive(count,width);
        archive.Require(count>=2 && count<=32,"invalid road control count");
        std::vector<glm::vec3> points(count);
        for(auto& p:points)archive(p);
        std::vector<float> banks(banked?count:0);
        for(auto& bank:banks)archive(bank);
        archive.Finish();
        const auto layout=crossroads?RoadLayout::Crossroads:tee?RoadLayout::Tee:RoadLayout::Strip;
        return SetRoad(points,width,error,banks,layout);
    }
    if(!roadRecipe.empty()){error="Cannot replace road with landscape";return false;}
    if (pending) {
        error = "terrain restore while edit pending";
        return false;
    }
    Source next;
    std::string assetId, digest;
    RasterChanges changes;
    if (IsReferenceSnapshot(bytes)) {
        try {
            SaveArchive archive(bytes.substr(ReferenceMagic.size()));
            std::string metadata;
            archive(assetId, digest, metadata);
            if (bytes.compare(0, 8, RasterReferenceMagic) == 0)
                archive(changes);
            archive.Finish();
            auto *assets = world.Resources() ? world.Resources()->Assets() : nullptr;
            auto *record = assets ? assets->Find(assetId) : nullptr;
            if (!record || record->missing || record->type != AssetType::Terrain)
                throw std::runtime_error(
                    "saved terrain base asset is missing or has the wrong type");
            AssetPages pages;
            Source base;
            if (!pages.Open(record->path, error) || pages.Index().fingerprint != digest)
                throw std::runtime_error(
                    "saved terrain base has changed; an explicit content migration is required");
            if (!ParseMetadata(metadata, next, error))
                throw std::runtime_error(error);
            if (!SameLayout(next, pages.Index().metadata) || !PlanetVolume::SameHistory(next,pages.Index().metadata))
                throw std::runtime_error(
                    "saved terrain base lattice does not match its immutable asset");
            // Restore verifies a fresh native file snapshot. A warm cache must
            // not conceal a changed/corrupted source on disk.
            if (!SampleStorage::Open(record->path, 8 * 1024 * 1024, base, error))
                throw std::runtime_error(error);
            next.storage = base.storage->WithChanges(changes);
            if (!Validate(next, error))
                throw std::runtime_error(error);
        } catch (const std::exception &e) {
            error = e.what();
            return false;
        }
    } else if (!(IsAsset(bytes) ? DecodeAsset(bytes, next, error) : Parse(bytes, next, error)))
        return false;
    if (!next.storage) {
        Source paged;
        if (!SampleStorage::Spill(next, 8 * 1024 * 1024, paged, error))
            return false;
        next = std::move(paged);
    }
    if ((source && !PlanetVolume::SameHistory(*source,next)) ||
        (!source && PlanetVolume::Shared(next) && !IsReferenceSnapshot(bytes))) {
        error = "Cannot restore part of a geographic excavation against different terrain.";
        return false;
    }
    const bool replaceAll = !source || !SameLayout(*source, next);
    auto keys = RestoreChunks(source.get(), next);
    if (!Submit(std::make_shared<const Source>(std::move(next)), std::move(keys), error,
                replaceAll))
        return false;
    BindAsset(std::move(assetId), std::move(digest));
    pending->raster = std::move(changes);
    if (!asynchronous) {
        Wait();
        error = status.error;
        return error.empty() && status.ready;
    }
    return true;
} catch (const std::exception &e) {
    error = e.what();
    return false;
}
} // namespace TerrainV2
