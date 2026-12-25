#include "EditorVisuals.h"
#include "EditorOverlayMenu.h"
#include <cstdio>
#include "EditorViewportPresenter.h"
#include "EditorContext.h"
#include "EditorPanels.h"
#include "EditorSceneViewport.h"
#include "EditorPlaySession.h"
#include "EngineHost.h"
#include "Window.h"
#include "Renderer.h"
#include "imgui.h"
#include "imgui_internal.h"
#include <algorithm>
namespace {
void Surface(EditorViewSurface &surface) {
    const auto p = ImGui::GetCursorScreenPos(), s = ImGui::GetContentRegionAvail();
    surface.bounds = {{p.x, p.y}, {std::max(1.f, s.x), std::max(1.f, s.y)}};
    const auto *viewport = ImGui::GetWindowViewport();
    surface.nativeOrigin = {viewport->Pos.x, viewport->Pos.y};
    surface.windowId = Uint32(reinterpret_cast<intptr_t>(viewport->PlatformHandle));
    surface.visible = s.x > 1 && s.y > 1;
    surface.focused = ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows);
}
void Image(EditorViewSurface &surface, Renderer &renderer, RenderTargetHandle &target, bool frozen,
           std::string &status) {
    std::string error;
    if (!frozen && !renderer.ResizeRenderTarget(target, int(surface.bounds.size.x),
                                                int(surface.bounds.size.y), error, /*display=*/true)) {
        status = "Viewport unavailable: " + error;
        ImGui::TextWrapped("%s", status.c_str());
        return;
    }
    if (target.IsValid()) {
        const auto token = renderer.EditorImageToken(renderer.RenderTargetTexture(target));
        ImGui::Image(static_cast<ImTextureID>(token), {surface.bounds.size.x, surface.bounds.size.y}, {0, 1},
                     {1, 0});
        surface.hovered = ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenBlockedByActiveItem) &&
                          ImGui::IsWindowHovered(ImGuiHoveredFlags_RootAndChildWindows);
        // ImGui normally focuses windows on a left press only. Editor camera
        // gestures also begin with right/middle, but must not steal a widget's
        // active drag, a text edit or a popup's pointer ownership.
        if (surface.hovered && !ImGui::GetIO().WantTextInput && !ImGui::IsAnyItemActive() &&
            (ImGui::IsMouseClicked(ImGuiMouseButton_Right) ||
             ImGui::IsMouseClicked(ImGuiMouseButton_Middle))) {
            ImGui::SetWindowFocus();
            surface.focused = ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows);
        }
    } else
        ImGui::Dummy({surface.bounds.size.x, surface.bounds.size.y});
}
} // namespace
void EditorViewportPresenter::BeginFrame() {
    scene.visible = scene.hovered = game.visible = game.hovered = false;
}
void EditorViewportPresenter::DrawScene(EditorContext &context, EditorSceneViewport &viewport) {
    if (focusScene) {
        ImGui::SetNextWindowFocus();
        focusScene = false;
    }
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {0, 0});
    if (ImGui::Begin("Scene###Judas.Scene", &context.panels.showSceneView,
                     ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse)) {
        Surface(scene);
        context.panels.workspace.viewport = scene.bounds;
        Image(scene, context.host.GetRenderer(), viewport.target,
              context.phase == EditorPanelPhase::DebugStopped, context.panels.status);
        const auto afterImage = ImGui::GetCursorScreenPos();
        const float scale = ImGui::GetIO().FontGlobalScale;
        bool overlayOwns = false;
        ImGui::SetCursorScreenPos(
            {scene.bounds.position.x + 12 * scale, scene.bounds.position.y + 12 * scale});
        ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, {9 * scale, 5 * scale});
        ImGui::BeginDisabled(context.phase != EditorPanelPhase::Edit);
        if (EditorVisuals::ActionButton(context.panels.view2D ? "2D Orthographic" : "Perspective",
                                        EditorVisuals::Icon::Cube))
            ImGui::OpenPopup("sceneProjection");
        overlayOwns |= ImGui::IsMouseHoveringRect(ImGui::GetItemRectMin(), ImGui::GetItemRectMax()) ||
                       ImGui::IsItemActive();
        if (ImGui::BeginPopup("sceneProjection")) {
            if (ImGui::MenuItem("Perspective (3D)", nullptr, !context.panels.view2D))
                context.panels.view2D = false;
            if (ImGui::MenuItem("Orthographic (2D)", nullptr, context.panels.view2D))
                context.panels.view2D = true;
            ImGui::EndPopup();
        }
        ImGui::EndDisabled();
        const float toolsWidth = 185 * scale;
        if (scene.bounds.size.x > 400 * scale) {
            ImGui::SetCursorScreenPos({scene.bounds.position.x + scene.bounds.size.x - toolsWidth,
                                       scene.bounds.position.y + 12 * scale});
            ImGui::BeginDisabled(context.phase == EditorPanelPhase::DebugStopped);
            if (EditorVisuals::ActionButton("Overlays", EditorVisuals::Icon::Light))
                ImGui::OpenPopup("sceneOverlays");
            overlayOwns |= ImGui::IsMouseHoveringRect(ImGui::GetItemRectMin(), ImGui::GetItemRectMax()) ||
                           ImGui::IsItemActive();
            if (ImGui::BeginPopup("sceneOverlays")) {
                DrawEditorOverlayMenu(context.panels.debug);
                ImGui::EndPopup();
            }
            ImGui::SameLine();
            ImGui::BeginDisabled(context.phase != EditorPanelPhase::Edit ||
                                 !context.document.SelectedObject());
            if (EditorVisuals::ActionButton("Frame", EditorVisuals::Icon::Search))
                context.requests.focusSelection = true;
            overlayOwns |= ImGui::IsMouseHoveringRect(ImGui::GetItemRectMin(), ImGui::GetItemRectMax()) ||
                           ImGui::IsItemActive();
            ImGui::EndDisabled();
            ImGui::EndDisabled();
        }
        ImGui::PopStyleVar();
        // Keep the active operation and its real owner in view, including
        // when the hierarchy selection is unrelated to a drawing draft.
        const auto &ui = context.panels;
        const auto &tool = ui.session;
        const auto *target = context.document.SelectedObject();
        std::string activity;
        if (context.phase != EditorPanelPhase::Edit) {
            if (target) activity = "Selected in Play";
        } else if (tool.active == EditorToolSession::Route || tool.active == EditorToolSession::Body) {
            const bool road = tool.active == EditorToolSession::Route;
            const auto &r = viewport.road;
            const auto &w = viewport.lake;
            target = context.document.GetScene().Find(road ? (r.object ? r.object : r.landscape)
                                                          : (w.water ? w.water : w.terrain));
            const auto count = road ? r.points.size() : w.points.size();
            activity = road ? (r.layout ? "Place junction" : "Draw road") : "Draw " + tool.waterLabel;
            activity += "   " + std::to_string(count) + (count == 1 ? " point" : " points");
        } else if (tool.active == EditorToolSession::Brush) {
            activity = tool.brushLabel;
        } else if (context.document.Selection().size() > 1) {
            activity = std::to_string(context.document.Selection().size()) + " selected";
            target = nullptr;
        } else if (target && tool.active == EditorToolSession::Transform)
            activity = ui.gizmoMode == GizmoMode::Translate ? "Move" :
                       ui.gizmoMode == GizmoMode::Rotate ? "Rotate" : "Scale";
        if ((target || !activity.empty()) && scene.bounds.size.x > 60 * scale) {
            const auto position = ImVec2(scene.bounds.position.x + 12 * scale,
                                         scene.bounds.position.y + scene.bounds.size.y - 34 * scale);
            if (target) {
                if (!activity.empty()) activity += "   |   ";
                activity += target->name;
            }
            auto background = EditorVisuals::SurfaceColor();
            background.w = .92f;
            const float width = std::min(ImGui::CalcTextSize(activity.c_str()).x + 20 * scale,
                                         scene.bounds.size.x - 24 * scale);
            auto *draw = ImGui::GetWindowDrawList();
            draw->AddRectFilled(position, {position.x + width, position.y + 26 * scale},
                                ImGui::GetColorU32(background), 5 * scale);
            const float end = position.x + width - 9 * scale;
            ImGui::RenderTextEllipsis(draw, {position.x + 9 * scale, position.y + 5 * scale},
                                      {end, position.y + 26 * scale}, end, end, activity.c_str(), nullptr, nullptr);
        }
        // Overlay widgets own their physical rectangles even while disabled.
        // Submit the image's drop target only after those owners are known;
        // otherwise dropping over a toolbar control creates an object below it.
        const ImRect imageRect(
            {scene.bounds.position.x, scene.bounds.position.y},
            {scene.bounds.position.x + scene.bounds.size.x, scene.bounds.position.y + scene.bounds.size.y});
        if (context.phase == EditorPanelPhase::Edit && !overlayOwns &&
            ImGui::BeginDragDropTargetCustom(imageRect, ImGui::GetID("SceneAssetDrop"))) {
            if (const auto *payload = ImGui::AcceptDragDropPayload(kAssetDragPayload)) {
                viewport.pendingDropAsset.assign(static_cast<const char *>(payload->Data), payload->DataSize);
                viewport.pendingDropDelivered = true;
                viewport.pendingDropPosition = {ImGui::GetIO().MousePos.x, ImGui::GetIO().MousePos.y};
            }
            ImGui::EndDragDropTarget();
        }
        ImGui::SetCursorScreenPos(afterImage);
        ImGui::Dummy({0, 0});
        scene.hovered &= !overlayOwns;
        context.panels.sceneViewHovered = scene.hovered;
    }
    ImGui::End();
    ImGui::PopStyleVar();
}
void EditorViewportPresenter::DrawGame(EditorContext &context, EditorPlaySession &session) {
    if (focusGame) {
        ImGui::SetNextWindowFocus();
        focusGame = false;
    }
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {0, 0});
    if (ImGui::Begin("Game###Judas.Game", &context.panels.showGameView,
                     ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse)) {
        if (session.world) {
            Surface(game);
            Image(game, context.host.GetRenderer(), gameTarget,
                  context.phase == EditorPanelPhase::DebugStopped, context.panels.status);
            // Switching tabs to watch an edit gives ImGui window focus.
            // Crossing the picture on the way to a field must not also
            // return input or relative mouse capture to the game.
            if (waitForGameClick) {
                if (game.hovered && ImGui::IsMouseClicked(ImGuiMouseButton_Left))
                    waitForGameClick = false;
                else
                    game.focused = false;
            }
        } else {
            ImGui::Spacing();
            ImGui::TextUnformatted("Play your scene");
            ImGui::TextWrapped("Press Play or F5. Shift+F1 focuses the Inspector during Play.");
            if (ImGui::Button("Play scene"))
                context.requests.play = true;
        }
    }
    ImGui::End();
    ImGui::PopStyleVar();
}
void EditorViewportPresenter::ConfigureInput(Window &window, bool playing) {
    if (!playing)
        waitForGameClick = false;
    else if (scene.hovered && ImGui::IsMouseClicked(ImGuiMouseButton_Left))
        ReleaseGameFocus();
    const auto &surface = playing ? game : scene;
    if (!surface.visible) {
        if (!playing)
            window.ClearInputRegion();
        window.SetInputClaimed(true, true);
        window.SetMouseCaptured(false);
        return;
    }
    WindowInputRegion region{surface.windowId,
                             {int(surface.bounds.position.x - surface.nativeOrigin.x),
                              int(surface.bounds.position.y - surface.nativeOrigin.y),
                              int(surface.bounds.size.x), int(surface.bounds.size.y)},
                             int(surface.bounds.size.x),
                             int(surface.bounds.size.y)};
    window.SetInputRegion(region);
    const bool keyboard = surface.focused && !ImGui::GetIO().WantTextInput;
    const bool pointer = keyboard && (surface.hovered || window.IsMouseCaptured());
    window.SetInputClaimed(!keyboard, !pointer && !window.IsMouseCaptured());
}

bool EditorViewportPresenter::BeginGameTarget(Renderer &renderer, bool renderHidden) {
    return (ShouldRenderGame() || (renderHidden && gameTarget.IsValid())) &&
           renderer.BeginRenderTarget(gameTarget);
}
void EditorViewportPresenter::EndGameTarget(Renderer &renderer) {
    renderer.EndRenderTarget();
}
void EditorViewportPresenter::Destroy(Renderer &renderer) {
    if (gameTarget.IsValid())
        renderer.DestroyRenderTarget(gameTarget);
    gameTarget = {};
}
