#pragma once
#include "EditorPanels.h"
#include "LandscapeFootprint.h"
#include "TerrainV2Creation.h"
#include "TerrainV2PreviewRenderer.h"
#include "WorldDebugView.h"
#include "authoring/TerrainEditorPreview.h"
#include "terrain/TerrainBrush.h"
#include "terrain/TerrainSource.h"
#include <map>

struct EditorContext;

// Owns terrain source, gestures, worker products and viewport presentation.
class TerrainV2Editor {
    friend class EditorAutomation; // Read back actual heights during desktop gesture checks.
  public:
    bool Panel(EditorDocument &, EditorPanelState &, EditorRequests &);
    void Inspector(EditorContext &, const SceneObject &);
    bool Matches(const EditorDocument &) const;
    bool Review(EditorDocument &) const;
    bool Paired() const { return paired.has_value(); }
    // Called on the frame's flattened presentation copy only.
    void HidePair(Scene &);
    void PollCook(EditorDocument &, EditorPanelState &, EditorRequests &);
    const DebugLineList &NeighbourPreview() const { return neighbourPreview; }
    void Prepare(Renderer &, const EditorPanelState &);
    bool Stroke(const Scene &, SceneObjectId, glm::vec3, glm::vec3, bool, bool, bool, bool,
                std::string &);
    void Draw(Renderer &, const Scene &, ResourceManager &);
    bool Guard(EditorPanelState &);
    // A preview job or a stale cooked product alone is not an unsaved edit.
    bool Unsaved() const { return Active() && (dirty || PaletteDirty() || gesture); }
    bool Pending() const {
        return Active() && (dirty || PaletteDirty() || productsDirty || Busy() || gesture);
    }
    void Shutdown(Renderer &, JobSystem *);
    bool Active() const { return activeProject || creation.Active(); }
    void BeginCreation() {
        creation.Show();
    }
    void DispatchHistory(EditorPanelState &);
    void Undo(EditorPanelState &);
    void Redo(EditorPanelState &);
    bool Loaded() const { return loaded; }
    bool Flattening() const { return gesture && strokeMode == 2; }
    bool Editing() const { return editing; }
    void Deactivate() { if (!gesture) editing = false; }
    EditorHistoryTarget History() const {
        const bool ready = loaded && !Busy() && !gesture && !PaletteDirty();
        return {EditorHistoryTarget::Terrain, "terrain", path, revision, ready && !undo.empty(), ready && !redo.empty()};
    }
    bool Publishing() const { return bool(cook) || creation.Busy(); }
    bool Busy() const { return bool(task) || bool(cook) || creation.Busy(); }
    const std::shared_ptr<const MeshData> &Preview() const { return preview; }
    const std::string &MeshId() const { return meshId; }
    const std::vector<std::string> &Sources() const { return sources; }
    const DebugLineList &Footprint() const { return footprint; }

  private:
    struct Pair {
        struct Tile {
            SceneObjectId id = 0;
            glm::vec3 position{};
            std::string terrain, mesh, fingerprint;
            LandscapeScope::Patch patch;
        };
        std::vector<Tile> tiles;
        glm::vec3 centre{};
        bool automatic = false;
        std::string scene;
    };
    std::optional<Pair> paired;
    bool drawingPair = false;
    bool OpenPair(EditorContext &, const SceneObject &, const SceneObject *);
    void StartPairPreview(TerrainV2::Source, EditorPanelState &);
    bool PublishPair(EditorContext &);
    void ClosePair(EditorPanelState &);
    bool PairChanged() const;
    bool PairValid(const Scene &) const;
    void ScopeControls(EditorContext &, const SceneObject &, const SceneObject *);
    struct Task {
        JobHandle job;
        uint64_t revision = 0;
        std::shared_ptr<const TerrainV2::EditorPreview> preview;
        std::string error;
    };
    struct Cook {
        JobHandle job;
        std::string error;
    };
    std::string projectKey, path, meshId, error, disk;
    std::vector<std::string> sources;
    TerrainV2Creation creation;
    TerrainV2::Source source, before;
    std::array<std::string, 4> paletteTextures, paletteSurfaces;
    std::array<glm::vec3, 4> paletteColours;
    TerrainV2::MaterialDetail paletteDetail;
    std::vector<TerrainV2::Source> undo, redo;
    TerrainV2::SurfaceBrush brush;
    TerrainV2PreviewRenderer previewRenderer;
    std::optional<TerrainV2::Edit> brushHint;
    std::shared_ptr<Task> task;
    std::shared_ptr<Cook> cook;
    std::shared_ptr<const MeshData> preview;
    std::shared_ptr<const TerrainV2::EditorPreview> previewData;
    TextureHandle weights;
    DebugLineList footprint, neighbourPreview;
    glm::vec3 lastDab{0};
    bool activeProject = false, loaded = false, editing = false, dirty = false, gesture = false,
         appearanceDirty = true;
    int mode = 0, strokeMode = 0;
    int inspectorFrame = -1;
    bool wasDirty = false, neededUpdate = false;
    uint64_t revision = 0;
    bool productsDirty = false, resetPending = false;
    bool DrawWindow(EditorDocument &, EditorPanelState &);
    bool ProcessSource(EditorDocument &, EditorPanelState &);
    void BrushControls(EditorPanelState &, bool inInspector = false, bool materials = false, EditorContext *context = nullptr);
    bool Open(EditorPanelState &);
    void ClearPreview() {
        preview.reset();
        previewData.reset();
    }
    void DiscoverSources(const EditorPanelState &);
    void TrimHistory();
    bool PaletteDirty() const;
    void ReadPalette();
    void ApplyPalette();
    void PalettePanel(const EditorPanelState &, bool expanded = false);
    void Queue(const std::vector<TerrainV2::ChunkKey> &, EditorPanelState &);
    bool Dab(glm::vec3, EditorPanelState &);
    EditorPanelState *frameState = nullptr;
};
