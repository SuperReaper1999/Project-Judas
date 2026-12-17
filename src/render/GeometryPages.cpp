#include "GeometryPages.h"
#include "GraphicsApi.h"
#include "MeshData.h"

#include <algorithm>
#include <cassert>
#include <cstdlib>
#include <cstring>

namespace JudasRender {
namespace {
constexpr std::size_t initialPage = 64 * 1024;
constexpr std::size_t maxPage = 2 * 1024 * 1024;
constexpr std::size_t slackLimit = 8 * 1024 * 1024;

std::size_t GeometryBytes(std::size_t vertices, std::size_t indices) {
    return vertices * sizeof(MeshVertex) + indices * sizeof(std::uint32_t);
}

bool Packable(const MeshData& data) {
    if (data.skeletal || !data.materials.empty() || !data.lods.empty() || !data.lodIndices.empty() ||
        data.vertices.empty() || data.indices.empty() || data.indices.size() % 3 ||
        data.indices.size() > 3 * 1024 || data.vertices.size() > initialPage / sizeof(MeshVertex) ||
        GeometryBytes(data.vertices.size(), data.indices.size()) > initialPage)
        return false;
    if (!data.primitives.empty()) {
        const auto& p = data.primitives.front();
        if (data.primitives.size() != 1 || p.first || p.count != data.indices.size() || p.material != -1)
            return false;
    }
    // An invalid local index must never address a neighbouring mesh.
    return std::all_of(data.indices.begin(), data.indices.end(),
                       [&](auto index) { return index < data.vertices.size(); });
}
} // namespace

void BindMeshAttributes() {
    const auto attribute = [](GLuint location, GLint size, std::size_t offset) {
        glVertexAttribPointer(location, size, GL_FLOAT, GL_FALSE, sizeof(MeshVertex),
                              reinterpret_cast<const void*>(offset));
        glEnableVertexAttribArray(location);
    };
    attribute(0, 3, offsetof(MeshVertex, position));
    attribute(1, 3, offsetof(MeshVertex, normal));
    attribute(2, 2, offsetof(MeshVertex, uv));
    attribute(8, 2, offsetof(MeshVertex, uv1));
    attribute(5, 4, offsetof(MeshVertex, tangent));
}

void GeometryPages::Configure(bool enabled) {
    drawLimit = 0;
#if !defined(__ANDROID__) && !defined(__EMSCRIPTEN__)
    const char* policy = std::getenv("JUDAS_DISTANT_GROUPS");
    if (!enabled || (policy && !std::strcmp(policy, "0")) ||
        !glDrawElementsBaseVertex || !glDrawElementsInstancedBaseVertex || !glMultiDrawElementsIndirect)
        return;
    drawLimit = 256;
    if (JudasVulkan::Active()) drawLimit = std::min(drawLimit, JudasVulkan::IndexedIndirectLimit());
    if (drawLimit < 2) drawLimit = 0;
#else
    (void)enabled;
#endif
}

bool GeometryPages::OpenPage() {
    // Start small for ordinary projects. Under streaming churn a few live
    // ranges can pin otherwise empty pages. Stop packing on excess slack.
    const auto capacity = std::clamp(allocated, initialPage, maxPage);
    if (allocated - live + capacity > slackLimit) return false;
    Page page;
    glGenBuffers(1, &page.buffer);
    if (!page.buffer) return false;
    glBindBuffer(GL_ARRAY_BUFFER, page.buffer);
    glBufferData(GL_ARRAY_BUFFER, GLsizeiptr(capacity), nullptr, GL_STATIC_DRAW);
    GLint bytes = 0;
    glGetBufferParameteriv(GL_ARRAY_BUFFER, GL_BUFFER_SIZE, &bytes);
    if (bytes == GLint(capacity)) glGenVertexArrays(1, &page.vao);
    if (!page.vao) {
        glDeleteBuffers(1, &page.buffer);
        return false;
    }
    glBindVertexArray(page.vao);
    BindMeshAttributes();
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, page.buffer);
    glBindVertexArray(0);
    page.capacity = capacity;
    allocated += capacity;
    auto it = std::find_if(pages.begin(), pages.end(), [](const Page& p) { return !p.buffer; });
    if (it == pages.end()) it = pages.emplace(it, page);
    else *it = page;
    current = unsigned(it - pages.begin()) + 1;
    return true;
}

std::optional<GeometryPages::Slice> GeometryPages::Append(const MeshData& data) {
    if (!drawLimit || !Packable(data)) return {};
    static_assert(sizeof(MeshVertex) % sizeof(std::uint32_t) == 0);
    const auto vertices = data.vertices.size() * sizeof(MeshVertex);
    const auto bytes = GeometryBytes(data.vertices.size(), data.indices.size());
    if ((!current || pages[current-1].end + bytes > pages[current-1].capacity) && !OpenPage())
        return {};
    Page& page = pages[current-1];
    const auto offset = page.end;
    glBindBuffer(GL_ARRAY_BUFFER, page.buffer);
#if !defined(__ANDROID__) && !defined(__EMSCRIPTEN__)
    if (JudasVulkan::Active()) {
        // The bridge normally renames a busy buffer on sub-data writes.
        // Only this never-used tail is writable, even during streaming.
        auto* target = static_cast<std::byte*>(glMapBufferRange(GL_ARRAY_BUFFER, GLintptr(offset),
            GLsizeiptr(bytes), GL_MAP_WRITE_BIT | GL_MAP_UNSYNCHRONIZED_BIT));
        if (!target) return {};
        std::memcpy(target, data.vertices.data(), vertices);
        std::memcpy(target + vertices, data.indices.data(), bytes - vertices);
        glUnmapBuffer(GL_ARRAY_BUFFER);
    } else
#endif
    {
        glBufferSubData(GL_ARRAY_BUFFER, GLintptr(offset), GLsizeiptr(vertices), data.vertices.data());
        glBufferSubData(GL_ARRAY_BUFFER, GLintptr(offset + vertices), GLsizeiptr(bytes - vertices), data.indices.data());
    }
    page.live += bytes;
    live += bytes;
    page.end += (bytes + sizeof(MeshVertex) - 1) / sizeof(MeshVertex) * sizeof(MeshVertex);
    return Slice{current, page.vao, page.buffer, unsigned((offset + vertices) / sizeof(std::uint32_t)),
                 int(offset / sizeof(MeshVertex))};
}

void GeometryPages::Release(unsigned handle, unsigned vertices, unsigned indices) {
    Page& page = pages.at(handle-1);
    const auto bytes = GeometryBytes(vertices, indices);
    assert(page.live >= bytes && live >= bytes);
    page.live -= bytes;
    live -= bytes;
    if (page.live) return;
    glDeleteVertexArrays(1, &page.vao);
    glDeleteBuffers(1, &page.buffer);
    allocated -= page.capacity;
    page = {};
    if (current == handle) current = 0;
}
} // namespace JudasRender
