#pragma once
#include "EditorPanels.h"
#include "FileBrowser.h"
#include <functional>
#include <optional>
struct EditorContext;
class EditorPreferences;
class EditorMilestoneNotice;
struct EditorSceneViewport;
struct EditorPlaySession;
class TerrainV2Editor;
struct UtilityAIEditor;
struct SpriteSheetEditor;

// A call-scoped service view: cross-workflow dependencies are explicit and
// testable. No panel or workflow retains an application pointer.
struct EditorProjectServices {
    EditorSceneViewport &viewport;
    EditorPlaySession &session;
    EditorPreferences &preferences;
    EditorMilestoneNotice &updates;
    std::unique_ptr<TerrainV2Editor> &terrain;
    std::unique_ptr<UtilityAIEditor> &utilityAI;
    std::unique_ptr<SpriteSheetEditor> &spriteSheets;
    struct ModTools *mods;
    struct AnimationTimeline *animation;
    struct ScriptTools *scripts;
    bool &quit;
    std::function<bool(std::string &)> startPlay;
    std::function<void()> stopPlay;
    std::function<void()> resetPluginJobs;
};

// Project/document commands and their pending confirmation/file-dialog state.
// Cross-workflow actions are supplied as typed services; this owner never owns the Play world.
class EditorProjectWorkflow {
  public:
    void RefreshProjectLists(EditorContext &);
    void ResetToolSession(EditorContext &, EditorProjectServices &);
    bool OpenProject(EditorContext &, EditorProjectServices &, const std::string &, std::string &);
    bool CreateProject(EditorContext &, EditorProjectServices &, const std::string &, const std::string &,
                       std::string &, bool = true, int = 0);
    std::string ResolveScenePath(EditorContext &, const std::string &) const;
    bool OpenScene(EditorContext &, EditorProjectServices &, const std::string &, std::string &);
    bool RunProject(EditorContext &, std::string &);
    void HandleRequests(EditorContext &, EditorProjectServices &, EditorRequests &);
    // Only retain the intent. Re-read draft owners on each frame of the prompt.
    enum class Intent { None, Close, Play, Save, Export, Run, Replace };
    Intent draftIntent = Intent::None;
    bool discardOnQuit = false;
    bool ConfirmDrafts(EditorContext &, EditorProjectServices &, EditorRequests &, bool approvedQuit);
    // The exporter report may start with warnings. Keep its actual exit status.
    std::optional<bool> lastDesktopExport;
    EditorRequests pendingDocumentAction;
    bool documentActionPending = false, documentActionApproved = false, documentActionSaveAs = false;
    bool actionNeedsScene = false, actionNeedsProject = false;
    std::string confirmationTitle;
    EditorFileBrowser fileBrowser;
    std::string newProjectDirectory, newProjectName, fileBrowserParent;
    int newProjectTemplate = 0;
};
