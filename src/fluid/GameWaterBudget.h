#pragma once
#include "SaveArchive.h"
#include <algorithm>

namespace JudasWater {
// Grid::Persist uses 40 bytes per cell, at most three 12-byte faces,
// 16 bytes of volume masks, three pairs of 16-bit apertures and at most
// one 22-byte gas pocket per cell. Round up for the liquid participant.
// Charge at least a page per owner for headers and small-domain overhead.
// A sleeping field remains queryable, so it cannot be free or unlimited.
struct DomainBudget {
    static constexpr std::size_t ActiveCells = 262144;
    std::size_t fixedCells = 0, ledger = sizeof(std::uint32_t);
    unsigned fixedOwners = 0;

    bool Admit(std::int64_t cells, bool geographic, std::string &error) {
        if (cells < 8 || cells > std::int64_t(ActiveCells)) {
            error = "Each Advanced grid needs 2 or more cells per side and at most 262144 cells.";
            return false;
        }
        if (!geographic) {
            if (++fixedOwners > 8) {
                error = "At most eight always-resident grid-water regions are supported.";
                return false;
            }
            fixedCells += cells;
        }
        if (geographic) largestPond = std::max(largestPond, std::size_t(cells));
        if (fixedCells + largestPond > ActiveCells) {
            error = "Active grid-water cell budget exceeds 262144. Increase cell size or reduce the footprint.";
            return false;
        }
        ledger += 4096 + 128 * cells;
        if (ledger > SaveArchive::Limit) {
            error = "Water state would exceed its 64 MiB save reservation. Use larger cells or Basic water.";
            return false;
        }
        return true;
    }
  private:
    std::size_t largestPond = 0;
};
} // namespace JudasWater
