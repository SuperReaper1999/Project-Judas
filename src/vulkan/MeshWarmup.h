#pragma once
#include <cstdint>

#if defined(JUDAS_VULKAN)
namespace JudasVulkan {
// Owner-thread entry points. A single player load can queue one static
// vertex layout and its instanced equivalent, without submitting a draw.
void RequestMeshWarmup(bool enabled, bool linear);
void WarmBoundMesh(std::uint32_t general, std::uint32_t solid, std::uint32_t instanceStride);
void WarmFullscreen(std::uint32_t program, bool linear);
void FinishMeshWarmup(std::uint64_t generation = 0);
}
#endif
