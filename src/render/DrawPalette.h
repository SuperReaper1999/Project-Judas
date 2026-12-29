#pragma once
#include "../SkeletalAnimation.h"
#include "../MeshData.h"
#include "StructuralSkinState.h"
#include <array>
#include <cstring>
#include <map>

namespace JudasRender {
// Only operate on the private decoded upload, never the source model. A joint
// shared by two parts is interchangeable only with the exact same inverse bind.
// Keep the first occurrence, including unused entries (conservative bounds).
inline void PrepareDrawPalette(MeshData& mesh) {
    if (!mesh.skeletal || !mesh.skeletal->drawSlots.empty()) return;
    const auto& rig = mesh.skeletal->skeleton;
    const auto count = rig.skinNodes.size();
    if (count <= kStructuralSectionLimit || count > kModelPaletteLimit ||
        count != rig.inverseBind.size() || mesh.skinVertices.size() != mesh.vertices.size()) return;

    using MatrixBytes = std::array<unsigned char, sizeof(glm::mat4)>;
    std::map<std::pair<int, MatrixBytes>, unsigned> slots;
    std::vector<unsigned> indices(count), first;
    for (unsigned i = 0; i < count; ++i) {
        MatrixBytes bytes;
        std::memcpy(bytes.data(), &rig.inverseBind[i], bytes.size());
        auto [entry, fresh] = slots.emplace(std::make_pair(rig.skinNodes[i], bytes), first.size());
        indices[i] = entry->second;
        if (fresh) first.push_back(i);
    }
    if (first.size() == count) return;
    for (const auto& v : mesh.skinVertices)
        for (int j = 0; j < 4; ++j)
            if (v.joints[j] >= count || v.joints1[j] >= count) return;

    auto asset = std::make_shared<SkeletalAsset>(*mesh.skeletal);
    asset->drawSlots = std::move(first);
    asset->sourceToDraw = std::move(indices);
    mesh.skeletal = std::move(asset);
}

// LOD generation welds by source skin bytes. Compact only the GPU attributes
// and the orientation samples consumed alongside them, never the LOD input.
inline MeshSkinVertex DrawVertex(MeshSkinVertex v, const SkeletalAsset& asset) {
    if (!asset.sourceToDraw.empty()) {
        for (int j = 0; j < 4; ++j) {
            v.joints[j] = asset.sourceToDraw[v.joints[j]];
            v.joints1[j] = asset.sourceToDraw[v.joints1[j]];
        }
    }
    return v;
}
}
