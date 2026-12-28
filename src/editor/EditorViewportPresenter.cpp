#include "EditorVisuals.h"
#include "EditorPlanetView.h"
#include "EditorOverlayMenu.h"
#include <cstdio>
#include "EditorViewportPresenter.h"
#include "EditorContext.h"
#include "EditorPanels.h"
#include "EditorSceneViewport.h"
#include "LandscapeFootprint.h"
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
void WorldSketch::Draw(const glm::mat4 &matrix, glm::vec2 position, glm::vec2 size) const {
    if (handles.empty() && faces.empty() && magnets.empty()) return;
    auto *draw = ImGui::GetWindowDrawList();
    const auto fill = warning ? IM_COL32(194, 99, 14, 165) : water ? IM_COL32(18, 156, 226, 134) :
                      ghost ? IM_COL32(66, 195, 161, 110) : IM_COL32(29, 42, 55, 167);
    auto project = [&](glm::vec4 p) {
        return ImVec2(position.x + (1 + p.x / p.w) * .5f * size.x, position.y + (1 - p.y / p.w) * .5f * size.y);
    };
    draw->PushClipRect({position.x, position.y}, {position.x + size.x, position.y + size.y}, true);
    const auto flags = draw->Flags;
    draw->Flags &= ~ImDrawListFlags_AntiAliasedFill;
    for (const auto &face : faces) {
        // Clip at the near plane so moving through a large patch never
        // projects the part behind the camera across the whole viewport.
        ImVec2 points[4];
        unsigned n=0;
        auto a = matrix * glm::vec4(face[2], 1);
        for (auto v : face) {
            auto b = matrix * glm::vec4(v, 1);
            const auto u = a.z + a.w, t = b.z + b.w;
            if ((u > 0) != (t > 0)) points[n++] = project(glm::mix(a, b, u / (u - t)));
            if (t > 0) points[n++] = project(b);
            a = b;
        }
        if (n >= 3) draw->AddConvexPolyFilled(points, int(n), fill);
    }
    draw->Flags = flags;
    if (water && warning) {
        for (size_t i=0; i<limit.size(); ++i) {
            auto a=matrix*glm::vec4(limit[i],1);
            auto b=matrix*glm::vec4(limit[(i+1)%limit.size()],1);
            const auto u=a.z+a.w, t=b.z+b.w;
            if (u<=0 && t<=0) continue;
            if (u<=0) a=glm::mix(a,b,u/(u-t));
            else if (t<=0) b=glm::mix(a,b,u/(u-t));
            draw->AddLine(project(a),project(b),IM_COL32(255,181,53,255),2);
        }
    }
    const float radius = ImGui::GetFontSize() * .37f;
    for (const auto &m : magnets) {
        auto v = matrix * glm::vec4(m.point, 1);
        if (v.z+v.w<=0) continue;
        const auto p=project(v);
        const auto colour=m.available?IM_COL32(86,247,205,255):IM_COL32(255,158,98,230);
        draw->AddCircle(p,radius+3,IM_COL32(12,28,38,230),24,4.f);
        draw->AddCircle(p,radius+3,colour,24,2.f);
        draw->AddLine({p.x-4,p.y},{p.x+4,p.y},colour,2.f);
        if(m.available)draw->AddLine({p.x,p.y-4},{p.x,p.y+4},colour,2.f);
    }
    for (size_t i=0; i<handles.size(); ++i) {
        auto v = matrix * glm::vec4(handles[i], 1);
        if (v.z + v.w <= 0) continue;
        auto p = project(v);
        draw->AddCircleFilled(p, radius + 1.5f, IM_COL32(15, 26, 30, 240), 16);
        draw->AddCircleFilled(p, radius, int(i)==selected ? IM_COL32(255, 195, 81, 255) :
                              water ? IM_COL32(116, 227, 255, 255) : IM_COL32(117, 233, 208, 255), 16);
    }
    draw->PopClipRect();
}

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
        if (context.phase == EditorPanelPhase::Edit && (context.panels.showRoadSpline || context.panels.showLakeBrush))
            viewport.sketch.Draw(viewport.camera.ProjectionMatrix(scene.bounds.size.x / scene.bounds.size.y) *
                viewport.camera.ViewMatrix(), scene.bounds.position, scene.bounds.size);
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
        // Frame the current surface from above only on request. Preserve the
        // user's ordinary perspective, including their last orbit distance.
        const auto &doc = context.document;
        const auto &objects = doc.GetScene();
        const auto *land = objects.Find(doc.Selected());
        const auto *other = land ? LandscapeScope::Partner(doc, land->id) : nullptr;
        if (context.panels.showRoadSpline && viewport.road.landscape) {
            land = objects.Find(viewport.road.landscape);
            other = objects.Find(viewport.road.gradeNeighbour);
        } else if (context.panels.showLakeBrush && viewport.lake.terrain) {
            land = objects.Find(viewport.lake.terrain);
            other = objects.Find(viewport.lake.second);
        }
        const auto *planet = viewport.PlanetOwner(context);
        if (planet) EditorPlanetView::Draw(context,viewport,*planet,overlayOwns);
        auto &prior = viewport.beforeOverview;
        if (viewport.overviewScene != doc.Path() || context.panels.view2D) prior.reset();
        if (!planet && (prior || LandscapeScope::Tile(land)) && !context.panels.view2D && scene.bounds.size.x > 360 * scale) {
            ImGui::SameLine();
            if (ImGui::Button(prior ? "Return view" : "View from above")) {
                viewport.CancelCameraNavigation(context);
                if (prior) {
                    viewport.camera = *prior;
                    prior.reset();
                } else {
                    prior = viewport.camera;
                    viewport.overviewScene = doc.Path();
                    auto lo = land->transform.position - land->render->halfExtents;
                    auto hi = land->transform.position + land->render->halfExtents;
                    if (LandscapeScope::Tile(other)) {
                        lo = glm::min(lo, other->transform.position - other->render->halfExtents);
                        hi = glm::max(hi, other->transform.position + other->render->halfExtents);
                    }
                    if (!other && ((context.panels.showRoadSpline && viewport.road.landscape == land->id) ||
                        context.panels.showLakeBrush)) {
                        std::vector<SceneObjectId> owners;
                        std::string reason;
                        if (LandscapeScope::DiscoverPlanar(objects, *land, [](const auto &) { return true; },
                                                           owners, reason)) {
                            for (auto id : owners) {
                                const auto &tile = *objects.Find(id);
                                lo = glm::min(lo, tile.transform.position - tile.render->halfExtents);
                                hi = glm::max(hi, tile.transform.position + tile.render->halfExtents);
                            }
                        } else context.panels.status = reason;
                    }
                    const auto span = hi - lo;
                    const float aspect = scene.bounds.size.x / scene.bounds.size.y;
                    viewport.camera.SetPose({}, 180.f, -87.f);
                    viewport.camera.LookAt((hi + lo) * .5f, 1.08f * std::max(span.z, span.x / aspect) +
                                                               std::min(span.y * .5f, span.z * .2f));
                }
            }
            ImGui::SetItemTooltip("%s", prior ? "Return to the previous camera" : "Look down on the working area. North is up.");
            overlayOwns |= ImGui::IsItemHovered() || ImGui::IsItemActive();
        }
        ImGui::EndDisabled();
        const float toolsWidth = 185 * scale;
        if (scene.bounds.size.x > (planet ? 650 : prior || LandscapeScope::Tile(land) ? 500 : 400) * scale) {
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
            if (road && r.layout) activity = count ? "Adjust junction" : "Place junction";
            else if (!road && w.geographic && w.shape==LakeBrush::Draft::Coastline) activity="Set sea level";
            else {
                activity = road ? "Draw road" : "Draw " + tool.waterLabel;
                activity += "   " + std::to_string(count) + (count == 1 ? " point" : " points");
            }
            if (road ? r.gradeNeighbour != 0 : w.second != 0) {
                activity += "   |   Both tiles";
                target = nullptr;
            }
        } else if (tool.active == EditorToolSession::PlanetStamp) {
            const char *action=tool.stampLayer==-5 ? "Excavate" : tool.stampLayer==-6 ? "Fill rock" :
                               tool.stampLayer==-1 ? "Raise" : tool.stampLayer==-4 ? "Lower" :
                               tool.stampLayer==-3 ? "Flatten from first point" :
                               tool.stampLayer==-2 ? "Smooth" : tool.stampLayer>=4 ? "Paint globe" : "Paint terrain";
            activity = std::string(action)+"   /   Drag on surface   Esc to cancel";
        } else if (tool.active == EditorToolSession::Brush) {
            activity = tool.brushLabel;
            if (LandscapeScope::Tile(land) && LandscapeScope::Tile(other)) {
                activity += "   |   Both tiles";
                target = nullptr;
            }
        } else if (context.document.Selection().size() > 1) {
            activity = LandscapeScope::Tile(land) && LandscapeScope::Tile(other) ? "Editing both tiles" :
                std::to_string(context.document.Selection().size()) + " selected";
            target = nullptr;
        } else if (target && target->planet) {
            activity = "Planet terrain";
        } else if (target && tool.active == EditorToolSession::Transform)
            activity = ui.gizmoMode == GizmoMode::Translate ? "Move" :
                       ui.gizmoMode == GizmoMode::Rotate ? "Rotate" : "Scale";
        if (planet && viewport.camera.InOrbit() && !tool.roadDirty && !tool.waterDirty) {
            activity = "Right-drag to orbit    Double-click ground to visit";
            target = nullptr;
        }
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
