#pragma once
#include "JobSystem.h"
#include <algorithm>

namespace JudasWater::Detail {
// Borrow the resource pool only for a joined phase. The caller participates.
// No worker or pool reference survives publication, a grid copy or a save.
inline constexpr unsigned WaterLanes = 5;
inline bool ParallelGrid(JobSystem *jobs, std::size_t cellCount) {
    return cellCount >= 8192 && jobs && !jobs->IsShutDown();
}

// One ordered operation can run alongside many disjoint output ranges.
// The pool drains unclaimed ranges on the caller if helpers are unavailable.
template<class Range>
void GridRanges(JobSystem &jobs, const char *label, std::size_t count, std::size_t grain,
                const std::function<void()> &independent, Range range) {
    const std::size_t offset = independent ? 1 : 0;
    const auto ranges = (count + grain - 1) / grain;
    jobs.ParallelFor(offset + ranges, 1, WaterLanes, [&](std::size_t task) {
        if (task < offset) {
            independent();
            return;
        }
        const auto first = (task - offset) * grain;
        range(first, std::min(first + grain, count));
    }, label);
}
} // namespace JudasWater::Detail
