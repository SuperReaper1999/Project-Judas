#pragma once
#include "EditorFieldFrame.h"
#include "EditorPanelRegistry.h"
#include "EditorCommandPalette.h"
#include "EditorPluginSet.h"
#include "render/RenderTypes.h"
#include "EditorViewportPresenter.h"
#include "EditorWorkspace.h"
struct EditorContext;
struct EditorSceneViewport;
struct EditorPlaySession;
struct EditorToolServices;
class EditorPreferences;
class EngineHost;
class Renderer;

// Dock/UI orchestration only. It never updates a world or evaluates scripts.
class EditorShell {
  public:
    void RegisterPanels(EditorSceneViewport &, EditorPlaySession &, EditorToolServices);
    void Draw(EditorContext &, EditorPreferences &);
    void DrawStopped(EditorContext &, EditorPreferences &);
    void Present(EngineHost &);
    void PresentVulkanViewports(EngineHost &);
    void Destroy(Renderer &);
    void ResetPluginJobs() { plugins.ResetJobs(); }
    EditorViewportPresenter views;

  private:
    void DrawCommands(EditorContext &);
    TextureHandle brandTexture;
    bool brandAttempted = false;
    friend class EditorAutomation;
    EditorFieldOwner fieldOwner;
    EditorPluginSet plugins;
    EditorPanelRegistry panels;
    EditorCommandPalette palette;
    EditorWorkspace workspace;
};
