#include "EditorVisuals.h"
#include "EditorCreationMenu.h"
#include "EditorDocumentActions.h"
#include "EditorDocument.h"
#include "Project.h"
#include "EditorShell.h"
#include "AppIcon.h"
#include <cstdio>
#include <utility>
#include <cstdlib>
#include "EditorCorePanels.h"
#include "EditorToolPanels.h"
#include "EditorPanels.h"
#include "EditorPreferences.h"
#include "EditorSceneViewport.h"
#include "EditorPlaySession.h"
#include "EngineHost.h"
#include "PerformanceProfiler.h"
#include "Window.h"
#include "glad/gl.h"
#include "vulkan/VulkanBackend.h"
#include "imgui.h"
#include "imgui_impl_opengl3.h"
#include <SDL2/SDL.h>

void EditorShell::RegisterPanels(EditorSceneViewport &scene, EditorPlaySession &session,
                                 EditorToolServices tools) {
    panels.Add({"scene-view", "Scene", "Scene", kEditorAllPanelPhases, &EditorPanelState::showSceneView, "Scene###Judas.Scene"},
               [this, &scene](auto &c) { views.DrawScene(c, scene); });
    panels.Add({"game-view", "Game", "Scene", kEditorAllPanelPhases, &EditorPanelState::showGameView, "Game###Judas.Game"},
               [this, &session](auto &c) { views.DrawGame(c, session); });
    RegisterEditorCorePanels(panels, plugins);
    RegisterEditorToolPanels(panels, tools);
    plugins.Configure(std::getenv("JUDAS_EDITOR_PLUGIN"), std::getenv("JUDAS_EDITOR_PLUGINS"));
    panels.Add({"external-panel", "Editor plugins", "Project", kEditorAllPanelPhases, nullptr},
               [this](auto &context) { plugins.Draw(context); });
}
void EditorShell::Destroy(Renderer &renderer) {
    plugins.Shutdown();
    views.Destroy(renderer);
    renderer.DestroyTexture(brandTexture);
    brandTexture = {};
    brandAttempted = false;
}

void EditorShell::Draw(EditorContext &c, EditorPreferences &preferences) {
    EditorFieldFrame fields(fieldOwner, c.document);
    auto &renderer = c.host.GetRenderer();
    if (!brandAttempted) {
        brandAttempted = true;
        TextureData pixels;
        std::string error;
        if (LoadDefaultAppIcon(pixels, error))
            brandTexture = renderer.CreateTexture(pixels);
        else
            std::fprintf(stderr, "Editor brand image: %s\n", error.c_str());
    }
    c.panels.brandImage = brandTexture.IsValid() ? renderer.EditorImageToken(brandTexture) : 0;
    views.BeginFrame();
    c.panels.sceneViewHovered = false;
    const bool stopped = c.phase == EditorPanelPhase::DebugStopped;
    ImGui::BeginDisabled(stopped);
    DrawEditorMainMenu(c.document, c.panels, c.requests, [&] {
        panels.DrawWindowMenu(c);
        if (ImGui::MenuItem("Editor plugins..."))
            plugins.OpenManager();
    });
    ImGui::EndDisabled();
    if (!stopped)
        plugins.DrawManager();
    workspace.BeginFrame(c.panels, preferences);
    ImGui::BeginDisabled(stopped);
    DrawEditorWorkspaceChrome(c.document, c.panels, c.requests, [&] {
        DrawEditorWorkspaceSelector(preferences, c.panels, c.document.Selected() != 0);
    });
    ImGui::EndDisabled();
    const bool tune = !stopped && c.panels.mode == EditorMode::Play && c.panels.focusLiveInspector;
    const bool openingGame = views.GameFocusPending();
    if (tune)
        c.panels.showInspector = true;
    const auto focus = std::exchange(c.panels.focusCommandWindow, {});
    panels.DrawAll(c);
    if (!focus.empty() && !stopped) {
        ImGui::SetWindowCollapsed(focus.c_str(), false);
        ImGui::SetWindowFocus(focus.c_str());
    }
    if (!stopped && palette.Begin(c.panels, c.host.GetWindow().IsMouseCaptured()))
        DrawCommands(c);
    // Let docking select the Game tab before moving keyboard focus. Focusing
    // both windows in the same frame can leave the old Scene tab visible.
    if (tune && !openingGame) {
        ImGui::SetWindowFocus("Inspector");
        c.panels.focusLiveInspector = false;
    }
    if (tune)
        views.ReleaseGameFocus();
    DrawStatusBar(c.document, c.panels);
}
// Collect from the live owners only while searching. Resolve the chosen ID
// against those owners again before it can issue a request.
void EditorShell::DrawCommands(EditorContext &c) {
    auto actions = EditorCreationActions();
    for (auto &action : actions) {
        action.disabled = CreationBlocker(c.panels, action);
        if (action.id.rfind("open.", 0) == 0)
            action.label = "Open " + action.label;
    }
    for (const auto &cmd : EditorDocumentActions::all) {
        const auto *reason = EditorDocumentActions::Blocker(cmd, c.document, c.panels);
        actions.push_back({cmd.id, EditorDocumentActions::Label(cmd, c.document, c.panels), cmd.keys, "Scene", cmd.aliases, reason ? reason : ""});
    }
    const std::string blocked = c.phase != EditorPanelPhase::Edit ? "Stop Play first." :
                                !c.project.IsLoaded() ? "Open a project first." : "";
    actions.push_back({"asset.tools", "Open materials, audio and import tools", "Show Asset Browser tools.",
                       "Content", "texture mesh model", blocked});
    actions.push_back({"asset.details", "Inspect selected asset", "Show the selected asset in Details.",
                       "Content", "edit shared material", blocked.empty() && !c.assets.Find(c.panels.browserSelection)
                           ? "Select an asset first." : blocked});
    actions.push_back({"editor.plugins", "Manage editor plugins", "Find and enable trusted local bundles.",
                       "Plugins", "Find Plugins", {}});
    panels.AppendActions(actions, c.phase);
    plugins.AppendActions(actions, c);
    const auto id = palette.Choose(actions);
    if (id.rfind("panel.", 0) == 0)
        panels.SetVisible(c, id.substr(6), true);
    else if (id.rfind("tool.", 0) == 0)
        plugins.OpenTool(id.substr(5), c);
    else if (id == "editor.plugins")
        plugins.OpenManager();
    else if (id.rfind("plugin.", 0) == 0)
        plugins.Reveal(id.substr(7), c.panels.focusCommandWindow);
    else if (id == "asset.tools" || id == "asset.details")
        OpenAssetTools(c.panels, id == "asset.details");
    else if (id.rfind("scene.", 0) == 0) {
        for (const auto &cmd : EditorDocumentActions::all)
            if (id == cmd.id)
                EditorDocumentActions::Request(cmd, c.document, c.panels, c.requests);
    } else if (!id.empty())
        RequestEditorCreation(c.panels, c.requests, id);
}

void EditorShell::DrawStopped(EditorContext &context, EditorPreferences &preferences) {
    auto stopped = context;
    stopped.phase = EditorPanelPhase::DebugStopped;
    Draw(stopped, preferences);
}
void EditorShell::Present(EngineHost &host) {
    auto &window = host.GetWindow();
    int width = 1, height = 1;
    if (window.UsesVulkan())
        JudasVulkan::DrawableSize(width, height);
    else {
        SDL_GL_MakeCurrent(window.NativeWindow(), window.NativeGLContext());
        SDL_GL_GetDrawableSize(window.NativeWindow(), &width, &height);
    }
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    glViewport(0, 0, width, height);
    const auto background = ImGui::GetStyleColorVec4(ImGuiCol_WindowBg);
    glClearColor(background.x, background.y, background.z, 1);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
    if (!window.UsesVulkan() && (ImGui::GetIO().ConfigFlags & ImGuiConfigFlags_ViewportsEnable)) {
        SDL_Window *backupWindow = SDL_GL_GetCurrentWindow();
        SDL_GLContext backupContext = SDL_GL_GetCurrentContext();
        ImGui::UpdatePlatformWindows();
        ImGui::RenderPlatformWindowsDefault();
        SDL_GL_MakeCurrent(backupWindow, backupContext);
    }
}

void EditorShell::PresentVulkanViewports(EngineHost &host) {
    if (!host.GetWindow().UsesVulkan() ||
        !(ImGui::GetIO().ConfigFlags & ImGuiConfigFlags_ViewportsEnable))
        return;
    JUDAS_PROFILE_SCOPE("Detached editor viewport render and present");
    ImGui::UpdatePlatformWindows();
    ImGui::RenderPlatformWindowsDefault(nullptr, &host.GetRenderer());
}
