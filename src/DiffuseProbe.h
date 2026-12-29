#pragma once
#include <array>
#include <cmath>
#include <glm/glm.hpp>

// Scene-local ambient cube. Each RGB triplet is incident one-bounce
// irradiance divided by pi, in +X,+Y,+Z,-X,-Y,-Z order.
struct DiffuseProbe {
    glm::vec3 centre{0}, halfSize{1};
    float fade = 0;
    std::array<glm::vec3,6> faces{};

    bool Valid() const {
        for (int i=0; i<3; ++i) {
            if (!(std::abs(centre[i])<=1e6f && halfSize[i]>=.01f && halfSize[i]<=10000.f)) return false;
            for (const auto& rgb : faces)
                if (!(rgb[i]>=0 && rgb[i]<=10000.f)) return false;
        }
        return fade>=0 && fade<=10000.f;
    }
    bool operator==(const DiffuseProbe& b) const {
        return centre==b.centre && halfSize==b.halfSize && fade==b.fade && faces==b.faces;
    }
};
