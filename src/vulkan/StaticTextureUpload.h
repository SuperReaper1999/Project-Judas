#pragma once
#include <cstdint>

namespace JudasVulkan {
// Startup only. Finish large resident material uploads before their first draw.
void PrepareStaticTexture(std::uint32_t name);
// Copy level zero without applying the destination's sRGB transfer function.
bool CopyColourBase(std::uint32_t source, std::uint32_t destination);
}
