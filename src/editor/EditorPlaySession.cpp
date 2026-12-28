#include "EditorPlaySession.h"
#include "AssetBrowserPanel.h"
#include "EditorContext.h"
#include "EditorDocument.h"
#include "EditorPanels.h"
#include "EditorSceneViewport.h"
#include "EngineHost.h"
#include "InteractivePlay.h"
#include "ModAuthoring.h"
#include "ModelArchive.h"
#include "PerformanceProfiler.h"
#include "Project.h"
#include "RuntimeWorld.h"
#include "SceneSerialization.h"
#include "SceneSession.h"
#include "ScriptTools.h"
#include "WorldCoordinates.h"
#include "WorldDebugView.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <memory>
#include <string>
#include <unordered_set>
#include <vector>

namespace fs = std::filesystem;
#include "EditorSceneViewport.h"
EditorPlaySession::EditorPlaySession() = default;
EditorPlaySession::~EditorPlaySession() = default;
bool IsEditorPlaySource(const EditorDocument &doc, const RuntimeWorld &world) {
    const auto session = world.SceneControl();
    return session && session->IsEditorPlay() &&
           session->ProjectConfig().MakeRelative(doc.Path()) == session->Current();
}

bool EditorPlaySession::StartPlay(EditorContext &context, EditorSceneViewport &viewport,
                                  std::unique_ptr<ScriptTools> &scriptTools, std::string &outError) {
    JUDAS_PROFILE_SCOPE("Editor Play startup");
    Project playedProject = context.project;
    if (!JudasMods::PrepareSession(playedProject, false, outError))
        return false;
    Scene playedScene = context.document.GetScene();
    if (playedProject.ModSession()) {
        const auto logical = context.project.MakeRelative(context.document.Path());
        if (playedProject.ModSession()->sceneFiles.count(logical) &&
            !LoadSceneFromFile(playedProject.Resolve(logical), playedScene, outError))
            return false;
        ResetEditorAssetThumbnails(context.panels);
        context.host.OpenContentView(playedProject.ModSession()->assets);
        context.project.SetModSession(playedProject.ModSession());
    }
    viewport.CancelCameraNavigation(context);
    if (JudasCompiled::ModuleHost::load) {
        scripts = JudasCompiled::ModuleHost::load(context.host.Assets(), outError);
        if (!scripts) {
            std::fprintf(stderr, "[native Play] %s\n", outError.c_str());
            StopPlay(context, viewport);
            return false;
        }
        pendingScene = std::make_unique<Scene>(std::move(playedScene));
        context.panels.status = scripts->summary;
        return true;
    }
    return BeginWorld(context, viewport, scriptTools, std::make_unique<Scene>(std::move(playedScene)), outError);
}

bool EditorPlaySession::PollStart(EditorContext &context, EditorSceneViewport &viewport,
                                  std::unique_ptr<ScriptTools> &scriptTools, std::string &outError) {
    if (!scripts->Poll(context.host.Assets(), outError, false))
        return false;
    if (!outError.empty()) {
        std::fprintf(stderr, "[native Play] %s\n", outError.c_str());
        StopPlay(context, viewport);
        if (scriptTools) {
            scriptTools->restoreWarnings.clear();
            scriptTools->projectDiagnostics = {{0, 0, {}, "native compile/link", outError}};
            scriptTools->status = "Play failed. Fix the source and press Play again.";
            context.panels.showScriptTools = true;
        }
        return true;
    }
    JudasCompiled::ModuleHost::active = scripts.get();
    BeginWorld(context, viewport, scriptTools, std::move(pendingScene), outError);
    return true;
}

bool EditorPlaySession::BeginWorld(EditorContext &context, EditorSceneViewport &viewport,
                                   std::unique_ptr<ScriptTools> &scriptTools, std::unique_ptr<Scene> start,
                                   std::string &outError) {
    JUDAS_PROFILE_SCOPE("Editor Play world startup");
    world = std::make_unique<RuntimeWorld>();
    world->audioGroups = context.project.Settings().audio;
    world->ConfigureProject(context.project.Settings());
    world->SetSceneControl(std::make_shared<SceneSession>(context.project, context.document.Path()));
    const Scene &playedScene = *start;
    world->SceneControl()->EnableEditorPlay(std::move(start));
    if (!world->Build(playedScene, &context.host.Resources(), outError,
                      &context.project.Settings().classification, &context.project.Settings().navigation)) {
        StopPlay(context, viewport);
        return false;
    }
    if (context.project.IsLoaded() &&
        !context.host.GetWindow().Input().SetMap(context.project.Settings().input, outError)) {
        StopPlay(context, viewport);
        return false;
    }
    if (!scriptTools)
        scriptTools = std::make_unique<ScriptTools>();
    if (scripts) {
        scriptTools->clockReset = true; // Compiler time is never a simulation delta.
        scriptTools->projectDiagnostics.clear();
        scriptTools->restoreWarnings.clear();
        if (context.project.Settings().saveMode == "world")
            scriptTools->restoreWarnings = scripts->restoreWarnings;
        scriptTools->status = scripts->summary;
        if (!scriptTools->restoreWarnings.empty())
            scriptTools->status += " | Review full-world save warnings in Scripting";
    }
    scriptTools->Attach(*world, context.host);
    play = std::make_unique<InteractivePlay>();
    if (!play->Begin(*world, WorldCoordinates(playedScene.Settings().worldOrigin), outError)) {
        play.reset();
        StopPlay(context, viewport);
        return false;
    }
    viewport.BeginObservation(context.document.GetScene().Settings().worldOrigin);
    play->SetScriptFaultNoticeEnabled(true);
    // The debug view over the played world, inside the 3D frame.
    play->SetWorldOverlay([this, panels = &context.panels](Renderer &renderer, float alpha) {
        if (!panels->debug.AnyEnabled() || !world)
            return;
        debugLines.Clear();
        BuildWorldDebugLines(*world, alpha, panels->debug, debugLines);
        renderer.DrawDebugLines(debugLines.Lines());
    });
    context.panels.runtime = world.get();
    context.runtime = world.get();
    context.panels.renderPreviewHistory.reset();
    context.panels.playFieldSelection.reset();
    context.panels.mode = EditorMode::Play;
    context.document.AdvanceContext();
    context.panels.status = scripts ? scriptTools->status : "Playing project scripts; Stop restores authored state";
    // Keys pressed while editing (F to focus, R, Space, ...) must not fire
    // as gameplay requests on the first played frame, and a gizmo drag in
    // progress is abandoned.
    viewport.drag = GizmoDrag{};
    viewport.hoverAxis = GizmoAxis::None;
    if (context.document.EditInProgress())
        context.document.CancelEdit();
    context.host.GetWindow().ClearPendingRequests();
    context.host.GetWindow().SetMouseCaptured(world->pointerCapture && !context.panels.focusLiveInspector);
    return true;
}

void EditorPlaySession::StopPlay(EditorContext &context, EditorSceneViewport &viewport) {
    context.host.GetWindow().ClearInputRegion();
    viewport.CancelCameraNavigation(context);
    viewport.EndObservation(context);
    if (play)
        play->End();
    context.host.GetWindow().Input().StopRumble();
    play.reset();
    world.reset(); // Only explicitly copied fields belong to the document.
    pendingScene.reset();
    scripts.reset();
    if (context.project.ModSession()) {
        auto retiringContent = context.project.ModSession(); // ResourceManager release joins late readers
        ResetEditorAssetThumbnails(context.panels);
        context.host.OpenProjectAssets(context.project.RootDir(), context.project.AssetsDir());
        context.project.SetModSession({});
        std::string error;
        if (!JudasMods::OpenAuthorAssets(context.project, context.host.Assets(), error))
            context.panels.status = error;
    }
    context.panels.runtime = nullptr;
    context.panels.renderPreviewHistory.reset();
    context.panels.playFieldSelection.reset();
    context.panels.mode = EditorMode::Edit;
    context.panels.runtimeInfo.clear();
    context.panels.status = "Stopped. Temporary Play changes and locks discarded.";
    context.host.GetWindow().SetMouseCaptured(false);
    context.host.GetWindow().Input().DiscardStickHistory();
}

bool EditorPlaySession::Frame(EditorContext &context, std::unique_ptr<ScriptTools> &scriptTools,
                              float deltaSeconds, bool render, bool allowCapture,
                              const RenderTargetHandle *destination, bool auxiliary) {
    auto &window = context.host.GetWindow();
    auto &renderer = context.host.GetRenderer();
    auto &host = context.host;
    bool clockReset = false;
    std::string error;
    if (!scriptTools)
        scriptTools = std::make_unique<ScriptTools>();
    scriptTools->Attach(*world, host);
    if (scriptTools->ApplyReload(*world, context.project.Settings().saveMode == "world"))
        context.panels.status = scriptTools->status;
    play->SetPointerCaptureAllowed(allowCapture);
    // The identical frame the runtime runs. Escape opens the M13
    // pause menu, which releases the mouse for the editor panels.
    lastAlpha = play->Frame(window, renderer, deltaSeconds, render, destination, auxiliary);
    if (scriptTools->clockReset) {
        clockReset = true;
        scriptTools->clockReset = false;
    }
    if (scriptTools->stopRequested) {
        context.requests.stop = true;
        scriptTools->stopRequested = false;
    }
    if (scriptTools->quitRequested) {
        context.requests.quit = true;
        scriptTools->quitRequested = false;
    }
    if (auto scenes = world->SceneControl()) {
        scenes->AdvanceStreaming(*world, play->IsPaused());
        auto *previousWorld = world.get();
        scenes->AdvanceSaves(world, *play, host.Resources(), error);
        // Clear the Load edge without turning a held confirm button into a new jump.
        if (previousWorld != world.get())
            window.Input().DiscardPending();
        if (!error.empty()) {
            std::fprintf(stderr, "Save service: %s\n", error.c_str());
            error.clear();
        }
        if (!scenes->Apply(world, *play, host.Resources(), error))
            std::fprintf(stderr, "Scene transition: %s\n", error.c_str());
        if (previousWorld != world.get()) {
            window.Input().DiscardStickHistory();
            context.panels.playFieldSelection.reset();
        }
        context.panels.runtime = world.get();
        context.runtime = world.get();
    }
    context.panels.playPaused = play->IsPaused();
    if (play->QuitRequested())
        context.requests.stop = true;
    const RuntimeWorld::LifecycleCounts counts = world->CountLifecycle();
    char info[200];
    std::snprintf(info, sizeof(info),
                  "entities %zu full / %zu coarse / %zu dormant / %zu destroyed | %zu physics bodies | %zu "
                  "particles",
                  counts.full, counts.coarse, counts.dormant, counts.destroyed, counts.physicsBodies,
                  world->VisualEmitters().size());
    context.panels.runtimeInfo = info;

    return clockReset;
}
