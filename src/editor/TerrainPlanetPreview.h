#pragma once
#include "PlanetTiles.h"
#include "terrain/TerrainAsset.h"
#include <filesystem>
class Scene;
class ResourceManager;

// Scene view owns its planetary geometry and native replacement coverage here.
// Cached source headers avoid source decoding or baking on ordinary frames.
class TerrainPlanetPreview {
  public:
    // Advance residency and morphs once per editor frame. All light
    // cascades and the camera must draw that same terrain revision.
    void Prepare(Renderer &, const Scene &, ResourceManager &, std::string &error);
    void DrawPrepared(Renderer &, const Scene &, ResourceManager &) const;
    void Draw(Renderer &renderer, const Scene &scene, ResourceManager &resources, std::string &error) {
        Prepare(renderer, scene, resources, error);
        DrawPrepared(renderer, scene, resources);
    }
    void DrawPaintedPatches(Renderer &, Scene &, ResourceManager &, std::string_view activeMesh,
                            std::string &error);
    void Clear();
    const PlanetTiles *Cached(uint64_t owner) const {
        auto it=planets.find(owner);
        return it==planets.end()?nullptr:it->second.tiles.get();
    }

  private:
    struct Planet {
        std::string descriptor;
        std::unique_ptr<PlanetTiles> tiles;
    };
    struct Header {
        std::string path, error;
        std::filesystem::file_time_type modified{};
        uintmax_t bytes = 0;
        TerrainV2::Source source;
        std::shared_ptr<TextureHandle> paint;
    };
    std::map<uint64_t, Planet> planets;
    std::map<std::string, Header> sources;
    const Header &ReadHeader(const std::string &, ResourceManager &);
};
