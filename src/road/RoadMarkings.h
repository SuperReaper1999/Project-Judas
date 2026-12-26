#pragma once

#include "MeshData.h"
#include "RoadProfile.h"
#include <algorithm>
#include <cmath>
#include <glm/gtc/color_space.hpp>

namespace RoadSpline::Markings {
// Built-in two-lane runtime decks only. Filter across the paint, never down
// the length of the road. A distant horizontal line can be much thinner
// than a pixel, even when its triangles do not overlap the asphalt.
enum class Strip { Lanes, Edges, FarEdge, Plain };
constexpr int Resolution = 4096;

// Four cross sections in one 1D mip chain. Leave asphalt on both sides of
// each section so a filter footprint can extend beyond the edge of the deck.
inline float U(Strip strip, float lateral, float width) {
    return (float(strip) + .5f + .75f * (lateral / width)) * .25f;
}

inline TextureData ProfileImage(float width, glm::vec3 asphalt, glm::vec3 paint, bool linear) {
    TextureData image;
    image.width = Resolution;
    image.height = 1;
    // A legacy tint is already display-encoded. Average the light, not
    // the encoded bytes, or a distant pale stripe on dark asphalt vanishes.
    if (!linear) {
        asphalt = glm::convertSRGBToLinear(asphalt);
        paint = glm::convertSRGBToLinear(paint);
    }
    const float edge = width * .5f - Margin;
    for (int n = Resolution; n; n /= 2) {
        // Integrate each footprint from the authored intervals, including
        // partial texels and the coarse levels spanning several markings.
        std::vector<float> coverage(n);
        auto stripe = [&](Strip strip, float center) {
            const float lo = U(strip, center - HalfPaint, width) * n;
            const float hi = U(strip, center + HalfPaint, width) * n;
            for (int i = int(lo); i < hi; ++i)
                coverage[i] += std::min(float(i + 1), hi) - std::max(float(i), lo);
        };
        stripe(Strip::Lanes, 0);
        stripe(Strip::FarEdge, -edge);
        for (float x : {-edge, edge}) {
            stripe(Strip::Lanes, x);
            stripe(Strip::Edges, x);
        }
        TextureMip level{n, 1, {}};
        level.bytes.reserve(n * 4);
        for (float amount : coverage) {
            auto color = glm::convertLinearToSRGB(glm::mix(asphalt, paint, amount));
            for (int c = 0; c < 3; ++c)
                level.bytes.push_back(uint8_t(std::lround(color[c] * 255.f)));
            level.bytes.push_back(255);
        }
        image.levels.push_back(std::move(level));
    }
    return image;
}

// Use the existing deck triangles, including the clipped end of the centre
// stripe. Only the upload copy gets new UVs. No displacement, overlay or
// inherited scene binding. Authored road assets keep their own materials.
inline MeshData DisplayMesh(const MeshData& source, float width, size_t junctionVertices, bool crossroads) {
    MeshData mesh = source;
    // The flat junction uses unshared triangles in local deck coordinates.
    // Only a T has a closed edge opposite the stem. The fourth arm of an
    // X uses the same lateral profile as the right arm, with a clear centre.
    const float h = width * .5f;
    for (size_t i = 0; i < junctionVertices; i += 3) {
        auto* tri = mesh.vertices.data() + i;
        const glm::vec2 middle = (tri[0].uv + tri[1].uv + tri[2].uv) * (4.f / 3.f);
        const float side = crossroads ? std::abs(middle.x) : middle.x;
        const float along = std::max(std::abs(middle.y), side);
        const bool sideArm = side > h;
        const Strip strip = along < h ? (crossroads ? Strip::Plain : Strip::FarEdge) :
                            along < h + MouthGap ? Strip::Edges : Strip::Lanes;
        for (int j = 0; j < 3; ++j) {
            const float cross = (sideArm ? tri[j].uv.y : tri[j].uv.x) * 4.f;
            tri[j].uv = {U(strip, cross, width), .5f};
        }
    }
    // Spline bands use lateral metres / 4 across every station, including
    // bends and banked sections. No longitudinal derivative is needed.
    for (size_t i = junctionVertices; i < mesh.vertices.size(); ++i) {
        auto& v = mesh.vertices[i];
        v.uv = {U(Strip::Lanes, v.uv.x * 4.f, width), .5f};
    }
    mesh.primitives = {{0, unsigned(mesh.indices.size()), 0, "road"}};
    mesh.materials.resize(1);
    mesh.materials.front().baseColor = glm::vec4(1);
    return mesh;
}
} // namespace RoadSpline::Markings
