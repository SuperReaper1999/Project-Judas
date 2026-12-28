#pragma once
#include "EditorDraftHistory.h"
#include "DebugDraw.h"
#include "WorldSketch.h"
#include "RoadSpline.h"
#include "LakeBrush.h"
#include "EditorCamera.h"
#include "EditorPicking.h"
#include "GizmoMath.h"
#include "PlanetTiles.h"
#include "TerrainPlanetPreview.h"
#include "ResourceManager.h"
#include <map>
#include <memory>
#include <optional>
struct EditorContext;
struct EditorPlaySession;
struct EditorAssetPreview;
class TerrainV2Editor;
struct TilemapEditor;

// Scene-view tools own camera/gesture/target state, independently of the shell.
struct EditorSceneViewport {
    EditorSceneViewport();
    ~EditorSceneViewport();
    void ViewportRay(EditorContext &, int, int, glm::vec3 &, glm::vec3 &) const;
    // A single unambiguous owner needs no prior hierarchy selection.
    const SceneObject *PlanetOwner(const EditorContext &) const;
    void FrameWorld(EditorContext &, const SceneObject &);
    bool VisitGround(EditorContext &, const SceneObject &, glm::dvec3 axis);
    void PickAtPixel(EditorContext &, int, int, const EditorPickPresentation* = nullptr);
    void UpdateGizmo(EditorContext &, bool);
    void DrawEditOverlay(EditorContext &, Renderer &, const Scene &);
    void CancelCameraNavigation(EditorContext &);
    void UpdateCameraNavigation(EditorContext &, const EditorCameraGestureInput &, int, int, float, bool);
    void FrameEditMode(EditorContext &, float, TerrainV2Editor *, TilemapEditor *);
    void Destroy(Renderer &);
    void RenderLive(EditorContext &, const EditorPlaySession &, float, bool primaryPresentation = false);
    void BeginObservation(glm::dvec3 authoredOrigin);
    void EndObservation(EditorContext &);
    EditorCamera camera;
    std::optional<EditorCamera> beforeOverview;
    std::string overviewScene;
    void DrawWorldControls(EditorContext &, TerrainV2Editor *);
    uint64_t worldGeneration = 0;
    bool worldOwnerMissing = false;
    std::optional<RoadSpline::Draft> beforeRoad;
    std::optional<LakeBrush::Draft> beforeWater;
    RoadSpline::Draft road;
    std::shared_ptr<const RoadSpline::SnapIndex> roadTargets;
    LakeBrush::Draft lake;
    EditorDraftHistory<RoadSpline::Draft> roadHistory;
    EditorDraftHistory<LakeBrush::Draft> lakeHistory;
    EditorScenePicker picker;
    RenderTargetHandle target;
    EditorCameraGestureState gesture;
    std::optional<glm::vec3> orbitPivot;
    bool orbitGlobe = false;
    void Navigate3D(EditorContext &, EditorCameraGesture previous, int dx, int dy, float dt,
                    bool fast, glm::vec3 movement, const EditorPickPresentation *live = nullptr);
    bool focused = true;
    int mouseDeltaX = 0, mouseDeltaY = 0;
    GizmoDrag drag;
    GizmoAxis hoverAxis = GizmoAxis::None;
    float gizmoHandleLength = 1;
    std::string pendingDropAsset;
    bool pendingDropDelivered = false;
    glm::vec2 pendingDropPosition{0};
    DebugLineList debugLines, gizmoLines;
    WorldSketch sketch;
    TerrainPlanetPreview planetPreview;
    std::vector<Scene> regionPreview;
    std::string regionPreviewKey;

  private:
    void SynchronizeObservationOrigin(EditorContext &, glm::dvec3);
    std::optional<glm::dvec3> observedOrigin;
};
