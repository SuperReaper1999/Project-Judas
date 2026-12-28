#pragma once
#include "DebugDraw.h"
#include "scripting/compiled/ModuleHost.h"
#include <memory>
#include <string>
struct EditorContext;
class EditorDocument;
struct EditorSceneViewport;
struct ScriptTools;
struct RenderTargetHandle;
class RuntimeWorld;
class Scene;
class InteractivePlay;

// Entity IDs can recur after a transition. Only the original scene can
// address the authored hierarchy and Inspector by ID.
bool IsEditorPlaySource(const EditorDocument&, const RuntimeWorld&);

// Exactly one authoritative played world. Panel visibility never owns its lifetime.
struct EditorPlaySession {
    EditorPlaySession();
    ~EditorPlaySession();
    bool StartPlay(EditorContext &, EditorSceneViewport &, std::unique_ptr<ScriptTools> &, std::string &);
    bool PollStart(EditorContext &, EditorSceneViewport &, std::unique_ptr<ScriptTools> &, std::string &);
    bool Preparing() const { return bool(pendingScene); }
    void StopPlay(EditorContext &, EditorSceneViewport &);
    bool Frame(EditorContext &, std::unique_ptr<ScriptTools> &, float deltaSeconds, bool render = true,
               bool allowCapture = true, const RenderTargetHandle *destination = nullptr, bool auxiliary = false);
    // Reverse destruction order matters even on early application shutdown.
    JudasCompiled::ModuleHost::Lease scripts;
    std::unique_ptr<RuntimeWorld> world;
    std::unique_ptr<InteractivePlay> play;
    DebugLineList debugLines;
    float lastAlpha = 0;

private:
    std::unique_ptr<Scene> pendingScene;
    bool BeginWorld(EditorContext &, EditorSceneViewport &, std::unique_ptr<ScriptTools> &, std::unique_ptr<Scene>,
                    std::string &);
};
