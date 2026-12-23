#include "EditorVisuals.h"
#include "EditorCreationMenu.h"
#include "EditorDocumentActions.h"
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
    RegisterEditorCorePanels(panels);
    RegisterEditorToolPanels(panels, tools);
    plugins.Configure(std::getenv("JUDAS_EDITOR_PLUGIN"), std::getenv("JUDAS_EDITOR_PLUGINS"));
    if (plugins.Configured())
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
        plugins.DrawMenu();
    });
    ImGui::EndDisabled();
    workspace.BeginFrame(c.panels, preferences);
    ImGui::BeginDisabled(stopped);
    DrawEditorWorkspaceChrome(
        c.document, c.panels, c.requests, [&] { DrawEditorWorkspaceSelector(preferences, c.panels); },
        [&] {
            using Icon = EditorVisuals::Icon;
            const float width = ImGui::GetIO().DisplaySize.x / ImGui::GetIO().FontGlobalScale;
            auto workflow = [&](const char *label, const char *preset, Icon icon) {
                const bool selected = preferences.WorkspaceName() == preset && !views.Game().focused;
                const bool authorOnly = std::string(preset) == "Audio" || std::string(preset) == "UI";
                const bool unavailable = authorOnly && c.phase != EditorPanelPhase::Edit;
                ImGui::BeginDisabled(unavailable);
                if (EditorVisuals::ActionButton(label, icon, selected, {0, 32.f * ImGui::GetIO().FontGlobalScale})) {
                    preferences.QueueWorkspace(preset);
                    if (std::string(preset) == "Scene")
                        views.RequestSceneFocus();
                }
                ImGui::EndDisabled();
                if (unavailable && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
                    ImGui::SetTooltip("Stop Play to use this authoring workspace.");
            };
            workflow("Scene", "Scene", Icon::Scene);
            ImGui::SameLine();
            if (EditorVisuals::ActionButton("Playtest", Icon::Play, views.Game().focused, {0, 32.f * ImGui::GetIO().FontGlobalScale})) {
                c.panels.showGameView = true;
                views.RequestGameFocus();
            }
            ImGui::SetItemTooltip(
                "View the actual game. Press Play to start or Stop to return to authoring.");
            if (width >= 720) {
                ImGui::SameLine();
                workflow(width < 1000 ? "Scripts" : "Scripting", "Scripting", Icon::Script);
                ImGui::SameLine();
                workflow(width < 1000 ? "Animate" : "Animation", "Animation", Icon::Animation);
                ImGui::SameLine();
                workflow("Audio", "Audio", Icon::Audio);
                ImGui::SameLine();
                workflow("UI", "UI", Icon::UI);
            } else {
                ImGui::SameLine();
                if (EditorVisuals::ActionButton("Workflows...", Icon::Settings))
                    ImGui::OpenPopup("editorWorkflows");
                if (ImGui::BeginPopup("editorWorkflows")) {
                    for (const auto &name : EditorPreferences::WorkspaceNames()) {
                        const bool unavailable =
                            c.phase != EditorPanelPhase::Edit && (name == "Audio" || name == "UI");
                        if (ImGui::MenuItem(name.c_str(), nullptr, false, !unavailable))
                            preferences.QueueWorkspace(name);
                        if (unavailable && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
                            ImGui::SetTooltip("Stop Play to use this authoring workspace.");
                    }
                    ImGui::EndPopup();
                }
            }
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
        actions.push_back({cmd.id, cmd.label, cmd.keys, "Scene", cmd.aliases, reason ? reason : ""});
    }
    const std::string blocked = c.phase != EditorPanelPhase::Edit ? "Stop Play first." :
                                !c.project.IsLoaded() ? "Open a project first." : "";
    actions.push_back({"asset.tools", "Open materials, audio and import tools", "Show Asset Browser tools.",
                       "Content", "texture mesh model", blocked});
    actions.push_back({"asset.details", "Inspect selected asset", "Show the selected asset in Details.",
                       "Content", "edit shared material", blocked.empty() && !c.assets.Find(c.panels.browserSelection)
                           ? "Select an asset first." : blocked});
    panels.AppendActions(actions, c.phase);
    plugins.AppendActions(actions);
    const auto id = palette.Choose(actions);
    if (id.rfind("panel.", 0) == 0)
        panels.SetVisible(c, id.substr(6), true);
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
