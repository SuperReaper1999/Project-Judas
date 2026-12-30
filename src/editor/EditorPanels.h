#pragma once
#include "EditorToolSession.h"
#include "AndroidExport.h"
#include "ToolJob.h"

#include <string>
#include <cstdint>
#include <set>
#include <vector>
#include <memory>
#include <functional>

#include <glm/glm.hpp>

#include "AssetDatabase.h"
#include "EditorDocument.h"
#include "EditorWorkspaceLayout.h"
#include "GizmoMath.h"
#include "JobSystem.h"
#include "PhysicsWorld.h"
#include "ModelCollision.h"
#include "ResourceManager.h"
#include "RuntimeUI.h"
#include "WorldDebugView.h"

// Dear ImGui authoring panels edit the document through BeginEdit/CommitEdit.
// Play-mode render previews use the narrow RuntimeWorld setters in RenderPreview
// and never modify the authored scene. Panels expose generic engine components
// and project/assets; gameplay policy remains in project scripts.

struct AssetCookPanelTask;
struct EditorAssetBrowserState;
struct EditorConsoleState;
struct EditorUIAssetState;
class ProjectSettingsHistory;
enum class EditorMode { Edit, Play };

// The Asset Browser's drag payload type: the dragged asset's id bytes.
constexpr const char *kAssetDragPayload = "JUDAS_ASSET_ID";

// What the panels ask the application to do this frame.
struct EditorRequests {
    bool newScene = false;
    bool open = false;
    bool save = false;
    bool saveAs = false;
    bool play = false;
    bool stop = false;
    bool undo = false;
    bool redo = false;
    bool focusSelection = false;
    bool resetWorkspace = false;
    bool quit = false;
    // Milestone 30: project and asset operations.
    bool newProject = false;
    bool openProject = false;
    bool saveProject = false;
    bool browseImport = false, browseExport = false;
    bool exportProject = false;
    bool exportAndroid = false;
    AndroidExport android;
    bool browsePatchBase = false, browsePatchParent = false;
    // Snapshot the chosen paths through the ordinary unsaved-document prompt.
    bool preparePatch = false;
    std::string patchBase, patchOutput;
    bool exportBrowser = false, browseBrowserExport = false;
    bool runProject = false;
    bool rescanAssets = false;
    bool openJudasJS = false;
    bool openQuickStart = false;
    bool openWorkflowGuide = false;
    bool checkMilestones = false;
    std::string openExternalPath;
    std::string openSceneRelative; // open this project-relative scene
    std::string importSource;      // Asset Browser: import this file
    std::string importDestination; //   into <assets>/<this> ("" keeps the name)
    std::string trackAssetPath;    // adopt an untracked file in place
    std::string moveAssetId;       // rename/move this asset ...
    std::string moveAssetTo;       //   ... to this assets-relative path
    std::string removeAssetId;
    SceneObjectId duplicateId = kInvalidSceneObjectId;
    // Object creation: roots use the scene-view position; children start at local origin.
    std::string createKind;
    glm::vec3 createPosition{0.0f};
    SceneObjectId createParent = kInvalidSceneObjectId;
    // Asset Browser drag released over the viewport: create a mesh object.
    std::string dropMeshAssetId;
};

class Project;
class RuntimeWorld;

// Milestone 30: what the profiler panel shows. Every number is measured
// by the code that does the work and labelled with what it counts.
struct ProfilerData {
    float frameMilliseconds = 0.0f; // wall time between frames (rolling average)
    float framesPerSecond = 0.0f;
    int fixedStepsThisFrame = 0;
    float fixedStepMilliseconds = 0.0f; // wall time of the last StepPlayedWorld
    float physicsMilliseconds = 0.0f;   // PhysicsWorld::Step inside it (0 when not measured)
    std::size_t physicsBodies = 0;      // live PhysicsWorld bodies
    std::size_t dynamicBodies = 0;
    std::size_t contacts = 0; // last step's resolved contact points
    std::size_t entitiesFull = 0, entitiesCoarse = 0, entitiesDormant = 0, entitiesDestroyed = 0;
    unsigned int drawCalls = 0, triangles = 0, shadowPasses = 0, dynamicLights = 0, debugLines = 0;
    unsigned int meshesVisible = 0, meshesCulled = 0, emittersVisible = 0, emittersCulled = 0,
                 particlesSubmitted = 0;
    float fluidMilliseconds = 0.0f;   // fluid solve inside the last step (0 when not measured)
    float surfaceMilliseconds = 0.0f; // fluid surface rebuild (presentation)
    float sceneMilliseconds = 0.0f;   // RenderWorldFrame submission
    PhysicsWorld::StepStats physics;  // Milestone 32: broadphase/solver of the last step
    ResourceStats resources;
    JobStats jobs; // Milestone 31
    bool playing = false;
};

struct ModelCookTask;
struct RuntimeRenderHistory;
struct PlayFieldSelection;
struct RetargetPanelState;
struct BrowserExportWorkflow;
struct EditorPanelState {
    EditorToolSession session;
    struct AxisDraft {
        std::vector<SceneObjectId> targets;
        uint64_t generation = 0;
        EditorDocument::LocalField field{};
        unsigned axis = 0;
        float value = 0;
        bool delta = false, mixed = false;
        char input[48]{};
        std::string error;
    } axisDraft;
    // Never carry a staged group transform or a raw field over to a new selection.
    struct SelectionEdit {
        std::vector<SceneObjectId> targets;
        uint64_t generation = 0;
        glm::vec3 translation{0}, angles{0}, scale{1};
        bool world = true, individual = true;
        std::string property;
        char value[2048]{};
        std::string error;
    } selectionEdit;
    char componentFilter[96]{};

    std::uintptr_t brandImage = 0; // Frame-scoped borrowed token; EditorShell owns the texture.
    std::shared_ptr<BrowserExportWorkflow> browserExport;
    bool showBrowserExport = false;
    bool experimentalBrowserSupport = false; // explicit per-launch opt-in, not a project setting
    EditorWorkspaceLayout workspace;
    bool showHierarchy = true, showInspector = true, showConsole = false;
    bool showSceneView = true, showGameView = true;
    bool showJudasTools = false;
    bool showWorldRegions = false;
    bool sceneViewHovered = false;
    std::shared_ptr<EditorAssetBrowserState> assetBrowser;
    std::shared_ptr<EditorConsoleState> console;
    std::shared_ptr<EditorUIAssetState> uiAuthoring;
    struct DiffuseStatus {
        uint64_t generation=0, context=0;
        double nextCheck=0;
        std::string signature, error, actionError;
    } diffuseStatus;
    bool showSceneSettings = false;
    bool view2D = false;
    bool showEditorPreferences = false;
    bool showRetarget = false;
    bool showAnimationTimeline = false;
    bool showUtilityAI = false;
    std::string utilityAIEdit;
    SceneObjectId utilityAIEntity = 0, utilityAISelected = 0;
    bool utilityAILiveRequested = false, utilityAIAuthorRequested = false;
    std::string newAIBehaviourName = "Guard", aiWorkflowMessage;
    std::function<void(const SceneObject &)> landscapeControls;
    std::function<void()> worldControls;
    bool showTerrain = false;
    std::string terrainEditAsset;
    bool terrainCreateRequested = false;
    bool showMods = false;
    std::shared_ptr<RetargetPanelState> retarget;
    bool showNavigationHelp = false;
    bool showRuntimeInspector = false;
    SceneObjectId runtimeInspectEntity = 0;
    std::string assetSearch;
    int assetTypeFilter = -1;
    bool assetMissingOnly = false;
    bool selectAssetDetails = false;
    bool revealModelStructure = false;
    bool reviewAssetImport = false;
    bool selectModelImportTools = false;
    std::string modelImportReviewOutput, modelImportReviewError;
    std::shared_ptr<AssetCookPanelTask> assetCookTask;
    JobSystem *importJobs = nullptr;
    std::shared_ptr<ModelCookTask> importTask, importAccepted;
    bool importPublished = false;
    std::weak_ptr<ModelCookTask> importScaleConfirmed, importScalePrompted;
    unsigned modelPreviewClip = 0;
    float modelPreviewTime = 0, modelPreviewYaw = .45f;
    bool modelPreviewPlaying = false, modelPreviewSkeleton = true;
    std::vector<std::string> skeletonPicked;
    std::optional<RagdollDefinition> skeletonFitPreview;
    SceneObjectId skeletonFitOwner = 0;
    uint64_t skeletonFitGeneration = 0;
    ModelCollisionCleanup collisionCleanup;
    CollisionDiagnostic collisionDiagnostic;
    std::string collisionDiagnosticAsset;
    bool modelDiagnosticVisible = false;
    std::uintptr_t modelPreviewToken = 0;
    std::vector<std::string> modelPreviewHidden;
    std::string modelMapSource, modelMapTarget;
    CollisionDiagnostic modelCollisionDiagnostic;
    ModelCollisionCleanup modelCollisionCleanup;
    std::string modelSource, modelOutput = "Assets/models/model.judasmodel", modelRecipe, modelMotionSource,
                             modelMotionTake, modelMotionName = "Motion";
    EditorMode mode = EditorMode::Edit;
    // Milestone 29: the live world while playing (null in edit mode) so the
    // inspector can show persistent identity, lifecycle and fidelity and
    // offer the debug override; and the world-state path for the World menu.
    bool worldPreview = false;
    unsigned worldPreviewRevision = 0;
    RuntimeWorld *runtime = nullptr;
    std::shared_ptr<RuntimeRenderHistory> renderPreviewHistory; // discarded on Play/Stop or world replacement
    std::shared_ptr<PlayFieldSelection> playFieldSelection;
    bool focusLiveInspector = false; // One request, kept through asynchronous Play startup.
    bool playPaused = false;
    bool showGameFps = false; // Session preference for Play and Run project, never saved in a game.
    bool showWorldBuilding = false;
    DebugLineList recipePreview;
    DebugLineList navigationPreview;
    DebugLineList deformablePreview;
    bool deformableLivePreview=false;
    DebugLineList collisionPreview;
    std::string deformableDestination = "deformable.judasdeform", deformableSource,
                deformableGroup = "selection", fractureInterface, deformableSourcePart;
    int deformableNormalAxis=1;
    glm::vec3 deformableSelectionMin{-1, -1, -1}, deformableSelectionMax{1, 1, 1};
    int deformableColumns = 12, deformableRows = 16, deformableSubdivision = 2;
    glm::vec3 deformableSize{2, 3, 1};
    bool textPreview = false, textReload = false;
    bool showUIDocument = false;
    bool uiCanvasPreview = false;
    UIDocument uiPreviewDocument;
    uint64_t uiPreviewRevision = 0;
    std::uintptr_t uiPreviewToken = 0;
    glm::ivec2 uiPreviewResolution{1280, 720};
    std::map<std::string, UILayout> uiPreviewLayout;
    std::string uiCanvasSelected;
    glm::vec2 uiCanvasPick{-1};
    UIElement textElement;
    std::string previewLocale;
    glm::vec2 textPreviewPosition{0}, textPreviewSize{0};
    std::string hierarchySearch;
    SceneObjectId hierarchyObservedSelection = kInvalidSceneObjectId;
    SceneObjectId revealHierarchyObject = kInvalidSceneObjectId;
    std::set<SceneObjectId> collapsedHierarchyParents, collapsedSearchParents;
    SceneObjectId hierarchyKeyboardTarget = kInvalidSceneObjectId;
    std::string status;
    std::string revealComponent;
    // Navigation only. Values, transactions and undo remain with each editor.
    std::string inspectorTask, inspectorScene;
    SceneObjectId inspectorOwner = kInvalidSceneObjectId;
    bool revealScriptFields = false;
    AssetId editScriptAsset;
    SceneObjectId newScriptOwner = kInvalidSceneObjectId;
    std::string newScriptName = "NewScript.js", scriptWorkflowMessage;
    std::string pathInput; // Open / Save As text field
    glm::vec3 cameraFocus{0.0f}; // where "create" places new objects
    std::string runtimeInfo;     // one-line runtime summary while playing

    // Milestone 30: project, assets, gizmo, debug view, profiler.
    std::shared_ptr<ProjectSettingsHistory> projectHistory;
    Project *project = nullptr;           // the open project (may be !IsLoaded())
    AssetDatabase *assets = nullptr;      // its asset database
    ResourceManager *resources = nullptr; // Milestone 31: live resource states for the browser
    std::vector<std::string> sceneFiles;  // project-relative .judas files
    GizmoMode gizmoMode = GizmoMode::Translate;
    GizmoSpace gizmoSpace = GizmoSpace::World;
    bool gizmoSnap = false;
    bool gizmoIndividualOrigins = false;
    DebugViewOptions debug;
    bool showTilemapEditor = false;
    bool showRoadSpline = false;
    bool showLakeBrush = false;
    std::string tilemapPalette;
    bool showSpriteSheetEditor = false;
    std::string spriteSheetEdit;
    bool showScriptTools = false;
    bool showProfiler = false;
    bool profilerInspect = false;
    bool showProjectSettings = false;
    bool showBuildExport = false;
    int projectSettingsPage = 0;
    std::string focusCommandWindow;
    bool commandPaletteRequested = false;
    bool showAssetBrowser = false;
    ProfilerData profiler;
    std::string exportDestination;
    AndroidExport android;
    std::string androidProject, androidJobOutput;
    std::shared_ptr<ToolJob> androidJob;
    bool patchMode = false;
    std::string patchBase, patchOutput;
    std::string runProjectInfo; // last Run Project outcome
    // Asset Browser text fields.
    std::string importSourceInput;
    std::string importDestinationInput;
    std::string moveAssetInput;
    AssetId browserSelection;
    SceneObjectId lastPrefabSpawn = 0;
    // Hierarchy inline rename.
    SceneObjectId renamingId = kInvalidSceneObjectId;
    std::string renameBuffer;
};

void DrawEditorNavigationHelp(EditorPanelState &state, EditorRequests &requests);
void DrawEditorMainMenu(EditorDocument &doc, EditorPanelState &state, EditorRequests &requests,
                        const std::function<void()> &windowMenu = {});
void DrawEditorWorkspaceChrome(EditorDocument &doc, EditorPanelState &state, EditorRequests &requests,
                               const std::function<void()> &workspaceSelector = {});
void ResetEditorHierarchyView(EditorPanelState&);
void DrawHierarchyPanel(EditorDocument &doc, EditorPanelState &state, EditorRequests &requests);
void DrawInspectorPanel(EditorDocument &doc, EditorPanelState &state, EditorRequests *requests = nullptr);
void DrawSceneSettingsPanel(EditorDocument &doc, EditorPanelState &state);
void DrawAssetBrowserPanel(EditorDocument &doc, EditorPanelState &state, EditorRequests &requests);
void DrawProjectSettingsPanel(EditorDocument &doc, EditorPanelState &state, EditorRequests &requests);
void DrawEditorBuildExportPanel(EditorPanelState &state, EditorRequests &requests);
void DrawProfilerPanel(EditorPanelState &state);
void DrawConsolePanel(EditorPanelState &state);
void DrawStatusBar(EditorDocument &doc, EditorPanelState &state);

// Creates an object of `kind` ("empty", "box", "sphere", "dynamic-box",
// "dynamic-sphere", "point-light", "spot-light", "mesh", "gravity-region")
// at `position`, recording one undo step.
// Returns its id (0 for a missing parent). Children start at their parent's local
// origin. `meshAssetId` is used by "mesh"; creation selects the new object.
SceneObjectId CreateObjectOfKind(EditorDocument &doc, const std::string &kind, const glm::vec3 &position,
                                 const std::string &meshAssetId,
                                 const SceneAnimationComponent *animation = nullptr,
                                 SceneObjectId parent = kInvalidSceneObjectId,
                                 const glm::vec2 *spriteSize = nullptr);

// Duplicates an object under a new id (name suffixed " copy"), inserted
// right after the original, recording one undo step. Returns the new id.
SceneObjectId DuplicateObject(EditorDocument &doc, SceneObjectId id);

void DrawStreamingPanel(EditorDocument &, EditorPanelState &, EditorRequests &);

struct CollisionCookSettings;
bool BakeEditorCollision(EditorDocument &, SceneObjectId, EditorPanelState &, const AssetId &,
                         const CollisionCookSettings &, const std::string &);

void DrawWorldBuildingPanel(EditorDocument &, EditorPanelState &);
