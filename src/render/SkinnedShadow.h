#pragma once
#include "../MeshData.h"
#include "../../third_party/meshoptimizer/src/meshoptimizer.h"
#include <algorithm>
#include <array>
#include <cmath>

namespace JudasRender {
// Only append indices. Each retained vertex still uses the exact original
// skin, including secondary influences. Keep seams and part boundaries fixed.
enum class SkinPass { Shadow, Camera };
inline MeshLod AppendSkinnedLod(const MeshData& data, std::vector<unsigned>& indices, SkinPass pass) {
    const bool camera=pass==SkinPass::Camera;
    const size_t base=data.indices.size();
    MeshLod result;
    if (data.skinVertices.empty() || data.skinVertices.size()!=data.vertices.size() ||
        data.primitives.empty() || indices.size()<base || base<3000 || base>3000000 ||
        data.vertices.size()>1000000 || data.lods.size()>1 || !data.lodIndices.empty()) return {};
    // Material slots need not follow index order. Validate coverage without
    // reordering the slots used by material overrides and hidden parts.
    std::vector<std::pair<unsigned,unsigned>> ranges;
    for (const auto& part:data.primitives) ranges.emplace_back(part.first,part.count);
    std::sort(ranges.begin(),ranges.end());
    size_t end=0;
    for (const auto& part:ranges) {
        if (part.first!=end || part.second%3 || part.second>base-end) return {};
        end+=part.second;
    }
    if (end!=base || *std::max_element(indices.begin(),indices.begin()+base)>=data.vertices.size()) return {};
    // Importers can split every triangle corner. Only weld vertices whose
    // complete deformation inputs agree. Masked draws need original UVs.
    const meshopt_Stream streams[]={
        {data.vertices.data(),camera?sizeof(MeshVertex):sizeof(glm::vec3),sizeof(MeshVertex)},
        {data.skinVertices.data(),sizeof(MeshSkinVertex),sizeof(MeshSkinVertex)}
    };
    std::vector<unsigned> welded(base);
    meshopt_generateShadowIndexBufferMulti(welded.data(),indices.data(),base,
                                           data.vertices.size(),streams,2);
    const auto* positions=&data.vertices.front().position.x;
    const float extent=meshopt_simplifyScale(positions,data.vertices.size(),sizeof(MeshVertex));
    if (!(extent>0) || !std::isfinite(extent)) return {};
    // Encode joint membership as weighted bits so adjacent joint IDs are
    // distinguishable without a dense per-vertex array the size of the rig.
    using Features=std::array<float,27>;
    std::vector<Features> features(data.vertices.size());
    for (size_t i=0;i<features.size();++i) {
        const auto& skin=data.skinVertices[i];
        if(camera){
            const auto& v=data.vertices[i];
            for(int k=0;k<3;++k)features[i][16+k]=v.normal[k];
            for(int k=0;k<4;++k)features[i][19+k]=v.tangent[k];
            for(int k=0;k<2;++k){
                features[i][23+k]=v.uv[k];
                features[i][25+k]=v.uv1[k];
            }
        }
        for (int bit=0;bit<16;++bit) for (int k=0;k<4;++k) {
            if (skin.joints[k] & (1u<<bit)) features[i][bit]+=skin.weights[k];
            if (skin.joints1[k] & (1u<<bit)) features[i][bit]+=skin.weights1[k];
        }
    }
    Features weights;
    weights.fill(.05f*extent);
    // Preserve shading and texture gradients in addition to locked borders.
    std::fill(weights.begin()+16,weights.begin()+23,.01f*extent);
    std::fill(weights.begin()+23,weights.end(),.1f*extent);
    result.first=unsigned(indices.size());
    result.primitives=data.primitives;
    std::vector<unsigned> work;
    for (auto& part:result.primitives) {
        if (part.count<900) continue;
        work.resize(part.count);
        float error=0;
        auto count=meshopt_simplifyWithAttributes(work.data(),welded.data()+part.first,part.count,
            positions,data.vertices.size(),sizeof(MeshVertex),features.front().data(),sizeof(Features),
            weights.data(),camera?weights.size():16,nullptr,part.count/4,.004f*extent,
            meshopt_SimplifySparse|meshopt_SimplifyLockBorder|meshopt_SimplifyErrorAbsolute,&error);
        if (camera && (!count || count>part.count*3/4)) continue;
        if (!count || count>part.count*3/4) {
            if (std::equal(welded.begin()+part.first,welded.begin()+part.first+part.count,indices.begin()+part.first))continue;
            count=part.count;
            error=0;
            std::copy_n(welded.data()+part.first,count,work.data());
        }
        meshopt_optimizeVertexCache(work.data(),work.data(),count,data.vertices.size());
        part.first=unsigned(indices.size());
        part.count=unsigned(count);
        indices.insert(indices.end(),work.begin(),work.begin()+count);
        result.error=std::max(error,result.error);
    }
    // Even flat bind poses can bend. Reserve full detail for close characters.
    if(camera)result.error=std::max(result.error,.002f*extent);
    result.count=unsigned(indices.size())-result.first;
    return result.count?result:MeshLod{};
}
}
