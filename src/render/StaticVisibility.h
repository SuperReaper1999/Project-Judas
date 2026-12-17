#pragma once

#include "../Broadphase.h"
#include "../Scene.h"
#include "../Visibility.h"
#include "RenderTypes.h"

#include <cmath>
#include <cstdint>
#include <vector>

namespace JudasRender {

// A render-only tree. Physics proxies can have different bounds (or no
// visual at all). Unproven owners remain in the ordered traversal.
class StaticVisibility {
public:
    static constexpr std::size_t kMinimumOwners = 256;

    // The same proof that lets a leaf keep its bounds also fixes the pose
    // and layer used to build them. Keep no pointers into the live world.
    struct Presentation {
        SceneTransform pose;
        unsigned layer = 0;
        bool entityVisible = true;
        MeshHandle mesh;
    };

    StaticVisibility(std::size_t size, std::uint64_t origin, std::uint64_t resources)
        : originRevision(origin), resourceRevision(resources),
          leaves(size), always((size + 63) / 64) {}

    bool Matches(std::size_t size, std::uint64_t origin, std::uint64_t resources) const {
        return leaves.size() == size && origin == originRevision && resources == resourceRevision;
    }

    void Add(unsigned i, const VisualBounds& bounds, const Presentation& presentation) {
        if (!bounds.Valid() || !std::isfinite(glm::dot(bounds.min, bounds.min)) ||
            !std::isfinite(glm::dot(bounds.max, bounds.max))) {
            Mark(always, i);
            return;
        }
        leaves[i] = {tree.CreateProxy({bounds.min, bounds.max}, i), presentation};
    }

    const Presentation* Indexed(std::size_t i) const {
        return leaves[i].proxy == DynamicAabbTree::kNull ? nullptr : &leaves[i].presentation;
    }

    void SetEntityVisible(std::size_t i, bool visible) {
        if (i < leaves.size()) leaves[i].presentation.entityVisible = visible;
    }

    // A script can move a body-free visual every tick. Remove just that
    // leaf until the next rebuild instead of invalidating the entire tree.
    void Exclude(std::size_t i) {
        if (i >= leaves.size() || leaves[i].proxy == DynamicAabbTree::kNull) return;
        tree.DestroyProxy(leaves[i].proxy);
        leaves[i].proxy = DynamicAabbTree::kNull;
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
    struct Leaf {
        int proxy = DynamicAabbTree::kNull;
        Presentation presentation;
    };
    std::vector<Leaf> leaves;
    std::vector<std::uint64_t> always;
};

} // namespace JudasRender
