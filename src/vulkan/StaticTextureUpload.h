#pragma once
#include <cstdint>

namespace JudasVulkan {
// Startup only. Finish large resident material uploads before their first draw.
void PrepareStaticTexture(std::uint32_t name);
}
