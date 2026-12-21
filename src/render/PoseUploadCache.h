#pragma once
#include <glm/mat4x4.hpp>
#include <array>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace JudasRender {
// One immutable buffer per distinct palette in a frame. Draws can arrive
// from different owners or reuse a mutable vector, so compare actual bytes.
class PoseUploadCache {
public:
    static constexpr std::size_t Slots = 256, MaxJoints = 256;
    struct Lookup { std::size_t slot; bool upload; };
    Lookup Resolve(const std::vector<glm::mat4>& pose) {
        if (pose.empty() || pose.size() > MaxJoints) return {Slots, true};
        auto bytes = [](const auto& matrices) {
            return std::string_view(reinterpret_cast<const char*>(matrices.data()),
                                    matrices.size() * sizeof(glm::mat4));
        };
        auto it = index.find(bytes(pose));
        if (it != index.end()) return {it->second, false};
        const auto slot = index.size();
        if (slot < Slots) {
            snapshots[slot] = pose;
            index.emplace(bytes(snapshots[slot]), slot);
        }
        return {slot, true};
    }
    void Clear() { index.clear(); }
    PoseUploadCache() = default;
    PoseUploadCache(const PoseUploadCache&) = delete;
    PoseUploadCache& operator=(const PoseUploadCache&) = delete;
private:
    // Views point into stable slots. Clear the index before recycling slots.
    std::array<std::vector<glm::mat4>, Slots> snapshots;
    std::unordered_map<std::string_view, std::size_t> index;
};
}
