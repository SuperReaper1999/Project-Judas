#pragma once
#include "EditorPanelRegistry.h"
#include "EditorPluginHost.h"
#include "EditorPluginSelection.h"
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
    EditorViewportPresenter views;

  private:
    TextureHandle brandTexture;
    bool brandAttempted = false;
    friend class EditorAutomation;
    EditorPluginHost plugin;
    EditorPluginSelection pluginSelection;
    EditorPanelRegistry panels;
    EditorWorkspace workspace;
};
