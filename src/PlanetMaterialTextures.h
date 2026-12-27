#pragma once
#include "PlanetMaterial.h"
#include "ResourceManager.h"

inline std::array<TextureHandle,4> PlanetLayers(ResourceManager *resources,const PlanetSettings &planet) {
    std::array<TextureHandle,4> layers{};
    if (resources) for (unsigned i=0;i<4;++i) {
        const auto &id=planet.paintTextures[i];
        if (id.empty()) continue;
        resources->RequestTexture(id);
        layers[i]=resources->TryGetTexture(id);
    }
    return layers;
}
