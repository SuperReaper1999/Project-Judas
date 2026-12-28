#include "GameWaterRuntimeInternal.h"
#include "SaveArchive.h"
#include <set>

namespace JudasWater {
unsigned WorldSystem::PersistenceVersion() const {
    for (const auto &[_, region] : regions_)
        if (region->seaLevel) return 2;
    return 1;
}
void WorldSystem::Persist(SaveArchive &archive, unsigned version) {
    archive.Require(version == 1 || version == 2, "unsupported grid-water participant version");
    if (!archive.reading && version == 1)
        archive.Require(PersistenceVersion() == 1, "controlled sea level requires version 2");
    std::uint32_t count = std::uint32_t(regions_.size());
    archive(count);
    archive.Require(count == regions_.size(), "grid-water owner count differs from the scene");
    std::set<std::uint64_t> seen;
    struct Pending {
        std::uint64_t owner;
        Grid grid;
        bool paused;
        std::optional<float> seaLevel;
        std::vector<glm::vec3> gravitySignature;
    };
    std::vector<Pending> pending;
    for (unsigned i = 0; i < count; ++i) {
        auto it = regions_.begin();
        std::advance(it, i);
        auto id = it->first;
        archive(id);
        archive.Require(seen.insert(id).second && regions_.count(id),
                        "unknown or duplicate grid-water owner");
        auto &region = *regions_.at(id);
        bool paused = region.paused;
        archive(paused);
        bool controlled = region.seaLevel.has_value();
        float level = region.seaLevel.value_or(0.f);
        if (version >= 2) {
            archive(controlled, level);
            archive.Require(controlled ? region.authored.seaEdge >= 0 && region.authored.seaEdge <= 3 &&
                                        level >= 0 && level <= region.authored.spacing * region.authored.countY
                                      : level == 0,
                            "invalid saved coastal reservoir level");
        }
        if (archive.reading) {
            Grid candidate;
            candidate.Persist(archive);
            const auto &before = region.grid.Configuration();
            const auto &after = candidate.Configuration();
            archive.Require(before.cells == after.cells && before.cellSize == after.cellSize &&
                                before.density == after.density &&
                                glm::length(before.origin - after.origin) <
                                    std::max(1e-5f, before.cellSize * 1e-4f) &&
                                std::abs(glm::dot(before.rotation, after.rotation)) > 1.f - 1e-5f,
                            "saved grid-water dimensions/material differ from their "
                            "scene component");
            // The snapshot stores the grid reference, not its derived field.
            // A restore-time query must see the same gravity as a live one.
            // Stage the signature too so a bad later record cannot change
            // the live region's sampling cache.
            Region scratch;
            scratch.owner = id;
            std::string error;
            if (!scratch.RefreshGravity(world_, candidate, error)) archive.Require(false, error);
            pending.push_back({id, std::move(candidate), paused,
                               version >= 2 && controlled ? std::optional<float>(level) : std::nullopt,
                               std::move(scratch.gravitySignature)});
        } else
            region.grid.Persist(archive);
    }
    if (archive.reading) {
        archive.Finish();
        // Separate networks cannot cancel each other's invalid balances.
        std::map<const Grid*,double> balances;
        for(const auto& saved:pending)
            balances[&regions_.at(saved.owner)->grid]=saved.grid.NetTransfer();
        while(!balances.empty()){
            std::set<const Grid*> group{balances.begin()->first};
            for(size_t n=0;n<links_.size();++n)
                for(const auto& link:links_)if(group.count(link.low) || group.count(link.high)){
                    group.insert(link.low);
                    group.insert(link.high);
                }
            double sum=0,scale=1;
            for(auto* grid:group){
                const double net=balances.at(grid);
                sum+=net;
                scale+=std::abs(net);
                balances.erase(grid);
            }
            archive.Require(group.size()==1 ? sum==0 : std::abs(sum)<=1e-9*scale,
                            "Finite water transfer balances disagree.");
        }
        for (auto &saved : pending) {
            auto &region = *regions_.at(saved.owner);
            region.grid = std::move(saved.grid);
            region.staging = Grid{};
            region.statics.clear();
            region.gravitySignature = std::move(saved.gravitySignature);
            region.error.clear();
            region.pendingStatics.clear();
            region.terrains.clear();
            region.pendingTerrains.clear();
            region.paused = saved.paused;
            region.seaLevel = saved.seaLevel;
            region.suspendRequested = region.planet != 0;
            region.suspended = region.wakeForMutation = false;
            region.runtimeMs = region.preparationMs = region.couplingMs = 0;
            // The next visible frame must not blend across a restore,
            // even when saved tick and current tick happen to match.
            region.surfaceInputs.clear();
            ++region.revision;
        }
        error_.clear();
    }
}
} // namespace JudasWater
