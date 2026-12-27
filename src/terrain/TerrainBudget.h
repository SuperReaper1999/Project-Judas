#pragma once
#include <cstddef>

namespace TerrainV2 {
// Resident native terrain owners. Streaming regions make separate reservations.
inline constexpr std::size_t MaxActiveOwners=8;
}
