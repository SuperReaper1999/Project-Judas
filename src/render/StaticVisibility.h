#pragma once

#include "../Broadphase.h"
#include "../Visibility.h"

#include <cmath>
#include <cstdint>
#include <vector>

namespace JudasRender {

// A render-only tree. Physics proxies can have different bounds (or no
// visual at all). Unproven owners remain in the ordered traversal.
class StaticVisibility {
public:
    static constexpr std::size_t kMinimumOwners = 256;

    StaticVisibility(std::size_t size, std::uint64_t origin, std::uint64_t resources)
        : originRevision(origin), resourceRevision(resources),
          proxies(size, DynamicAabbTree::kNull), always((size + 63) / 64) {}

    bool Matches(std::size_t size, std::uint64_t origin, std::uint64_t resources) const {
        return proxies.size() == size && origin == originRevision && resources == resourceRevision;
    }

    void Add(unsigned i, const VisualBounds& bounds) {
        if (!bounds.Valid() || !std::isfinite(glm::dot(bounds.min, bounds.min)) ||
            !std::isfinite(glm::dot(bounds.max, bounds.max))) {
            Mark(always, i);
            return;
        }
        proxies[i] = tree.CreateProxy({bounds.min, bounds.max}, i);
    }

    // A script can move a body-free visual every tick. Remove just that
    // leaf until the next rebuild instead of invalidating the entire tree.
    void Exclude(std::size_t i) {
        if (i >= proxies.size() || proxies[i] == DynamicAabbTree::kNull) return;
        tree.DestroyProxy(proxies[i]);
        proxies[i] = DynamicAabbTree::kNull;
        Mark(always, i);
    }

    // One view for a draw, or the union of this camera's light frusta
    // for a shared caster snapshot. Preserve authored order, including
    // the relative positions of unindexed owners and transparent draws.
    template<class Visit>
    static void ForEach(const StaticVisibility* index, std::size_t size,
                        const Frustum* views, std::size_t count,
                        StaticTraversalStats& stats, Visit visit) {
        stats.inputs += unsigned(size);
        if (!index || !count) {
            stats.visited += unsigned(size);
            for (std::size_t i = 0; i < size; ++i) visit(i);
            return;
        }
        auto selected = index->always;
        index->tree.QueryIf([&](const Aabb& b, bool leaf) {
            if (leaf) ++stats.leafTests;
            for (std::size_t i = 0; i < count; ++i)
                if (views[i].IsVisible({b.min, b.max})) return true;
            if (!leaf) ++stats.branchesRejected;
            return false;
        }, [&](int proxy) { Mark(selected, index->tree.UserData(proxy)); });
        for (std::size_t word = 0; word < selected.size(); ++word) {
            auto bits = selected[word];
            for (std::size_t i = word * 64; bits; ++i, bits >>= 1) {
                if (!(bits & 1)) continue;
                ++stats.visited;
                visit(i);
            }
        }
    }

private:
    static void Mark(std::vector<std::uint64_t>& words, std::size_t i) {
        words[i / 64] |= std::uint64_t{1} << (i % 64);
    }
    std::uint64_t originRevision, resourceRevision;
    DynamicAabbTree tree;
    std::vector<int> proxies;
    std::vector<std::uint64_t> always;
};

} // namespace JudasRender
