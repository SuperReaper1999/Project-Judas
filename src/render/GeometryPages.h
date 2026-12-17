#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

struct MeshData;

namespace JudasRender {
// Position, normal, two UV sets and tangent in the bound MeshVertex buffer.
void BindMeshAttributes();

// Immutable indexed ranges share a VAO and one buffer for both vertex and
// element data. Ordinary draws, including shadows, address the same ranges.
// Only append into unused space: no moving live meshes or recycling ranges
// that could still be in flight. Renderer owns all calls on the GL thread.
class GeometryPages {
  public:
    struct Slice {
        unsigned page, vao, buffer, firstIndex;
        int baseVertex;
    };
    void Configure(bool enabled);
    std::optional<Slice> Append(const MeshData&);
    void Release(unsigned page, unsigned vertices, unsigned indices);
    unsigned DrawLimit() const { return drawLimit; }
    std::size_t AllocatedBytes() const { return allocated; }
    std::size_t LiveBytes() const { return live; }

  private:
    struct Page {
        unsigned vao=0, buffer=0;
        std::size_t capacity=0, end=0, live=0;
    };
    bool OpenPage();
    std::vector<Page> pages;
    unsigned current=0, drawLimit=0;
    std::size_t allocated=0, live=0;
};

// The GL indexed indirect and Vulkan VkDrawIndexedIndirectCommand layouts
// agree. Each firstInstance indexes this run's original model and tint.
struct IndexedCommand {
    std::uint32_t count, instanceCount, firstIndex;
    std::int32_t baseVertex;
    std::uint32_t firstInstance;
};
static_assert(sizeof(IndexedCommand)==20);
struct DistantRun {
    std::size_t offset=0;
    unsigned commands=0, triangles=0;
};
} // namespace JudasRender
