#pragma once
#include "PlanetTerrain.h"
#include <algorithm>

inline bool HasPlanetTextures(const PlanetSettings &p) {
    return std::any_of(p.paintTextures.begin(),p.paintTextures.end(),[](const auto &id){return !id.empty();});
}

// Texture space is shared by all patches, even across rotated cube faces.
// Reduce the double origin before narrowing. The unused homogeneous row
// carries scaled planet-relative origin and -1/radius for radial slope.
inline glm::mat4 PlanetMaterialFrame(const PlanetSettings &p, glm::dvec3 origin) {
    const auto inverse = glm::conjugate(glm::normalize(p.rotation));
    const auto offset = inverse*(origin-p.center);
    glm::mat4 frame(glm::mat4_cast(inverse));
    for (int i=0;i<3;++i) {
        frame[3][i] = float(std::remainder(offset[i],4.));
        frame[i][3] = float(offset[i]/p.radius);
    }
    frame[3][3] = float(-1./p.radius);
    return frame;
}
