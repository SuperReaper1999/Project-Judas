#pragma once
#include "EditorPanels.h"
#include "FileBrowser.h"
#include "terrain/TerrainGeneration.h"

namespace TerrainNeighbour { struct Plan; }
class DebugLineList;

// One editor workflow owns recipe inputs, background cooking and the final
// undoable scene insertion. No document or asset database is touched by workers.
class TerrainV2Creation {
  public:
    void Show() { open = true; choosingSide = messageOwner = 0; error.clear(); }
    bool Active() const { return open || bool(work); }
    bool Busy() const { return bool(work); }
    void Poll(EditorDocument &, EditorPanelState &, EditorRequests &);
    void Panel(EditorDocument &, EditorPanelState &);
    bool NeighbourControls(const EditorDocument &, EditorPanelState &, const SceneObject &, bool, DebugLineList &);
    void Shutdown(JobSystem *);
    std::string TakeCreatedPath();

  private:
    struct Work {
        JobHandle job;
        std::string name, path, meshId, terrainId, previewId, error;
        float width = 0, depth = 0, halfHeight = 0;
        std::optional<SceneObject> replacedGround;
        std::optional<SceneObject> planetSource;
        std::shared_ptr<TerrainNeighbour::Plan> neighbour;
        std::string projectFile, sceneFile;
        uint64_t generation = 0;
        std::optional<TerrainV2::PlanetChart> chart;
    };
    std::shared_ptr<Work> work;
    EditorFileBrowser browser;
    bool open = false;
    bool replaceGround = false;
    char name[96] = "Landscape", heightmap[1024] = "";
    int preset = 0, resolution = 1, seed = 7;
    int landscapeType = 0, planetResolution = 2;
    SceneObjectId planetId = 0;
    SceneObjectId choosingSide = 0, messageOwner = 0;
    float spacing = 1, base = 0, height = 32;
    std::string error, createdPath;
    void Start(const EditorDocument &, const EditorPanelState &, glm::ivec2 direction = {});
};
