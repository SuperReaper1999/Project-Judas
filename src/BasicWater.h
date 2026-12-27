#pragma once

#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>
#include <string>
#include <cstdint>
#include <vector>

// Prescribed water: no mass ledger, particles, pressure solve or rigid coupling.
// Local +Y is the surface normal. Occupancy is [-x,x] x [-depth,0] x [-z,z].
// Visual waves deliberately do not change the swimming volume.
struct BasicWaterSettings {
    bool enabled = true;
    glm::vec3 halfExtents{12, 2, 12};
    glm::vec3 color{.035f, .30f, .38f};
    glm::vec3 flow{0}; // local prescribed current, used only by swimming queries
    float waveAmplitude = .10f, wavelength = 5, waveSpeed = 1;
    float opacity = .82f, density = 1000;
    // Empty for legacy boxes. Otherwise a convex CCW boundary in local XZ.
    std::vector<glm::vec2> footprint;
    // Optional transition to the downstream current at edge 3 of an inlet quad.
    float blendDistance=0;
    glm::vec3 mouthFlow{0};
    glm::vec3 EdgePlane(std::size_t i) const {
        const auto a=footprint[i], d=footprint[(i+1)%footprint.size()]-a;
        const auto n=glm::normalize(glm::vec2(-d.y,d.x));
        return {n,-glm::dot(n,a)};
    }
};
struct BasicWaterInstance {
    BasicWaterSettings settings;
    glm::vec3 position{0};
    glm::quat rotation{1,0,0,0};
    std::uint64_t entity=0;
    // Derived from the host and current chart origin. Zero keeps the ordinary
    // oriented box/polygon. No second serialized copy of the planetary radius.
    double oceanRadius=0;
    glm::dvec3 oceanCenter{0};
    glm::dmat3 SeaFrame(glm::dvec3 eye,glm::dvec3 &surface) const;
};
struct BasicWaterSample {
    float immersion = 0, density = 0;
    glm::vec3 velocity{0};
};
bool ValidateBasicWater(const BasicWaterSettings&, std::string& error);
std::string EncodeBasicWater(const BasicWaterSettings&);
bool DecodeBasicWater(const std::string&, BasicWaterSettings&, std::string& error);
BasicWaterSample SampleBasicWater(const std::vector<BasicWaterInstance>&,
                                 glm::vec3 center, glm::vec3 up,
                                 float halfHeight, float radius);
// CPU reference for near-plane distance intervals in prescribed water volumes.
std::vector<glm::vec2> BasicWaterOpticalPaths(const std::vector<BasicWaterInstance>&,
    const glm::mat4& view, const glm::mat4& projection, unsigned columns, unsigned rows);
