#include "AssetBrowserPanel.h"
#include "planet/PlanetGeography.h"
#include "UIAssetEditor.h"
#include "../authoring/AuthoringDocument.h"
#include "AnimationTimeline.h"
#include "AuthoringJSON.h"
#include "ComponentEditors.h"
#include "EditorApplication.h"
#include "EditorContext.h"
#include "EditorAutomation.h"
#include "EngineHost.h"
#include "InteractivePlay.h"
#include "ModAuthoring.h"
#include "ModelCook.h"
#include "PerformanceProfiler.h"
#include "Prefab.h"
#include "RetargetPanel.h"
#include "RuntimeWorld.h"
#include "RoadJunction.h"
#include "SceneSerialization.h"
#include "SceneSession.h"
#include "ScreenshotWriter.h"
#include "ScriptTools.h"
#include "SpriteSheetEditor.h"
#include "TerrainV2Editor.h"
#include "TilemapEditor.h"
#include "UtilityAIEditor.h"
#include "WorldStreaming.h"
#include "imgui.h"
#include "imgui_internal.h"
#include <SDL2/SDL.h>
#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <memory>
#include <string>
#include <thread>
#include <unordered_set>
#include <vector>

namespace fs = std::filesystem;
void EditorAutomation::ViewportPointer(glm::vec2 pixel, int buttonState, const char *panel) {
    WarpPoint(pixel, panel);
    const auto native = NativePoint(pixel, panel);
    SDL_Event event{};
    event.type = SDL_MOUSEMOTION;
    event.motion.windowID = SDL_GetWindowID(native.window);
    event.motion.x = native.position.x;
    event.motion.y = native.position.y;
    SDL_PushEvent(&event);
    if (buttonState >= 0) {
        event = SDL_Event{};
        event.type = buttonState ? SDL_MOUSEBUTTONDOWN : SDL_MOUSEBUTTONUP;
        event.button.windowID = SDL_GetWindowID(native.window);
        event.button.button = SDL_BUTTON_LEFT;
        event.button.state = buttonState ? SDL_PRESSED : SDL_RELEASED;
        event.button.x = native.position.x;
        event.button.y = native.position.y;
        SDL_PushEvent(&event);
    }
}

void EditorAutomation::RunWorkspaceChecks() {
    auto &io = ImGui::GetIO();
    const std::string prefix = autotest;
    if (navigationAutotest && autotestFrame < 10) {
        const auto &v = app.m_shell.views.Scene();
        std::fprintf(
            stderr,
            "[editor navigation input] frame=%d mouse=%.1f,%.1f rect=%.1f,%.1f %.1f,%.1f hover=%d focus=%d middle=%d gesture=%d captured=%d text=%d\n",
            autotestFrame, io.MousePos.x, io.MousePos.y, v.bounds.position.x, v.bounds.position.y,
            v.bounds.size.x, v.bounds.size.y, v.hovered, v.focused, io.MouseDown[ImGuiMouseButton_Middle],
            int(app.m_sceneViewport.gesture.Active()), window.IsMouseCaptured(), io.WantTextInput);
    }
    if (pickingAutotest) {
        // A private authored fixture supplies two tiny children under
        // a rotated/scaled parent. Events use the real SDL/ImGui path.
        const auto wheel = [&](float steps) {
            SDL_Event event{};
            event.type = SDL_MOUSEWHEEL;
            event.wheel.windowID = SDL_GetWindowID(SceneWindow());
            event.wheel.y = static_cast<int>(steps);
#if SDL_VERSION_ATLEAST(2, 0, 18)
            event.wheel.preciseY = steps;
#endif
            SDL_PushEvent(&event);
        };
        const auto childPixel = [&](SceneObjectId id) {
            Scene flat;
            std::string error;
            if (!FlattenHierarchy(app.m_document.GetScene(), flat, error) || !flat.Find(id))
                return glm::vec2(-1);
            const auto &view = app.m_panels.workspace.viewport;
            const auto clip = app.m_sceneViewport.camera.ProjectionMatrix(view.size.x / view.size.y) *
                              app.m_sceneViewport.camera.ViewMatrix() *
                              glm::vec4(flat.Find(id)->transform.position, 1);
            return glm::vec2(view.position.x + (clip.x / clip.w + 1) * .5f * view.size.x,
                             view.position.y + (1 - clip.y / clip.w) * .5f * view.size.y);
        };
        if (autotestFrame == 1) {
            navigationFocus(true);
            navigationMotion(0, 0);
            dollyStartPosition = app.m_sceneViewport.camera.Position();
            dollyStartDistance = app.m_sceneViewport.camera.FocusDistance();
            dollyAnchor = dollyStartPosition + app.m_sceneViewport.camera.Forward() * dollyStartDistance;
        } else if (autotestFrame == 2)
            wheel(1);
        else if (autotestFrame == 3) {
            navigationCheck(std::abs(app.m_sceneViewport.camera.FocusDistance() - dollyStartDistance * .8f) <
                                    1e-4f &&
                                glm::length(app.m_sceneViewport.camera.Position() +
                                            app.m_sceneViewport.camera.Forward() *
                                                app.m_sceneViewport.camera.FocusDistance() -
                                            dollyAnchor) < 1e-4f,
                            "SDL wheel zooms toward fixed focus in central viewport");
            wheel(-1);
        } else if (autotestFrame == 4) {
            navigationCheck(glm::length(app.m_sceneViewport.camera.Position() - dollyStartPosition) < 1e-4f,
                            "SDL inverse wheel restores camera position");
            ViewportPointer({30, 150});
        } else if (autotestFrame == 5)
            wheel(2);
        else if (autotestFrame == 6) {
            navigationCheck(glm::length(app.m_sceneViewport.camera.Position() - dollyStartPosition) < 1e-4f,
                            "SDL wheel over hierarchy does not move scene camera");
            app.m_document.Select(kInvalidSceneObjectId);
            ViewportPointer(childPixel(9001), 1);
        } else if (autotestFrame == 7)
            ViewportPointer(childPixel(9001), 0);
        else if (autotestFrame == 8) {
            navigationCheck(app.m_document.Selected() == 9001,
                            "SDL viewport selects tiny nested box above large floor");
            screenshot(prefix + ".nested.png");
            app.m_document.Select(kInvalidSceneObjectId);
            ViewportPointer(childPixel(9002));
        } else if (autotestFrame == 9)
            ViewportPointer(childPixel(9002), 1);
        else if (autotestFrame == 10)
            ViewportPointer(childPixel(9002), 0);
        else if (autotestFrame == 11) {
            navigationCheck(app.m_document.Selected() == 9002,
                            "SDL viewport selects second child independently of parent proxy");
            std::string actual;
            SaveSceneToString(app.m_document.GetScene(), actual);
            navigationCheck(actual == autotestBaseline && !app.m_document.EditInProgress(),
                            "wheel and selection preserve authored scene and Undo state");
        } else if (autotestFrame == 140)
            navigationCheck(app.m_panels.mode == EditorMode::Play && app.m_playSession.world &&
                                app.m_playSession.world->CountLifecycle().physicsBodies >= 14,
                            "ordinary Play instantiates the real authored lab bodies");
        else if (autotestFrame == 150)
            navigationCheck(app.m_panels.mode == EditorMode::Edit && !window.IsMouseCaptured(),
                            "Play/Stop restores uncaptured editor after wheel and picking");
    }
    if (polishAutotest) {
        // This counter has already advanced after rendering. Queue
        // Escape for the frame after the dialog's pending check.
        if (autotestFrame == 13)
            screenshot(prefix + ".unsaved.png");
        if (autotestFrame == 14 || autotestFrame == 145)
            io.AddKeyEvent(ImGuiKey_Escape, true);
        if (autotestFrame == 15 || autotestFrame == 146)
            io.AddKeyEvent(ImGuiKey_Escape, false);
        if (autotestFrame == 13)
            SDL_SetWindowSize(window.NativeWindow(), 960, 640);
        if (autotestFrame == 15)
            screenshot(prefix + ".resized.png");
        if (autotestFrame == 16) {
            SDL_SetWindowSize(window.NativeWindow(), initialWindowWidth, initialWindowHeight);
        }
        if (autotestFrame == 143) {
            SDL_Event event{};
            event.type = SDL_QUIT;
            SDL_PushEvent(&event);
        }
        if (autotestFrame == 146)
            screenshot(prefix + ".restored.png");
    }
    // M71 input evidence goes through SDL -> ImGui -> FrameEditMode,
    // using the ordinary scene camera and unchanged authored scene.
    if (navigationAutotest) {
        if (autotestFrame == 1) {
            navigationFocus(true);
            navigationMotion(0, 0);
        } else if (autotestFrame == 2) {
            navigationStartPosition = app.m_sceneViewport.camera.Position();
            navigationStartFocus = app.m_panels.cameraFocus;
            navigationStartForward = app.m_sceneViewport.camera.Forward();
            const float scale = 2.0f * app.m_sceneViewport.camera.FocusDistance() *
                                std::tan(glm::radians(30.0f)) / app.m_panels.workspace.viewport.size.y;
            navigationExpectedPosition =
                navigationStartPosition + scale * (-app.m_sceneViewport.camera.Right() * 80.0f -
                                                   app.m_sceneViewport.camera.Up() * 40.0f);
            navigationButton(true);
        } else if (autotestFrame == 3) {
            navigationCheck(app.m_sceneViewport.gesture.Active() == EditorCameraGesture::Pan &&
                                window.IsMouseCaptured(),
                            "SDL middle press captures only viewport camera");
            navigationMotion(80, -40);
        } else if (autotestFrame == 4) {
            navigationCheck(
                glm::length(app.m_sceneViewport.camera.Position() - navigationExpectedPosition) < 2e-4f &&
                    glm::length(app.m_panels.cameraFocus - navigationStartFocus -
                                (app.m_sceneViewport.camera.Position() - navigationStartPosition)) < 2e-4f &&
                    glm::length(app.m_sceneViewport.camera.Forward() - navigationStartForward) < 1e-6f,
                "SDL drag translates camera and placement focus equally in view plane");
            std::string afterPan;
            SaveSceneToString(app.m_document.GetScene(), afterPan);
            navigationCheck(afterPan == autotestBaseline && !app.m_document.EditInProgress() &&
                                !app.m_sceneViewport.drag.Active(),
                            "pan preserves authored objects and gizmo undo state");
            navigationButton(false);
        } else if (autotestFrame == 5) {
            navigationCheck(app.m_sceneViewport.gesture.Active() == EditorCameraGesture::None &&
                                !window.IsMouseCaptured(),
                            "SDL middle release frees capture");
        } else if (autotestFrame == 6) {
            navigationButton(true);
        } else if (autotestFrame == 7) {
            navigationCheck(app.m_sceneViewport.gesture.Active() == EditorCameraGesture::Pan,
                            "fresh middle press restarts pan");
            navigationFocus(false);
        } else if (autotestFrame == 8) {
            navigationCheck(app.m_sceneViewport.gesture.Active() == EditorCameraGesture::None &&
                                !window.IsMouseCaptured(),
                            "SDL window focus loss cancels and releases capture");
            navigationFocus(true);
        } else if (autotestFrame == 9) {
            navigationCheck(app.m_sceneViewport.gesture.Active() == EditorCameraGesture::None &&
                                !window.IsMouseCaptured(),
                            "SDL focus regain cannot resume the old drag");
            navigationButton(false);
        } else if (autotestFrame == 11 && !app.m_document.GetScene().Objects().empty()) {
            const auto &object = app.m_document.GetScene().Objects().front();
            app.m_document.Select(object.id);
            dollyAnchor = object.transform.position;
            app.m_sceneViewport.camera.LookAt(dollyAnchor, 12);
            navigationStartPosition = app.m_sceneViewport.camera.Position();
            navigationMotion(0, 0);
        } else if (autotestFrame == 12) {
            navigationButton(true, true);
        } else if (autotestFrame == 13) {
            navigationCheck(window.IsMouseCaptured() &&
                            glm::distance(app.m_sceneViewport.camera.Position(), navigationStartPosition) < .001f,
                            "right press captures without jumping");
            navigationMotion(90, 30);
        } else if (autotestFrame == 14) {
            const auto &camera = app.m_sceneViewport.camera;
            navigationCheck(glm::distance(camera.Position(), navigationStartPosition) > .1f &&
                            glm::distance(camera.Focus(), dollyAnchor) < .001f,
                            "right drag orbits framed selection");
            navigationButton(false, true);
        } else if (autotestFrame == 15) {
            std::string scene;
            SaveSceneToString(app.m_document.GetScene(), scene);
            navigationCheck(!window.IsMouseCaptured() && scene == autotestBaseline &&
                            !app.m_document.EditInProgress(), "orbit releases without edits");
        } else if (autotestFrame == 17) {
            navigationMotion(0, 0);
        } else if (autotestFrame == 18) {
            navigationButton(true);
        } else if (autotestFrame == 19) {
            navigationCheck(app.m_sceneViewport.gesture.Active() == EditorCameraGesture::Pan,
                            "pan active before ordinary Play request");
        } else if (autotestFrame == 21) {
            // Native Play can still be compiling. Capture must end immediately.
            navigationCheck((app.m_panels.mode == EditorMode::Play || app.m_playSession.Preparing()) &&
                                app.m_sceneViewport.gesture.Active() == EditorCameraGesture::None,
                            "ordinary Play retires editor pan ownership");
            navigationButton(false);
        } else if (autotestFrame == 140) {
            navigationCheck(app.m_panels.mode == EditorMode::Play && app.m_playSession.world &&
                                app.m_sceneViewport.gesture.Active() == EditorCameraGesture::None,
                            "running Play has no editor gesture");
        } else if (autotestFrame == 150) {
            navigationCheck(app.m_panels.mode == EditorMode::Edit && !window.IsMouseCaptured() &&
                                app.m_sceneViewport.gesture.Active() == EditorCameraGesture::None,
                            "ordinary Stop returns an uncaptured scene camera");
        }
    }
}

void EditorAutomation::RunCommandCheck(const char *route) {
    // The desktop harness supplies an isolated writable fixture and a requested drawable.
    const bool menu = std::string(route) == "menu";
    const int width = std::getenv("JUDAS_EDITOR_AUTOTEST_1080") ? 1920 : 1280;
    const int height = width == 1920 ? 1080 : 720;
    if (autotestFrame == 1) {
        SDL_SetWindowBordered(window.NativeWindow(), SDL_FALSE);
        SDL_SetWindowSize(window.NativeWindow(), width, height);
        if (width == 1920)
            SDL_SetWindowFullscreen(window.NativeWindow(), SDL_WINDOW_FULLSCREEN_DESKTOP);
    }
    if (autotestFrame == 11) {
        std::fprintf(stderr, "[drawable] %dx%d\n", window.Width(), window.Height());
        navigationCheck(window.Width() == width && window.Height() == height, "requested drawable");
    }
    auto &io = ImGui::GetIO();
    auto &doc = app.m_document;
    auto &ui = app.m_panels;
    const int frame = autotestFrame;
    auto chord = [&](int at, ImGuiKey key, bool shift = false) {
        if (frame != at && frame != at + 1) return;
        io.AddKeyEvent(ImGuiMod_Ctrl, frame == at);
        if (shift) io.AddKeyEvent(ImGuiMod_Shift, frame == at);
        io.AddKeyEvent(key, frame == at);
    };
    // Interrupt the ordinary connected-terrain workflow after Redo, before Save.
    // Exercise Stillwater's R binding twice and let the driver compare actual
    // ray hits on each restart with the same document after reopening it.
    if (std::getenv("JUDAS_EDITOR_AUTOTEST_RESTART") &&
        frame == (std::string(route) == "terrain-block" ? 188 : 86)) {
        auto *bar = ImGui::FindWindowByName("##workspaceToolbar");
        auto &session = app.m_playSession;
        if (!bar || ++playFrame > 1200) {
            navigationCheck(false, "restart workflow stalled");
            app.m_quit = true;
            return;
        }
        if (playFrame == 1) {
            navigationCheck(doc.IsDirty(), "Play starts from unsaved revisions");
            SaveSceneToString(doc.GetScene(), workspaceOriginal);
            ImGui::ActivateItemByID(bar->GetID("Play"));
        } else if (session.world && session.play) {
            const auto tick = session.play->FixedStepsSinceReset();
            if (autotestBaseline.empty() || playCycle == 0)
                autotestBaseline = session.world->BaselineFingerprint();
            window.SetTestInputMode(true);
            window.QueueTestPhysical("key:R", 0.f);
            if (tick >= 12 && playFrame >= 6) {
                navigationCheck(session.world->BaselineFingerprint() == autotestBaseline,
                                "restart retains authored baseline");
                screenshot(std::string(autotest) + ".restart" + std::to_string(playCycle) + ".png");
                if (++playCycle <= 2) {
                    window.QueueTestPhysical("key:R", 1.f);
                    playFrame = 2;
                } else {
                    window.SetTestInputMode(false);
                    ImGui::ActivateItemByID(bar->GetID("Stop"));
                }
            }
        } else if (playCycle >= 3) {
            std::string after;
            SaveSceneToString(doc.GetScene(), after);
            navigationCheck(doc.IsDirty() && after == workspaceOriginal, "Stop retains unsaved revisions");
            return;
        }
        --autotestFrame;
        return;
    }
    auto draftPanel = [](const char *name) -> ImGuiWindow * {
        for (auto *window : ImGui::GetCurrentContext()->Windows)
            if (window->Active && std::string(window->Name).find(name) != std::string::npos)
                return window;
        return nullptr;
    };
    auto desktopClose = [&] {
        SDL_Event event{};
        event.type = SDL_WINDOWEVENT;
        event.window.windowID = SDL_GetWindowID(window.NativeWindow());
        event.window.event = SDL_WINDOWEVENT_CLOSE;
        SDL_PushEvent(&event);
    };
    auto choose = [&](const char *name, const char *button) {
        auto *dialog = ImGui::FindWindowByName(name);
        const bool active = dialog && dialog->Active && !dialog->IDStack.empty() && !app.m_quit;
        navigationCheck(active, name);
        if (active) ImGui::ActivateItemByID(dialog->GetID(button));
    };
    if (std::string(route) == "hierarchy") {
        const auto key = [&](int at, ImGuiKey k) {
            if (frame == at || frame == at + 1) io.AddKeyEvent(k, frame == at);
        };
        const auto find = [&](const char *name) -> const SceneObject * {
            for (const auto &object : doc.GetScene().Objects())
                if (object.name == name) return &object;
            return nullptr;
        };
        const auto *player = find("Third-person player");
        const auto *lamp = find("Spot light");
        const auto *camera = find("Render camera");
        const auto child = [&](int at, const char *query, const char *label) {
            if (frame == at) {
                auto *panel = ImGui::FindWindowByName("Hierarchy");
                const bool ready = panel && player && doc.Selected() == player->id;
                navigationCheck(ready, "child command targets the selected player");
                if (ready) {
                    const int id = static_cast<int>(player->id);
                    ImGui::ActivateItemByID(ImHashStr("Add child", 0, ImHashData(&id, sizeof(id), panel->ID)));
                }
            }
            if (frame == at + 5) io.AddInputCharactersUTF8(query);
            if (frame == at + 9) {
                auto &popups = ImGui::GetCurrentContext()->OpenPopupStack;
                auto *popup = popups.empty() ? nullptr : popups.back().Window;
                navigationCheck(popup && popup->Active, "child menu open");
                if (popup) ImGui::ActivateItemByID(popup->GetID(label));
            }
        };
        chord(12, ImGuiKey_P, true);
        if (frame == 16) io.AddInputCharactersUTF8("tps");
        key(18, ImGuiKey_Enter);
        key(23, ImGuiKey_F);
        if (frame == 26)
            navigationCheck(player && player->characterMotor && player->render && !player->scripts.empty() &&
                                doc.GetScene().Objects().size() == 14, "starter retains the existing single root");
        child(28, "spot light", "Spot light");
        if (frame == 44) {
            navigationCheck(lamp && player && lamp->parent == player->id && doc.Selected() == lamp->id,
                            "first real child selected");
            choose("Inspector", "###selectParent");
        }
        child(50, "render camera", "Render camera");
        if (frame == 67) {
            navigationCheck(camera && player && camera->renderCamera && camera->parent == player->id &&
                            doc.Selected() == camera->id && doc.GetScene().Objects().size() == 16,
                            "two children under the same character");
            screenshot(std::string(autotest) + ".camera.png");
        }
        // Search the actual rail. Children need not contain any of the search text.
        if (frame == 70) choose("Hierarchy", "##hierarchySearch");
        if (frame == 74) io.AddInputCharactersUTF8("THIRD-PERSON");
        const auto click = [&](int at, int index, float x) {
            if (frame < at || frame > at + 2) return;
            auto *list = draftPanel("Hierarchy/list");
            if (!list) { navigationCheck(false, "tree list visible"); return; }
            const float pitch = std::floor(std::max(ImGui::GetTextLineHeightWithSpacing(),
                                                    23.f * io.FontGlobalScale) + ImGui::GetStyle().ItemSpacing.y);
            ViewportPointer({list->DC.CursorStartPos.x + x, list->DC.CursorStartPos.y + pitch * (index + .4f)},
                            frame == at ? -1 : frame == at + 1, "Hierarchy");
        };
        click(80, 0, 8);
        if (frame == 85)
            navigationCheck(ui.hierarchySearch == "THIRD-PERSON" && player && camera &&
                            ui.collapsedSearchParents.count(player->id) && doc.Selected() == camera->id,
                            "folding a filtered branch keeps selection");
        click(90, 0, 8);
        click(97, 1, 85);
        if (frame == 103) {
            navigationCheck(lamp && lamp->light && doc.Selected() == lamp->id && ui.inspectorOwner == lamp->id,
                            "pointer picked authored light in matching branch");
            screenshot(std::string(autotest) + ".child.png");
            if (auto *properties = draftPanel("Inspector component properties"))
                ImGui::ActivateItemByID(properties->GetID("Enabled##light"));
        }
        if (frame == 108)
            navigationCheck(lamp && !lamp->light->enabled && player && player->characterMotor &&
                                camera && camera->renderCamera, "only the child's light switched off");
        chord(110, ImGuiKey_Z);
        if (frame == 114)
            navigationCheck(lamp && lamp->light->enabled && camera && doc.CanRedo(), "child edit undoes independently");
        chord(116, ImGuiKey_Y);
        chord(121, ImGuiKey_S);
        if (frame == 128) {
            navigationCheck(lamp && !lamp->light->enabled && !doc.IsDirty() && player && camera &&
                                lamp->parent == player->id && camera->parent == player->id,
                            "both children and edited light saved");
            app.m_quit = true;
        }
        return;
    }
    if (std::string(route) == "selection") {
        // Pick the first and last of three steps in the visible hierarchy.
        // The ordinary Shift selection route must decide which objects to edit.
        const auto row = [&](int at, int index) {
            if (frame < at || frame > at + 2) return;
            auto *list = draftPanel("Hierarchy/list");
            if (!list) {
                navigationCheck(false, "visible hierarchy rows");
                return;
            }
            const float gap = ImGui::GetStyle().ItemSpacing.y;
            const float pitch = std::floor(std::max(ImGui::GetTextLineHeightWithSpacing(),
                                                    23.f * ImGui::GetIO().FontGlobalScale) + gap);
            ViewportPointer({list->DC.CursorStartPos.x + 50, list->DC.CursorStartPos.y + pitch * (index + .4f)},
                            frame == at ? -1 : frame == at + 1, "Hierarchy");
        };
        row(13, 4);
        if (frame == 17) {
            navigationCheck(doc.Selected() == 5, "picked first step");
            io.AddKeyEvent(ImGuiMod_Shift, true);
        }
        row(19, 6);
        if (frame == 22) {
            io.AddKeyEvent(ImGuiMod_Shift, false);
            const auto &view = app.m_shell.views.Scene().bounds;
            ViewportPointer(view.position + view.size * .5f);
        }
        if (frame == 23 || frame == 24) io.AddKeyEvent(ImGuiKey_F, frame == 23);
        auto yPositions = [&](float offset) {
            const float heights[] = {.11f,.33f,.55f};
            for (int i = 0; i < 3; ++i) {
                auto *step = doc.GetScene().Find(5 + i);
                if (!step || glm::distance(step->transform.position,
                    glm::vec3(float(i + 3), heights[i] + offset, -3.f)) > .00001f) return false;
            }
            return true;
        };
        if (frame == 25) {
            navigationCheck(doc.Selection().size() == 3 && doc.IsSelected(5) && doc.IsSelected(6) &&
                            doc.IsSelected(7) && yPositions(0) && !doc.IsDirty(), "three steps selected without edits");
            screenshot(std::string(autotest) + ".selection.png");
        }
        if (frame == 27) choose("Inspector", "###axis01");
        if (frame >= 48 && frame <= 50) {
            auto *inspector = ImGui::FindWindowByName("Inspector");
            if (inspector) {
                const auto origin = inspector->DC.CursorStartPos;
                const auto width = inspector->WorkRect.GetWidth();
                ViewportPointer({origin.x + width * .61f, origin.y + 53.f}, frame == 48 ? -1 : frame == 49, "Inspector");
            }
        }
        if (frame == 31 || frame == 54) {
            auto &popups = ImGui::GetCurrentContext()->OpenPopupStack;
            const bool active = !popups.empty() && popups.back().Window && ui.axisDraft.mixed;
            navigationCheck(active && ui.axisDraft.axis == 1 &&
                            ui.axisDraft.field == EditorDocument::LocalField::Position, "mixed Y editor");
            if (active) ImGui::ActivateItemByID(popups.back().Window->GetID("Offset each"));
        }
        if (frame == 36 || frame == 59) io.AddInputCharactersUTF8("0.25");
        if (frame == 39) screenshot(std::string(autotest) + ".offset.png");
        if (frame == 41 || frame == 42) io.AddKeyEvent(ImGuiKey_Escape, frame == 41);
        if (frame == 47) navigationCheck(yPositions(0) && !doc.CanUndo() &&
            ImGui::GetCurrentContext()->OpenPopupStack.empty(), "cancel offset without mutation");
        if (frame == 62 || frame == 63) io.AddKeyEvent(ImGuiKey_Enter, frame == 62);
        if (frame == 67) navigationCheck(yPositions(.25f) && doc.CanUndo(), "offset retained step spacing");
        chord(69, ImGuiKey_Z);
        if (frame == 73) navigationCheck(yPositions(0) && !doc.CanUndo() && doc.CanRedo(), "single undo for selection");
        chord(75, ImGuiKey_Z, true);
        chord(80, ImGuiKey_S);
        if (frame == 88) {
            navigationCheck(yPositions(.25f) && !doc.IsDirty(), "save offset selection");
            app.m_quit = true;
        }
        return;
    }
    if (std::string(route) == "properties") {
        // Enter through the normal creation palette. Do not open the desired
        // component in the harness: its common field must already be reachable.
        const char *queries[] = {"point light", "render camera", "audio emitter", "static box"};
        const char *shots[] = {"light", "camera", "audio", "box"};
        const char *fields[] = {"Enabled##light", "Enabled", "Loop", "Render component visible"};
        for (int n = 0; n < 4; ++n) {
            const int at = 12 + n * 40;
            chord(at, ImGuiKey_P, true);
            if (frame == at+4) io.AddInputCharactersUTF8(queries[n]);
            if (frame == at+6 || frame == at+7) io.AddKeyEvent(ImGuiKey_Enter, frame == at+6);
            if (frame < at+11 || frame > at+37) continue;
            const auto *object = doc.SelectedObject();
            const auto value = [&] {
                if (!object) return -1;
                if (n == 0 && object->light) return int(object->light->enabled);
                if (n == 1 && object->renderCamera) return int(object->renderCamera->enabled);
                if (n == 2 && object->audioEmitter) return int(object->audioEmitter->loop);
                if (n == 3 && object->render && object->render->shape == SceneShape::Box) return int(object->render->visible);
                return -1;
            };
            static int initial = -1;
            if (frame == at+13) {
                initial = value();
                navigationCheck(initial >= 0, queries[n]);
                screenshot(std::string(autotest) + "." + shots[n] + ".png");
            }
            if (frame == at+15)
                if (auto *panel = draftPanel("Inspector component properties"))
                    ImGui::ActivateItemByID(panel->GetID(fields[n]));
            if (frame == at+19) navigationCheck(value() == 1 - initial, fields[n]);
            chord(at+20, ImGuiKey_Z);
            if (frame == at+24) navigationCheck(value() == initial, "undo only selected property");
            chord(at+25, ImGuiKey_Z, true);
            if (frame == at+29) navigationCheck(value() == 1 - initial, "redo selected property");
            chord(at+30, ImGuiKey_Z);
            chord(at+33, ImGuiKey_Z);
            if (frame == at+37) {
                navigationCheck(!doc.IsDirty() && !doc.CanUndo(), "undo creation returns to clean scene");
                if (n == 3) app.m_quit = true;
            }
        }
        return;
    }
    if (std::string(route) == "gravity") {
        chord(12, ImGuiKey_P, true);
        if(frame==16)io.AddInputCharactersUTF8("faithful");
        if(frame==18||frame==19)io.AddKeyEvent(ImGuiKey_Enter,frame==18);
        if(frame==25){
            const auto* region=doc.SelectedObject();
            navigationCheck(region&&region->gravity&&region->gravity->kind==SceneGravityKind::Uniform&&
                            region->gravity->regionShape==SceneRegionShape::Box,"gravity palette creates uniform box");
            doc.Select(13);
        }
        if(frame==28)ui.revealComponent="Gravity selection";
        if(frame==30)ui.inspectorTask="Gravity selection";
        if(frame==35||frame==42){
            auto* panel=draftPanel("Inspector component properties");
            if(panel)ImGui::ActivateItemByID(panel->GetID(frame==35?"Earth down":"Zero gravity"));
        }
        auto isY=[&](float y){
            const auto* player=doc.GetScene().Find(13);
            return player&&player->gravitySelection&&player->gravitySelection->acceleration==glm::vec3(0,y,0);
        };
        if(frame==40)navigationCheck(isY(-9.81f),"world down preset");
        if(frame==47)navigationCheck(isY(0),"zero preset");
        chord(49,ImGuiKey_Z);
        if(frame==54)navigationCheck(isY(-9.81f),"undo one gravity override");
        chord(56,ImGuiKey_Y);
        chord(62,ImGuiKey_S);
        if(frame==70){
            navigationCheck(isY(0)&&!doc.IsDirty(),"gravity redo and save");
            app.m_quit=true;
        }
        return;
    }
    if (std::string(route) == "material") {
        const auto key = [&](int at, ImGuiKey k) {
            if (frame == at || frame == at + 1) io.AddKeyEvent(k, frame == at);
        };
        const char *id = "645922cf48b76adb741eeb1d889d5885"; // Renderer V2 finish_03
        chord(12, ImGuiKey_P, true);
        if (frame == 16) io.AddInputCharactersUTF8("static box");
        key(18, ImGuiKey_Enter);
        const auto *selected = doc.SelectedObject();
        const auto *render = selected && selected->render ? &*selected->render : nullptr;
        auto *panel = draftPanel("Inspector component properties");
        if (frame == 26 || frame == 38) {
            navigationCheck(panel && render && render->shape == SceneShape::Box && render->materials.empty(),
                            "box has no phantom material slot");
            if (panel) ImGui::ActivateItemByID(panel->GetID("Shared material"));
        }
        key(32, ImGuiKey_Escape);
        if (frame == 44) {
            auto &stack = ImGui::GetCurrentContext()->OpenPopupStack;
            auto *popup = stack.empty() ? nullptr : stack.back().Window;
            navigationCheck(popup && render && render->materials.empty(), "choosing a material starts read only");
            screenshot(std::string(autotest) + ".picker.png");
            if (popup) ImGui::ActivateItemByID(ImHashStr("finish_03.judasmat", 0, popup->GetID(id)));
        }
        auto bound = [&] { return render && render->materials.size() == 1 && render->materials[0].asset == id; };
        if (frame == 51) navigationCheck(bound(), "assign directly on box");
        chord(52, ImGuiKey_Z);
        if (frame == 56)
            navigationCheck(render && render->materials.empty() && doc.CanRedo(), "one undo restores empty bindings");
        chord(58, ImGuiKey_Y);
        chord(64, ImGuiKey_S);
        if (frame == 76) {
            navigationCheck(bound() && !doc.IsDirty(), "material redo and save");
            screenshot(std::string(autotest) + ".bound.png");
        }
        if (frame == 79) app.m_quit = true;
        return;
    }
    if (std::string(route) == "find-settings") {
        const auto key = [&](int at, ImGuiKey k) {
            if (frame == at || frame == at + 1) io.AddKeyEvent(k, frame == at);
        };
        chord(12, ImGuiKey_P, true);
        if (frame == 16) io.AddInputCharactersUTF8("point light");
        key(18, ImGuiKey_Enter);
        if (frame == 25) choose("Inspector", "##jumpCard");
        if (frame == 30) io.AddInputCharactersUTF8("make it collide");
        key(33, ImGuiKey_Enter);
        const auto *object = doc.SelectedObject();
        if (frame == 38) {
            auto &popups = ImGui::GetCurrentContext()->OpenPopupStack;
            auto *popup = popups.empty() ? nullptr : popups.back().Window;
            navigationCheck(object && object->light && !object->body && popup, "search cannot attach a collider");
            screenshot(std::string(autotest) + ".suggest.png");
            if (popup) ImGui::ActivateItemByID(popup->GetID("Add Physics body###Body"));
        }
        if (frame == 44) {
            navigationCheck(object && object->body && object->light, "explicit add attaches one body");
            choose("Inspector", "##jumpCard");
        }
        if (frame == 49) io.AddInputCharactersUTF8("collision shape");
        if (frame == 53) screenshot(std::string(autotest) + ".existing.png");
        key(55, ImGuiKey_Enter);
        if (frame == 60) {
            navigationCheck(ui.inspectorTask == "Body", "search opens the existing body");
            screenshot(std::string(autotest) + ".physics.png");
        }
        chord(62, ImGuiKey_Z);
        if (frame == 66)
            navigationCheck(object && !object->body && object->light && ui.inspectorTask.empty(), "undo returns to light");
        chord(68, ImGuiKey_Z);
        if (frame == 73) {
            navigationCheck(!doc.IsDirty() && !doc.CanUndo(), "search and focus added no history");
            app.m_quit = true;
        }
        return;
    }
    if (std::string(route) == "player-settings") {
        chord(12, ImGuiKey_P, true);
        if (frame == 16) io.AddInputCharactersUTF8("tps");
        auto key = [&](int at, ImGuiKey k) {
            if (frame == at || frame == at+1) io.AddKeyEvent(k, frame == at);
        };
        key(18, ImGuiKey_Enter);
        auto *properties = draftPanel("Inspector component properties");
        const auto *player = doc.SelectedObject();
        const auto values = player && !player->scripts.empty() ? player->scripts.front().properties : std::string{};
        if (frame == 26) {
            navigationCheck(properties && player && player->characterMotor, "player created via palette");
            autotestBaseline = values;
            if (properties) ImGui::ActivateItemByID(ImGui::FindWindowByName("Inspector")->GetID("Movement"));
        }
        if (frame == 36 && properties) {
            navigationCheck(ui.inspectorTask == "Scripts" && values == autotestBaseline, "focused movement without mutation");
            const int slot = 0;
            const auto seed = ImHashData(&slot,sizeof(slot),properties->ID);
            ImGui::ActivateItemByID(ImHashStr("speed",0,seed));
        }
        chord(40, ImGuiKey_A);
        if (frame == 43) io.AddInputCharactersUTF8("7");
        if (frame == 45) io.AddInputCharactersUTF8(".5");
        if (frame == 48) screenshot(std::string(autotest) + ".movement.png");
        key(49, ImGuiKey_Enter);
        if (frame == 54) navigationCheck(values.find("7.5") != std::string::npos, "speed entered");
        chord(55, ImGuiKey_Z);
        if (frame == 59) navigationCheck(player && player->characterMotor && values == autotestBaseline && doc.CanRedo(),
                                         "one undo restores speed and retains player");
        chord(60, ImGuiKey_Y);
        chord(65, ImGuiKey_S);
        if (frame == 71) {
            navigationCheck(!doc.IsDirty() && values.find("7.5") != std::string::npos, "player redo and save");
            if (properties) {
                const int slot = 0;
                ImGui::ActivateItemByID(ImHashStr("speed", 0, ImHashData(&slot, sizeof(slot), properties->ID)));
            }
        }
        chord(75, ImGuiKey_A);
        if (frame == 78) io.AddInputCharactersUTF8("12");
        key(82, ImGuiKey_Escape);
        if (frame == 86)
            navigationCheck(ui.inspectorTask == "Scripts" && !doc.IsDirty() &&
                            values.find("7.5") != std::string::npos, "Escape cancels only the field");
        key(88, ImGuiKey_Escape);
        if (frame == 92) {
            navigationCheck(ui.inspectorTask.empty() && !doc.IsDirty(), "second Escape returns to all properties");
            choose("Inspector", "##jumpCard");
        }
        if (frame == 97) io.AddInputCharactersUTF8("change jump speed");
        if (frame == 101) screenshot(std::string(autotest) + ".jump.png");
        key(103, ImGuiKey_Enter);
        if (frame == 108) {
            navigationCheck(ui.inspectorTask == "Scripts" && !doc.IsDirty() && values.find("7.5") != std::string::npos,
                            "finding jump speed preserves the player's values");
            app.m_quit = true;
        }
        return;
    }
    if (std::string(route) == "neighbour" || std::string(route) == "neighbour-reopen") {
        const bool alongX = std::string(std::getenv("JUDAS_GRAPHICS") ? std::getenv("JUDAS_GRAPHICS") : "") != "vulkan";
        const bool positive = width == 1280;
        const auto offset = (positive ? 48.f : -48.f) * (alongX ? glm::vec3(1,0,0) : glm::vec3(0,0,1));
        const char *side = alongX ? (positive ? "East (+X)" : "West (-X)") :
                                    (positive ? "South (+Z)" : "North (-Z)");
        auto tiles = [&] {
            unsigned n = 0;
            for (const auto &o : doc.GetScene().Objects()) if (o.landscape) ++n;
            return n;
        };
        auto &terrain = app.m_terrain;
        const char *direction = alongX ? (positive ? "east" : "west") : (positive ? "south" : "north");
        const auto pairLabel = std::string("Edit both tiles  /  ") + direction;
        if (frame == 12) {
            doc.Select(1);
            app.m_sceneViewport.camera.LookAt(offset * .5f, 78);
        }
        if (std::string(route) == "neighbour-reopen") {
            const unsigned expected = width == 1920 ? 3 : 2;
            static std::vector<std::string> originalTiles;
            auto sources = [&] {
                std::vector<std::string> assets;
                for (const auto &object : doc.GetScene().Objects())
                    if (object.landscape) assets.push_back(object.landscape->asset);
                return assets;
            };
            if (frame == 21) {
                originalTiles = sources();
                navigationCheck(tiles() == expected && !doc.IsDirty(), "reopened both saved tiles");
                screenshot(std::string(autotest) + ".reopen.png");
            }
            if (frame == 25 || frame == 26) io.AddKeyEvent(ImGuiKey_F5, frame == 25);
            if (frame == 170) {
                navigationCheck(ui.mode == EditorMode::Play && app.m_playSession.world, "Play after reopening tiles");
                screenshot(std::string(autotest) + ".play.png");
            }
            if (frame == 173 || frame == 174) io.AddKeyEvent(ImGuiKey_F5, frame == 173);
            if (frame == 182) {
                navigationCheck(ui.mode == EditorMode::Edit && tiles() == expected, "Stop retains both tiles");
                doc.Select(1);
            }
            auto &viewport = app.m_sceneViewport;
            const auto &road = viewport.road;
            auto button = [&](int at, const char *label) {
                if (frame != at) return;
                auto *panel = draftPanel("Road draft");
                navigationCheck(panel != nullptr, label);
                if (panel) ImGui::ActivateItemByID(panel->GetID(label));
            };
            if (frame == 186 || frame == 190) {
                auto *panel = frame == 186 ? draftPanel("Inspector component properties") : ImGui::FindWindowByName("Inspector");
                if (panel) ImGui::ActivateItemByID(ImHashStr(frame == 186 ? pairLabel.c_str() : "Draw road",
                                                             0, panel->GetID("Landscape tools")));
            }
            button(194, "T-junction");
            if (frame == 198 || frame == 200 || frame == 202) {
                const auto &v = ui.workspace.viewport;
                ViewportPointer(v.position + v.size * .5f, frame == 198 ? -1 : int(frame == 200));
            }
            if (frame == 205) {
                navigationCheck(road.points.size() == 2 && road.gradeNeighbour && !road.gradeOnApply &&
                                !doc.IsDirty() && !viewport.sketch.faces.empty(), "one placement previews a tee without grading");
                screenshot(std::string(autotest)+".tee.png");
            }
            chord(206, ImGuiKey_Z);
            if (frame == 210) navigationCheck(road.points.empty() && !doc.IsDirty(), "one undo removes both junction handles");
            chord(212, ImGuiKey_Y);
            button(217, "Grade both tiles");
            button(222, "Apply & grade");
            auto applied = [&](const char *label) {
                const auto *o = doc.GetScene().Find(road.object);
                return o && o->render && o->body && o->body->shape == SceneShape::TriangleMesh &&
                       o->render->meshAsset == road.mesh && o->name == label && !ui.session.roadDirty;
            };
            if (frame == 227) {
                const auto graded = sources();
                navigationCheck(applied("T-junction") && !road.gradeOnApply && doc.IsDirty() &&
                                originalTiles.size() == expected && graded.size() == expected &&
                                graded[0] != originalTiles[0] && graded[1] != originalTiles[1] &&
                                (expected == 2 || graded[2] == originalTiles[2]), "paired tee applied with collider");
            }
            button(229, "Crossroads");
            button(234, "Grade both tiles");
            button(239, "Apply & grade");
            if (frame == 244) {
                const auto crossed = sources();
                navigationCheck(applied("Crossroads") && !road.gradeOnApply && crossed.size() == expected &&
                                (expected == 2 || (originalTiles.size() == expected && crossed[2] == originalTiles[2])),
                                "crossroads replaces the tee");
                screenshot(std::string(autotest)+".crossroads.png");
            }
            chord(246, ImGuiKey_Z);
            if (frame == 251) navigationCheck(applied("T-junction") && road.layout == 1, "undo restores tee and Inspector");
            chord(253, ImGuiKey_Y);
            if (frame == 258) navigationCheck(applied("Crossroads") && road.layout == 2, "redo restores crossroads and Inspector");
            button(260, "Roundabout");
            button(265, "Discard draft");
            if (frame == 270) {
                const auto *kept = doc.SelectedObject();
                navigationCheck(!ui.showRoadSpline && !ui.session.roadDirty && road.points.empty(), "discard clears tool and history");
                navigationCheck(!ui.showRoadSpline && !ui.session.roadDirty && kept && kept->name == "Crossroads" &&
                                kept->body && kept->body->shape == SceneShape::TriangleMesh,
                                "discard closes draft and keeps applied roads");
            }
            chord(272, ImGuiKey_Z);
            chord(277, ImGuiKey_Z);
            if (frame == 282) {
                navigationCheck(!doc.IsDirty() && tiles() == expected && !ui.session.roadDirty && sources() == originalTiles,
                                "two undos restore both original landscapes");
                app.m_quit = true;
            }
            return;
        }
        auto *properties = draftPanel("Inspector component properties");
        if ((frame == 17 || frame == 53) && properties)
            ImGui::ActivateItemByID(ImHashStr("Add neighbouring tile...", 0, properties->GetID("Landscape tools")));
        if ((frame == 21 || frame == 57) && properties)
            ImGui::ActivateItemByID(ImHashStr(side, 0, properties->GetID("Landscape tools")));
        if (frame == 20) screenshot(std::string(autotest) + ".extend.png");
        if (frame == 25 && terrain && terrain->Busy()) {
            --autotestFrame; // Wait for actual asset publication, bounded by the desktop test timeout.
            return;
        }
        if (frame == 28) {
            const auto *next = doc.SelectedObject();
            navigationCheck(tiles() == 2 && next && next->landscape && next->transform.position == offset &&
                            !ui.showTerrain && !ui.showWorldBuilding && ui.session.active == EditorToolSession::Select,
                            "neighbour selected at the shared edge without taking input");
        }
        if (frame == 48) screenshot(std::string(autotest) + ".tiles.png");
        chord(32, ImGuiKey_Z);
        if (frame == 37)
            navigationCheck(tiles() == 1 && !doc.IsDirty() && doc.CanRedo(), "one undo removes the new tile");
        chord(39, ImGuiKey_Z, true);
        if (frame == 45)
            navigationCheck(tiles() == 2 && doc.IsDirty(), "redo restores the second tile");
        chord(46, ImGuiKey_S);
        if (frame == 50) doc.Select(1);
        if (frame == 60) {
            navigationCheck(terrain && !terrain->Busy() && properties && tiles() == 2 && !doc.IsDirty(),
                            "occupied side refused without a new edit");
            screenshot(std::string(autotest) + ".occupied.png");
            if (properties) ImGui::ActivateItemByID(ImHashStr("Cancel extension", 0, properties->GetID("Landscape tools")));
        }
        if (frame == 65 || frame == 67 || frame == 69) {
            if (auto *inspector = ImGui::FindWindowByName("Inspector"))
                ViewportPointer({inspector->DC.CursorStartPos.x + 38, inspector->DC.CursorStartPos.y + 13},
                                frame == 65 ? -1 : int(frame == 67), "Inspector");
        }
        chord(74, ImGuiKey_A);
        if (frame == 77) io.AddInputCharactersUTF8("Ridge");
        if (frame == 80 || frame == 81) io.AddKeyEvent(ImGuiKey_Enter, frame == 80);
        if (frame == 84)
            navigationCheck(doc.SelectedObject() && doc.SelectedObject()->name == "Ridge" && doc.IsDirty(),
                            "rename the selected landscape from its title");
        chord(86, ImGuiKey_Z);
        if (frame == 91) {
            navigationCheck(doc.SelectedObject() && doc.SelectedObject()->name != "Ridge" &&
                            !doc.IsDirty() && tiles() == 2, "one undo restores the full title only");
        }
        auto &viewport = app.m_sceneViewport;
        if (frame == 94 && properties) {
            ImGui::ActivateItemByID(ImHashStr(pairLabel.c_str(), 0, properties->GetID("Landscape tools")));
        }
        if (frame == 99 || frame == 115) {
            auto *inspector = ImGui::FindWindowByName("Inspector");
            navigationCheck(inspector && doc.Selection().size() == 2 && doc.Selected() == 1,
                            "both tiles remain selected");
            if (inspector) ImGui::ActivateItemByID(ImHashStr(frame == 99 ? "Draw road" : "Draw river",
                                                             0, inspector->GetID("Landscape tools")));
        }
        if (frame == 108) {
            navigationCheck(viewport.road.landscape == 1 && viewport.road.gradeNeighbour != 0 &&
                            viewport.road.points.empty() && !doc.IsDirty() && ui.session.active == EditorToolSession::Route, "paired road target without grading");
            screenshot(std::string(autotest) + ".paired-road.png");
        }
        if (frame == 110)
            ImGui::ActivateItemByID(ImGui::FindWindowByName("Inspector")->GetID("Back to selection"));
        if (frame == 137) {
            navigationCheck(viewport.lake.terrain == 1 && viewport.lake.second == viewport.road.gradeNeighbour &&
                            viewport.lake.second != 0 && viewport.lake.points.empty() && !doc.IsDirty() &&
                            viewport.lake.shape == LakeBrush::Draft::River && ui.session.active == EditorToolSession::Body,
                            "paired river target without cutting");
            screenshot(std::string(autotest) + ".paired-river.png");
            app.m_quit = true;
        }
        return;
    }

    const bool textured = std::string(route) == "planet-texture";
    const bool globePaint = textured || std::string(route) == "planet-paint";
    const bool smoothing = std::string(route) == "planet-smooth";
    if (smoothing || globePaint || std::string(route) == "planet-stamp" || std::string(route) == "planet-stroke") {
        const bool stroke = smoothing || globePaint || std::string(route) == "planet-stroke";
        auto &viewport = app.m_sceneViewport;
        if (frame == 12) {
            doc.Select(3);
            viewport.camera.SetPose({},180.f,-65.f);
            viewport.camera.LookAt(glm::vec3(0),44);
        }
        auto heightRevision = [&] {
            auto geo=doc.GetScene().Find(3)->planet->geography;
            std::string digest;
            if(geo)for(unsigned f=0;f<6;++f)digest+=geo->GroundRevision({f,0,0,0});
            return digest;
        };
        // Multiple strokes now share the same pages. Compare actual ground
        // revisions across undo/redo, including the unchanged paint control.
        if(frame==50)workspaceOriginal=heightRevision();
        auto count = [&] {
            const auto tag=heightRevision();
            if(tag.empty())return 0;
            if(tag==workspaceOriginal)return 1;
            if(frame==129 && smoothing)autotestBaseline=tag;
            return smoothing && tag==autotestBaseline ? 2 : -1;
        };
        // Finish the persistent brush before colour and texture witnesses.
        // Its yellow preview ring is drawn right across the sampled row.
        if(frame==78 || (stroke && frame==155)) {
            auto *panel=ImGui::FindWindowByName("Inspector");
            if(panel)ImGui::ActivateItemByID(panel->GetID("Finish sculpting"));
        }
        if(frame==90 || (stroke && frame==165))
            navigationCheck(ui.session.active==EditorToolSession::Select,"finish persistent planet brush");
        if (frame == 20 || frame == 32) {
            auto *panel = ImGui::FindWindowByName("Inspector");
            if (panel) ImGui::ActivateItemByID(panel->GetID("Sculpt across planet"));
        }
        if (frame == 24 || frame == 25) io.AddKeyEvent(ImGuiKey_Escape,frame==24);
        if (frame == 30) navigationCheck(ui.session.active != EditorToolSession::PlanetStamp &&
                                         !doc.IsDirty() && !count(),"cancel planet stamp");
        const auto &v = ui.workspace.viewport;
        const auto centre = v.position+v.size*.5f;
        auto drag = [&](int start) {
            int i = frame-start;
            if (i>=0 && i<=6)
                ViewportPointer(centre+glm::vec2((std::clamp(i,1,5)-3)*v.size.y*(globePaint && start>=118 ? .135f : .016f),0),
                                i==1 ? 1 : i==6 ? 0 : -1);
        };
        if (stroke) drag(41);
        else if (frame == 36 || frame == 42 || frame == 44)
            ViewportPointer(centre,frame==36?-1:int(frame==42));
        if (frame == 40) {
            navigationCheck(ui.session.active==EditorToolSession::PlanetStamp,"planet tool active");
            screenshot(std::string(autotest)+".preview.png");
        }
        if (frame == 50) {
            std::fprintf(stderr,"[planet stamp] %s\n",ui.status.c_str());
            navigationCheck(doc.IsDirty() && count()==1,"one geographic stamp");
        }
        chord(52,ImGuiKey_Z);
        if (frame == 59) navigationCheck(!doc.IsDirty() && !count(),"undo geographic stamp");
        chord(61,ImGuiKey_Y);
        if (frame == 68) navigationCheck(doc.IsDirty() && count()==1,"redo geographic stamp");
        chord(70,ImGuiKey_S);
        if (frame==100) {
            navigationCheck(!doc.IsDirty() && count()==1,"saved geographic stamp");
            screenshot(std::string(autotest)+".applied.png");
        }
        if (stroke) {
            if (frame==101)
                navigationCheck(doc.GetScene().Find(3)->planet->geography && doc.GetScene().Find(3)->planet->geography->GroundPages()>1,"drag rasterized across pages");
            if (frame==109) {
                auto *panel = ImGui::FindWindowByName("Inspector");
                if (panel && !panel->StateStorage.GetInt(panel->GetID("Planet brushes")))
                    ImGui::ActivateItemByID(panel->GetID("Planet brushes"));
            }
            if ((frame==106 && ui.session.active!=EditorToolSession::PlanetStamp) || frame==111) {
                auto *panel = ImGui::FindWindowByName("Inspector");
                if (panel) ImGui::ActivateItemByID(panel->GetID(frame==106 ? "Sculpt across planet" : smoothing ? "Smooth" : globePaint ? "Paint globe" : "Paint terrain"));
            }
            if (frame==116) navigationCheck(ui.session.stampLayer==(smoothing ? -2 : globePaint ? 5 : 1),"brush selected");
            if (textured) {
                if (frame==114) {
                    auto *panel=ImGui::FindWindowByName("Inspector");
                    if (panel) ImGui::ActivateItemByID(panel->GetID("Layer texture"));
                }
                if (frame==117) {
                    auto *popup=ImGui::FindWindowByName("##Combo_00");
                    if (popup) ImGui::ActivateItemByID(popup->GetID("###globe-8a220000000000000000000000000007"));
                }
                if (frame==121)
                    navigationCheck(ui.session.stampTexture=="8a220000000000000000000000000007" &&
                                    !doc.IsDirty(),"select texture without changing scene");
            }
            drag(textured ? 121 : 118);
            if (smoothing) {
                if (frame==129) navigationCheck(doc.IsDirty() && count()==2,"smooth stroke");
                chord(131,ImGuiKey_Z);
                if (frame==138) navigationCheck(!doc.IsDirty() && count()==1,"undo smooth");
                chord(140,ImGuiKey_Y);
                if (frame==147) navigationCheck(doc.IsDirty() && count()==2,"redo smooth");
                chord(150,ImGuiKey_S);
                if (frame==172) navigationCheck(!doc.IsDirty() && count()==2,"saved planet stroke");
                if (frame==178) app.m_quit=true;
                return;
            }
            const bool expectPaint = globePaint || doc.GetScene().Find(10)!=nullptr;
            auto painted = [&] { return size_t(PlanetGeography::Painted(*doc.GetScene().Find(3)->planet)); };
            if (frame==129) {
                std::fprintf(stderr,"[planet paint] %s\n",ui.status.c_str());
                navigationCheck(doc.IsDirty()==expectPaint && count()==1 && painted()==size_t(globePaint),"paint respects terrain ownership");
            }
            if (expectPaint) {
                chord(131,ImGuiKey_Z);
                if (frame==138) navigationCheck(!doc.IsDirty() && count()==1 && !painted() && doc.GetScene().Find(3)->planet->paintTextures[1].empty(),"undo layer stroke");
                chord(140,ImGuiKey_Y);
                if (frame==147) navigationCheck(doc.IsDirty() && count()==1 && painted()==size_t(globePaint),"redo layer stroke");
                chord(150,ImGuiKey_S);
            }
            if (frame==172) {
                navigationCheck(!doc.IsDirty() && count()==1,"saved planet stroke");
                screenshot(std::string(autotest)+".layer.png");
            }
            if (frame==178) app.m_quit=true;
        } else if (frame==106) app.m_quit=true;
        return;
    }
    if (std::string(route) == "water-relocate") {
        if (frame == 16) {
            EditorRequests requests;
            auto ctx=app.Context(requests);
            LakeBrush::Draft d, loaded;
            std::string error;
            bool ok=LakeBrush::Load(d,ctx,error,53);
            const auto stale=d;
            for(auto& p:d.points)p+=glm::vec2(32,32);
            d.depth=2;
            ok=ok && LakeBrush::Apply(d,ctx,error) && LakeBrush::Load(loaded,ctx,error,53) &&
               loaded.points==d.points && loaded.water==d.water && loaded.depth==2;
            navigationCheck(ok,"relocated water");
            if(ok){
                auto prior=stale;
                navigationCheck(!LakeBrush::Apply(prior,ctx,error) && !LakeBrush::Load(loaded,ctx,error,50),
                                "released bed and refused stale draft");
                doc.Undo();
                navigationCheck(!doc.IsDirty() && LakeBrush::Load(loaded,ctx,error,50) &&
                                loaded.points==stale.points,"undo entire relocation");
                doc.Redo();
                navigationCheck(LakeBrush::Load(loaded,ctx,error,53) && loaded.points==d.points,"redo relocation");
            }
            std::fprintf(stderr,"[water relocation] %s\n",error.c_str());
        }
        chord(22,ImGuiKey_S);
        if(frame==38)app.m_quit=true;
        return;
    }
    if (std::string(route) == "atlas-wheel") { RunPlanetViewCheck(); return; }
    if (std::string(route) == "atlas-create" || std::string(route) == "atlas-reopen") {
        RunPlanetBuildCheck(std::string(route) == "atlas-reopen");
        return;
    }
    if (std::string(route)=="harbour" || std::string(route)=="corner" || std::string(route)=="ridge" || std::string(route)=="atlas" || std::string(route)=="atlas-focus" || std::string(route)=="ocean" || std::string(route)=="basin" || std::string(route)=="tunnel") { RunHarbourCheck();return; }
    const bool site=std::string(route).find("site-")==0;
    const bool roadStrip = std::string(route) == "site-strip" || std::string(route) == "terrain-strip";
    const bool roadTee = std::string(route)=="site-tee" || std::string(route) == "terrain-tee";
    const bool roadJoin = std::string(route) == "terrain-join";
    const bool roadBlock = roadJoin || roadStrip || roadTee || std::string(route)=="site-cross" || std::string(route) == "terrain-cross";
    const bool releaseRiver = std::string(route) == "terrain-release";
    const bool planetRiver = std::string(route) == "site-gridriver";
    const bool riverBlock = planetRiver || releaseRiver || std::string(route) == "site-river" || std::string(route) == "terrain-river";
    const bool windPond = std::string(route) == "terrain-wind";
    const bool swash = std::string(route)=="terrain-surf";
    const bool gridPond = std::string(route) == "site-gridpond" || windPond || std::string(route) == "terrain-gridpond";
    const bool waterBlock = swash || gridPond || riverBlock || std::string(route)=="site-pond" || std::string(route) == "terrain-pond";
    if (waterBlock || roadBlock || std::string(route) == "world-inspector") {
        static std::map<SceneObjectId,std::string> originalSite;
        if(site && frame==12){
            originalSite.clear();
            for(const auto& o:doc.GetScene().Objects())if(o.landscape)originalSite[o.id]=o.landscape->asset;
        }
        auto &viewport = app.m_sceneViewport;
        auto activate = [&](int at, const char *panel, const char *button) {
            if (frame != at) return;
            auto *w = draftPanel(panel);
            navigationCheck(w != nullptr, button);
            if (w) ImGui::ActivateItemByID(w->GetID(button));
        };
        auto place = [&](int at, float x, float z) {
            if (frame != at && frame != at+2 && frame != at+4) return;
            const auto &v = ui.workspace.viewport;
            const auto clip = viewport.camera.ProjectionMatrix(v.size.x/v.size.y) *
                              viewport.camera.ViewMatrix() * glm::vec4(x,0,z,1);
            ViewportPointer(v.position + v.size * glm::vec2(1 + clip.x/clip.w, 1 - clip.y/clip.w) * .5f,
                            frame == at ? -1 : int(frame == at+2));
        };
        if (frame == 12) {
            doc.Select(site ? 10 : (roadBlock || waterBlock) ? 50 : 1);
            if (roadBlock || waterBlock) viewport.camera.SetPose({}, 180.f, -87.f);
            if(roadJoin)viewport.camera.LookAt({-5,0,-16},90);
            else viewport.camera.LookAt(glm::vec3(0), 48);
        }
        if (frame == 16) screenshot(std::string(autotest) + ".terrain.png");
        if (frame == 18 || (!roadBlock && !waterBlock && frame == 60)) {
            auto *panel = draftPanel("Inspector component properties");
            navigationCheck(panel != nullptr, "selected landscape tools");
            if (panel) ImGui::ActivateItemByID(ImHashStr(frame == 18 && !waterBlock ? "Draw road" : "Draw water",
                                                         0, panel->GetID("Landscape tools")));
        }
        if (waterBlock) {
            auto &d = viewport.lake;
            if (gridPond) activate(25,"Water draft","Advanced");
            if (windPond) activate(28,"Water draft","Wind from weather");
            if (riverBlock) activate(25,"Water draft","River");
            if (releaseRiver || planetRiver) activate(27,"Water draft","Advanced");
            if (releaseRiver) activate(29,"Water draft","Headwater release");
            if (swash) {
                activate(24,"Water draft","Coast");
                activate(27,"Water draft","Advanced");
                activate(30,"Water draft","Allow wave run-up");
                place(35,-16,10);
                place(44,16,10);
            } else if (riverBlock) {
                place(32,planetRiver?2:0,planetRiver?10:17);
                place(40,0,planetRiver?-10:-17);
            } else {
                place(30,-10,-13);
                place(37,site && gridPond?12:10,-13);
                place(44,site && gridPond?12:10,13);
                place(51,-10,13);
            }
            auto count = [&] {
                unsigned n = 0;
                for (const auto &o : doc.GetScene().Objects())
                    if (o.landscape && o.landscape->asset != (site?originalSite[o.id]:"9ee34b6e47363c25384e6c54c60fdb58")) ++n;
                return n;
            };
            if (frame == 57) {
                navigationCheck(!doc.IsDirty() && !count() && !d.second && d.terrain == (site?10:50) &&
                                d.points.size() == (riverBlock || swash ? 2 : 4) && !d.edgeGuide.outside &&
                                (!swash || (d.shape==LakeBrush::Draft::Coastline && d.runup==2*d.cell)) &&
                                d.Release()==releaseRiver && d.windResponse==(windPond?1.f:0.f), "automatic water preview");
                screenshot(std::string(autotest)+".preview.png");
            }
            activate(61,"Water draft","Apply");
            if (frame == 68) {
                std::fprintf(stderr,"[water] %s %u beds %zu points\n",d.message.c_str(),count(),d.points.size());
                navigationCheck(count()==4 && doc.IsDirty() && d.water && doc.GetScene().Find(d.water) &&
                                bool(doc.GetScene().Find(d.water)->fluidVolume)==(swash || gridPond || releaseRiver || planetRiver), "water on four beds");
            }
            chord(70,ImGuiKey_Z);
            if (frame == 76) navigationCheck(!doc.IsDirty() && !count(), "undo all water beds");
            chord(79,ImGuiKey_Y);
            if (frame == 85) navigationCheck(doc.IsDirty() && count()==4, "redo all water beds");
            chord(88,ImGuiKey_S);
            if (frame == 102) {
                navigationCheck(!doc.IsDirty() && count()==4, "saved connected terrain");
                screenshot(std::string(autotest)+".applied.png");
            }
            if (site && (planetRiver || gridPond)) {
                // Re-enter from the planet or another patch, not the water
                // component the Apply action left selected.
                static SceneObjectId savedWater;
                if (frame == 105) {
                    savedWater=d.water;
                    ImGui::ActivateItemByID(ImGui::FindWindowByName("Inspector")->GetID("Back to selection"));
                }
                if (frame == 109) doc.Select(planetRiver ? 13 : 3);
                if (frame == 114) {
                    auto *panel = planetRiver ? draftPanel("Inspector component properties") : ImGui::FindWindowByName("Inspector");
                    navigationCheck(panel != nullptr, "planetary water entry");
                    if (panel) ImGui::ActivateItemByID(planetRiver ?
                        ImHashStr("Draw water",0,panel->GetID("Landscape tools")) : panel->GetID("Draw water"));
                }
                if (frame == 120)
                    navigationCheck(ui.showLakeBrush && !ui.session.waterDirty && savedWater && d.water==savedWater &&
                                    d.mode==LakeBrush::Draft::Mode::Advanced && d.points.size()==(planetRiver ? 2 : 4),
                                    "reopen planetary water from ground");
                activate(123,"Water draft","Basic");
                activate(129,"Water draft","Apply");
                auto live=[&](bool grid) {
                    const auto *owner=doc.GetScene().Find(savedWater);
                    return owner && owner->fluidVolume.has_value()==grid && owner->basicWater.has_value()!=grid &&
                           !ui.session.waterDirty && d.water==savedWater && (d.mode==LakeBrush::Draft::Mode::Advanced)==grid;
                };
                if (frame == 136) navigationCheck(doc.IsDirty() && live(false),"planetary grid to Basic");
                chord(138,ImGuiKey_Z);
                if (frame == 144) navigationCheck(!doc.IsDirty() && live(true),"undo planetary mode");
                chord(146,ImGuiKey_Y);
                if (frame == 152) navigationCheck(doc.IsDirty() && live(false),"redo planetary mode");
                chord(154,ImGuiKey_Z);
                if (frame == 160) navigationCheck(!doc.IsDirty() && live(true),"restore saved planetary grid");
                if (frame == 163) app.m_quit = true;
            } else if (frame == 110) app.m_quit = true;
            return;
        }
        if (frame == 24) navigationCheck(ui.session.active == EditorToolSession::Route, "draw road immediately");
        if (roadBlock) {
            auto &r = viewport.road;
            auto revisions = [&] {
                unsigned count = 0;
                for (const auto &o : doc.GetScene().Objects())
                    if (o.landscape && o.landscape->asset != (site?originalSite[o.id]:"9ee34b6e47363c25384e6c54c60fdb58")) ++count;
                return count;
            };
            if(roadJoin){
                using namespace RoadSpline;
                auto button=[&](int at,const char *label){activate(at,"Road draft",label);};
                const auto newRoad="Start another road or junction";
                auto evidence=[&](const char* step){
                    std::fprintf(stderr,"[connection] %s owner=%llu points=%zu start=%llu end=%llu T=%llu grade=%u %s\n",
                                 step,r.object,r.points.size(),r.links[0].node,r.links[1].node,r.branch.owner,
                                 revisions(),r.message.c_str());
                    screenshot(std::string(autotest)+"."+step+".png");
                };
                auto count=[&]{
                    unsigned n=0;
                    for(const auto &o:doc.GetScene().Objects())
                        if(o.render && o.body && o.body->shape==SceneShape::TriangleMesh && o.name!="Ground")++n;
                    return n;
                };
                auto pointer=[&](float x,float z,int state){
                    auto v=ui.workspace.viewport;
                    const auto clip=viewport.camera.ProjectionMatrix(v.size.x/v.size.y) *
                                    viewport.camera.ViewMatrix()*glm::vec4(x,0,z,1);
                    ViewportPointer(v.position+v.size*glm::vec2(1+clip.x/clip.w,1-clip.y/clip.w)*.5f,state);
                };
                // Unmodified Workshop car. Draw a level through-road, then
                // point into the middle rather than picking a junction shape.
                button(26,"Follow landscape");
                place(30,-14,24);
                place(38,-14,-18);
                button(46,"Apply road");
                if(frame==50){
                    evidence("through");
                    navigationCheck(r.object && r.points.size()==2 && !revisions() && !r.followTerrain,"applied through-road");
                }
                button(52,newRoad);
                button(56,"Follow landscape");
                const bool reverse=width==1920;
                const unsigned joinEnd=reverse?0:1;
                place(60,reverse?-14:13,-2);
                if(frame==67)pointer(reverse?13:-11.25f,-2,-1);
                if(frame==70)evidence("hover");
                place(72,reverse?13:-11.25f,-2);
                if(frame==78){
                    evidence("split");
                    navigationCheck(r.branch.owner && !revisions() && r.points.size()==3 && count()==1,"T preview only");
                }
                chord(80,ImGuiKey_Z);
                if(frame==85)navigationCheck(r.branch.owner==(reverse?1100u:0u) && r.points.size()==1 &&
                    count()==1 && !revisions() && (reverse?std::abs(r.points.front().x+14)<.2f:
                    std::abs(r.points.front().x-13)<.2f),"undo T keeps the exact first anchor");
                chord(87,ImGuiKey_Y);
                button(94,"Grade ground under road");
                button(99,"Apply & grade");
                if(frame==103){
                    evidence("joined");
                    navigationCheck(r.links[joinEnd].layout==Tee && !r.branch.owner && count()==4 && revisions()==2,"split and grade both beds");
                }
                chord(105,ImGuiKey_Z);
                if(frame==110)navigationCheck(count()==1 && !revisions(),"undo restores unsplit road and both tiles");
                chord(112,ImGuiKey_Y);
                if(frame==118)navigationCheck(count()==4 && revisions()==2,"redo three approaches and junction");
                button(120,newRoad);
                button(124,"Follow landscape");
                place(129,-14,reverse?-18:-57);
                if(!reverse && std::getenv("JUDAS_TEST_DRAG_END")){
                    place(135,-14,-30);
                    if(frame==141)pointer(-14,-30,1);
                    if(frame==143)pointer(-14,-18,-1);
                    if(frame==145)pointer(-14,-18,0);
                }else{
                    if(frame==136)pointer(-14,reverse?-57:-18,-1);
                    if(frame==139)evidence("magnet");
                    place(141,-14,reverse?-57:-18);
                }
                button(148,"Grade ground under road");
                button(152,"Apply & grade");
                EditorRequests requests;
                auto ctx=app.Context(requests);
                auto pair=[&]{
                    Draft a,b;
                    if(!Load(a,ctx,r.object) || !a.links[joinEnd].node || a.links[joinEnd].layout ||
                       !Load(b,ctx,a.links[joinEnd].node) || a.links[joinEnd].port!=1 || b.links[1]!=EndLink{a.object,0,joinEnd})return false;
                    auto p=a.points[reverse?0:a.points.size()-1],q=b.points.back();
                    return glm::distance(p,q)<.0001f && glm::dot(glm::normalize(p-a.points[reverse?1:a.points.size()-2]),
                                                 glm::normalize(q-b.points[b.points.size()-2]))<-.99999f;
                };
                auto moved=[&]{return r.points.size()>=3 && r.points[reverse?0:r.points.size()-1].z<-20;};
                if(frame==158){
                    evidence("direct");
                    navigationCheck(pair() && count()==5,"reciprocal road ends and tangents");
                    auto invalid=r;
                    invalid.width+=1;
                    const auto baseline=doc.Generation();
                    std::string why;
                    navigationCheck(!Apply(invalid,ctx,why,true) && !why.empty() && pair() &&
                                    baseline==doc.Generation(),"incompatible join leaves scene and both beds alone");
                }
                button(160,"Draw road");
                if(frame==164)pointer(-14,-18,-1);
                if(frame==166)pointer(-14,-18,1);
                if(frame==169)pointer(-14,-21,-1);
                if(frame==172)pointer(-14,-21,0);
                button(178,"Grade ground under road");
                button(183,"Apply & grade");
                if(frame==188){
                    evidence("moved");
                    navigationCheck(pair() && moved() && !ui.session.roadDirty,"move both ends on Apply");
                }
                chord(191,ImGuiKey_Z);
                if(frame==196)navigationCheck(pair() && !moved(),"undo shared endpoint");
                chord(198,ImGuiKey_Y);
                button(205,"Draw road");
                place(210,-14,-21);
                button(217,"Disconnect selected end");
                button(222,"Apply road");
                if(frame==227){
                    evidence("detached");
                    Draft loose;
                    const auto mate=doc.GetScene().Find(1103);
                    navigationCheck(!pair() && !r.links[joinEnd].node && !ui.session.roadDirty && mate &&
                        Load(loose,ctx,mate->id) && !loose.links[1].node, "disconnect both applied ends");
                }
                chord(230,ImGuiKey_Z);
                if(frame==235)navigationCheck(pair() && moved(),"undo disconnect restores both");
                button(238,newRoad);
                button(242,"Follow landscape");
                place(246,-3,-26);
                place(253,14,-26);
                place(260,14,-46);
                place(267,-3,-46);
                place(274,-3,-26);
                if(frame==280){
                    evidence("loop");
                    navigationCheck(r.loop && r.points.size()==4,"close loop by first point");
                }
                button(282,"Open loop");
                place(287,-3,-26);
                if(frame==293)navigationCheck(r.extendStart && r.selected==0,"one click chooses the first end");
                if(width==1920)button(294,"Extend road from start");
                place(298,-9,-26);
                if(frame==304){
                    evidence("extend");
                    navigationCheck(!r.loop && r.points.size()==5 && r.points.front().x<-8,"extend chosen end");
                }
                chord(307,ImGuiKey_Z);
                button(313,"Close loop");
                button(316,"Grade ground under road");
                button(320,"Apply & grade");
                if(frame==325){
                    std::string why;
                    const auto exported=ExportGraph(ctx,why);
                    std::fprintf(stderr,"[connection] graph %s\n",why.c_str());
                    navigationCheck(r.object && r.loop && count()==6 && exported,"connected graph and closed road");
                }
                chord(327,ImGuiKey_S);
                if(frame==338){
                    evidence("saved");
                    navigationCheck(!doc.IsDirty() && !ui.session.roadDirty && count()==6 && revisions()==2,"saved road network");
                    app.m_quit=true;
                }
                return;
            }
            if (roadStrip) {
                place(30,-17,0);
                place(38,0,1);
                place(46,17,0);
            } else {
                activate(26,"Road draft",roadTee ? "T-junction" : "Crossroads");
                place(32,0,0);
            }
            if (frame == 54) {
                navigationCheck(r.landscape == (site?3:50) && !r.gradeNeighbour && doc.Selection().size() == 1 &&
                    r.points.size() == (roadStrip ? 3 : 2) && !doc.IsDirty() && !revisions() && !r.gradeOnApply,
                    "automatic road preview leaves terrain unchanged");
                screenshot(std::string(autotest)+".preview.png");
            }
            activate(56,"Road draft","Grade ground under road");
            activate(61,"Road draft","Apply & grade");
            const unsigned touched = site ? 4 : roadStrip ? 3 : 4;
            auto applied = [&] {
                const auto *o = doc.GetScene().Find(r.object);
                return o && o->body && o->body->shape == SceneShape::TriangleMesh &&
                       o->name == (roadStrip ? "Two-lane road" : roadTee ? "T-junction" : "Crossroads");
            };
            if (frame == 68) {
                std::fprintf(stderr,"[connected road] %s, %u revisions\n",r.message.c_str(),revisions());
                navigationCheck(applied() && revisions() == touched && doc.IsDirty(), "graded connected road collider");
            }
            chord(70,ImGuiKey_Z);
            if (frame == 76) navigationCheck(!doc.IsDirty() && !revisions() && !applied(), "undo road and all beds");
            chord(79,ImGuiKey_Y);
            if (frame == 85) navigationCheck(doc.IsDirty() && revisions() == touched && applied(), "redo road and all beds");
            chord(88,ImGuiKey_S);
            if (frame == 102) {
                navigationCheck(!doc.IsDirty() && revisions() == touched, "saved connected terrain");
                screenshot(std::string(autotest)+".applied.png");
            }
            if (frame == 110) app.m_quit = true;
            return;
        }
        place(30,-10,9);
        place(38,-10,-9);
        if (frame == 44) screenshot(std::string(autotest) + ".route.png");
        activate(44,"Road draft","Grade ground under road");
        activate(47,"Road draft","Apply & grade");
        if (frame == 52) {
            const auto *road = doc.SelectedObject();
            navigationCheck(road && road->render && road->body && road->body->shape == SceneShape::TriangleMesh &&
                            viewport.road.object && !ui.session.roadDirty, "applied drivable mesh");
            std::fprintf(stderr,"[route] %s\n",viewport.road.message.c_str());
            doc.Select(1);
        }
        if (frame == 54) ImGui::ActivateItemByID(ImGui::FindWindowByName("Inspector")->GetID("Back to selection"));
        if (frame == 66) navigationCheck(ui.session.active == EditorToolSession::Body, "draw water immediately");
        place(68,-1,-8);
        place(74,15,-8);
        place(80,15,8);
        place(86,-1,23.75f);
        if (frame == 92) {
            const auto &lake = viewport.lake;
            navigationCheck(lake.points.size() == 4 && !lake.water && lake.edgeGuide.outside &&
                            lake.edgeGuide.inset == 1 && viewport.sketch.water && viewport.sketch.warning,
                            "bank warning before applying pond");
            screenshot(std::string(autotest) + ".bank.png");
        }
        chord(92, ImGuiKey_Z);
        place(96,-1,8);
        if (frame == 102) {
            navigationCheck(viewport.lake.points.size() == 4 && !viewport.lake.edgeGuide.outside &&
                            !viewport.sketch.warning && !viewport.sketch.faces.empty(),
                            "corrected pond clears edge warning");
            screenshot(std::string(autotest) + ".pond.png");
        }
        activate(104,"Water draft","Apply");
        if (frame == 110) {
            const auto *water = doc.SelectedObject();
            navigationCheck(water && water->basicWater && water->basicWater->footprint.size()==4 &&
                            !ui.session.waterDirty, "applied pond with road");
            std::fprintf(stderr,"[pond] %s\n",viewport.lake.message.c_str());
            screenshot(std::string(autotest)+".combined.png");
        }
        chord(112,ImGuiKey_Z);
        if (frame == 117)
            navigationCheck(!doc.GetScene().Find(viewport.lake.water) && doc.GetScene().Find(viewport.road.object),
                            "undo pond keeps road");
        chord(118,ImGuiKey_Y);
        chord(124,ImGuiKey_S);
        if (frame == 130) {
            navigationCheck(doc.GetScene().Find(viewport.lake.water) && doc.GetScene().Find(viewport.road.object) &&
                            !doc.IsDirty(), "redo and save both");
            doc.Select(viewport.road.object);
            ImGui::ActivateItemByID(ImGui::FindWindowByName("Inspector")->GetID("Back to selection"));
        }
        // A user can return to Select after changing an applied road, then
        // undo the scene actions that created its owner before closing.
        activate(136, "Inspector component properties", "Edit road");
        activate(142, "Road draft", "Draw road");
        place(147, -8, -15);
        activate(154, "Road draft", "Pause drawing");
        chord(158, ImGuiKey_Z);
        chord(162, ImGuiKey_Z);
        if (frame == 166) {
            navigationCheck(viewport.road.object && !doc.GetScene().Find(viewport.road.object) &&
                            viewport.road.points.size() == 3 && ui.session.roadDirty, "removed road keeps edited points");
            ui.showInspector = false;
            desktopClose();
        }
        if (frame == 170) choose("Before closing", "Review road draft");
        activate(176, "Road draft", "Keep points as new draft");
        if (frame == 181) {
            navigationCheck(!viewport.road.object && viewport.road.points.size() == 3 &&
                            ui.session.roadDirty && doc.CanRedo(), "road recovery changes only the draft");
            app.m_quit = true;
        }
        return;
    }
    if (std::string(route) == "water-history") {
        chord(12, ImGuiKey_P, true);
        if (frame == 16) io.AddInputCharactersUTF8("shoreline");
        if (frame == 18 || frame == 19) io.AddKeyEvent(ImGuiKey_Enter, frame == 18);
        auto *panel = draftPanel("Water draft");
        if (frame == 24)
            navigationCheck(panel && ui.showLakeBrush && ui.session.active != EditorToolSession::Body,
                            "opening Water leaves selection alone");
        if (panel && (frame == 26 || frame == 28 || frame == 30))
            ViewportPointer({panel->DC.CursorStartPos.x+34, panel->DC.CursorStartPos.y+10},
                            frame == 26 ? -1 : int(frame == 28), "Inspector");
        auto &lake = app.m_sceneViewport.lake;
        const auto &v = ui.workspace.viewport;
        auto center = v.position + v.size * .5f;
        if (frame == 34 || frame == 36 || frame == 38)
            ViewportPointer(center, frame == 34 ? -1 : int(frame == 36));
        if (frame == 40) screenshot(std::string(autotest) + ".water.png");
        if (frame == 41) {
            navigationCheck(lake.points.size() == 1 && ui.session.waterDirty, "water point stays in draft");
        }
        chord(42, ImGuiKey_Z);
        if (frame == 46) navigationCheck(lake.points.empty() && !doc.IsDirty(), "water undo leaves scene clean");
        chord(47, ImGuiKey_Y);
        if (frame == 50) navigationStartPosition = app.m_sceneViewport.camera.Position();
        if (frame == 50 || frame == 51) io.AddKeyEvent(ImGuiKey_Escape, frame == 50);
        if (frame == 52 || frame == 53 || frame == 64 || frame == 65)
            io.AddKeyEvent(ImGuiKey_F5, frame == 52 || frame == 64);
        if (frame == 58 || frame == 69) {
            auto *modal = ImGui::FindWindowByName("Before Play");
            navigationCheck(modal && modal->Active, "Play offers draft review");
            if (modal) ImGui::ActivateItemByID(modal->GetID(frame == 58 ? "Cancel" : "Review pond draft"));
        }
        if (frame == 62)
            navigationCheck(!ui.showLakeBrush && ui.session.waterDirty && lake.points.size() == 1,
                            "cancel retains pond");
        if (frame == 74) {
            navigationCheck(ui.showLakeBrush && ui.session.reviewPlay && ui.session.active == EditorToolSession::Select &&
                lake.points.size() == 1 && !doc.IsDirty() &&
                glm::distance(navigationStartPosition,app.m_sceneViewport.camera.Position()) < .0001f &&
                !app.m_sceneViewport.gizmoLines.Lines().empty(), "review keeps selection mode");
            screenshot(std::string(autotest) + ".review.png");
            desktopClose();
        }
        if (frame == 78) choose("Before closing", "Cancel");
        if (frame == 82) {
            navigationCheck(lake.points.size() == 1 && ui.session.waterDirty && !app.m_quit,
                            "close cancellation keeps the pond");
            if (panel) ImGui::ActivateItemByID(panel->GetID("Discard draft"));
        }
        if (frame == 87) {
            navigationCheck(lake.points.empty() && !ui.session.waterDirty && !doc.IsDirty() &&
                ui.mode == EditorMode::Edit, "discard waits for explicit Play");
            app.m_quit = true;
        }
        if (frame == 58) {
            navigationCheck(lake.points.size() == 1 && !doc.IsDirty() && ui.mode == EditorMode::Edit &&
                ui.status.find("discard") != std::string::npos, "water redo guards Play");
        }
        return;
    }
    if (std::string(route) == "draft-history") {
        auto palette = [&](int at, const char *text) {
            chord(at, ImGuiKey_P, true);
            if (frame == at+4) io.AddInputCharactersUTF8(text);
            if (frame == at+6 || frame == at+7) io.AddKeyEvent(ImGuiKey_Enter, frame == at+6);
        };
        palette(12, "tps");
        palette(26, "kerb");
        const auto &road = app.m_sceneViewport.road;
        auto *panel = draftPanel("Road draft");
        if (frame == 24) screenshot(std::string(autotest) + ".player.png");
        if (frame == 38)
            navigationCheck(panel && ui.showRoadSpline && doc.CanUndo() && road.points.empty() &&
                            ui.session.active != EditorToolSession::Route, "open panel leaves drawing inactive");
        if (panel && (frame == 39 || frame == 41 || frame == 43))
            ViewportPointer({panel->DC.CursorStartPos.x+35, panel->DC.CursorStartPos.y+10},
                            frame == 39 ? -1 : int(frame == 41), "Inspector");
        chord(46, ImGuiKey_Z);
        if (frame == 50)
            navigationCheck(ui.session.active == EditorToolSession::Route && doc.CanUndo() && !doc.CanRedo(),
                            "empty road history protects scene");
        const auto &v = ui.workspace.viewport;
        const auto point = v.position + v.size * glm::vec2(.54f, .68f);
        if (frame == 51 || frame == 53 || frame == 55)
            ViewportPointer(point, frame == 51 ? -1 : int(frame == 53));
        if (frame == 59) {
            screenshot(std::string(autotest) + ".road.png");
            navigationCheck(road.points.size() == 1 && ui.session.roadDirty, "mouse authored one road point");
        }
        chord(60, ImGuiKey_Z);
        if (frame == 64) navigationCheck(road.points.empty() && !ui.session.roadDirty && doc.CanUndo(),
                                         "undo targets draft only");
        chord(65, ImGuiKey_Z, true);
        if (frame == 69) navigationCheck(road.points.size() == 1, "shift redo restores point");
        chord(70, ImGuiKey_Z);
        chord(74, ImGuiKey_Y);
        if (frame == 78) navigationCheck(road.points.size() == 1, "Y redo restores point");
        if (frame == 79 || frame == 80) io.AddKeyEvent(ImGuiKey_Escape, frame == 79);
        chord(83, ImGuiKey_S);
        if (frame == 87) {
            navigationCheck(!ui.showRoadSpline && ui.session.roadDirty && doc.IsDirty() &&
                            ui.status.find("discard") != std::string::npos, "hidden draft guards save");
            choose("Before saving the scene", "Cancel");
        }
        if (frame == 91) {
            ui.showInspector = false;
            desktopClose();
        }
        if (frame == 95) {
            screenshot(std::string(autotest) + ".quit.png");
            choose("Before closing", "Review road draft");
        }
        if (frame == 100) {
            navigationCheck(ui.showInspector && ui.showRoadSpline && panel && ui.session.roadDirty &&
                            ui.session.active == EditorToolSession::Select && road.points.size() == 1,
                            "close review restores the hidden Inspector without drawing");
            desktopClose();
        }
        if (frame == 104 || frame == 118) choose("Before closing", "Discard drafts and continue");
        if (frame == 108) choose("Unsaved scene", "Cancel");
        if (frame == 113) {
            navigationCheck(doc.IsDirty() && road.points.size() == 1 && ui.session.roadDirty &&
                            !app.m_projectWorkflow.documentActionPending && !app.m_quit,
                            "second cancel keeps scene and road");
            desktopClose();
        }
        if (frame == 122) choose("Unsaved scene", "Discard");
        if (frame == 126) {
            navigationCheck(false, "confirmed close must exit");
            app.m_quit = true;
        }
        return;
    }
    const bool block = std::string(route) == "terrain-block";
    const bool chain = std::string(route) == "terrain-chain";
    const bool mosaic = block || chain;
    if (mosaic || std::string(route) == "landscape-brush" || std::string(route) == "shift-flatten") {
        const bool flatten = std::string(route) == "shift-flatten";
        if (flatten && (frame == 51 || frame == 59)) io.AddKeyEvent(ImGuiMod_Shift, frame == 51);
        auto &terrain = app.m_terrain;
        if (frame == 62)
            navigationCheck(terrain && terrain->Flattening() == flatten, "stroke retains initial variant");
        const auto view = ui.workspace.viewport;
        const auto center = view.position + view.size * .5f;
        ImGuiWindow *properties = nullptr;
        for (auto *w : ImGui::GetCurrentContext()->Windows)
            if (w->Active && std::strstr(w->Name, "Inspector component properties"))
                properties = w;
        if (autotestFrame == 12) {
            for (const auto &o : doc.GetScene().Objects())
                if (o.landscape) {
                    doc.Select(o.id);
                    ui.revealComponent = "Landscape";
                    app.m_sceneViewport.camera.LookAt(mosaic ? glm::vec3(0,.3f,0) : o.transform.position, 24);
                    break;
                }
        }
        if (autotestFrame == 18 && properties)
            ImGui::ActivateItemByID(ImHashStr("Sculpt", 0, properties->GetID("Landscape tools")));
        if (autotestFrame == 50) {
            navigationCheck(terrain && terrain->Editing() && terrain->Preview() &&
                            !ui.showTerrain && !ui.showWorldBuilding, "inline sculpt with unobstructed Scene");
            ViewportPointer(center);
        }
        if (autotestFrame == 54) {
            screenshot(std::string(autotest) + ".brush.png");
            ViewportPointer(center, 1);
        }
        if (autotestFrame == 58) ViewportPointer(center + glm::vec2(48, 0));
        if (autotestFrame == 66) ViewportPointer(center, 0);
        if (autotestFrame == 90) {
            navigationCheck(terrain && !terrain->Busy() && !terrain->Guard(ui) && !ui.showTerrain &&
                            doc.SelectedObject() && doc.SelectedObject()->landscape && !doc.IsDirty(),
                            "Scene drag edits the landscape without opening a tool window");
        }
        chord(91, ImGuiKey_Z);
        if (frame == 120)
            navigationCheck(terrain && terrain->History().redo && !terrain->History().undo &&
                            !doc.CanUndo(), "one stroke undone without scene history");
        chord(121, ImGuiKey_Z, true);
        if (frame == 150) {
            navigationCheck(terrain && terrain->History().undo && !terrain->History().redo &&
                            !doc.CanUndo(), "terrain redo independent from scene history");
        }
        if (flatten && terrain) {
            if (frame == 62 || frame == 160 || frame == 208) {
                const auto &old = terrain->before.heights;
                const auto &now = terrain->source.heights;
                const bool raise = frame == 160;
                bool valid = terrain->gesture && old.size() == now.size() && old != now &&
                             terrain->strokeMode == (raise ? 0 : 2);
                const float target = terrain->brush.height;
                for (size_t i = 0; valid && i < now.size(); ++i) {
                    if (old[i] == now[i]) continue;
                    valid = raise ? now[i] > old[i] :
                            std::abs(now[i] - target) <= std::abs(old[i] - target) + .00001f;
                }
                navigationCheck(valid, raise ? "next normal stroke raises actual samples" :
                                frame == 62 ? "Shift flattens uneven ground" : "direct Flatten without Shift");
            }
            if (frame == 154 || frame == 202) ViewportPointer(center);
            if (frame == 156 || frame == 204) ViewportPointer(center, 1);
            if (frame == 162 || frame == 210) ViewportPointer(center, 0);
            if (frame == 190 && properties)
                ImGui::ActivateItemByID(ImHashStr("Tool", 0, properties->GetID("Landscape tools")));
            if (frame == 194) {
                auto &stack = ImGui::GetCurrentContext()->OpenPopupStack;
                if (!stack.empty() && stack.back().Window) {
                    const int index = 2;
                    const auto seed = ImHashData(&index, sizeof(index), stack.back().Window->ID);
                    ImGui::ActivateItemByID(ImHashStr("Flatten", 0, seed));
                }
            }
            if (frame == 238) {
                navigationCheck(terrain->undo.size() == 3 && !terrain->Busy(), "three strokes three transactions");
                navigationStartPosition = app.m_sceneViewport.camera.Position();
                dollyAnchor = app.m_sceneViewport.camera.Forward();
                io.AddKeyEvent(ImGuiMod_Shift, true);
            }
            if (frame == 241) navigationButton(true, true);
            if (frame == 244) navigationMotion(65, 20);
            if (frame == 247) {
                auto &camera = app.m_sceneViewport.camera;
                navigationCheck(window.IsMouseCaptured() && glm::distance(camera.Position(), navigationStartPosition) < .001f &&
                                glm::distance(camera.Forward(), dollyAnchor) > .001f, "Shift right drag looks in place");
                navigationButton(false, true);
                io.AddKeyEvent(ImGuiMod_Shift, false);
            }
            if (frame == 251)
                navigationCheck(!terrain->gesture && terrain->undo.size() == 3 && !doc.IsDirty() &&
                                !window.IsMouseCaptured(), "free look releases without sculpting");
        }
        if (mosaic) {
            auto changed = [&] {
                int count = 0;
                for (const auto &o : doc.GetScene().Objects())
                    if (o.landscape && o.landscape->asset != "9ee34b6e47363c25384e6c54c60fdb58") ++count;
                return count;
            };
            const int expected = block ? 4 : 2;
            if (frame == 152) {
                navigationCheck(doc.Selection().size() == 1 && terrain && terrain->paired &&
                    terrain->paired->tiles.size() == (block ? 4 : 6), "automatic connected preview");
                if (properties) ImGui::ActivateItemByID(ImHashStr("Apply terrain", 0, properties->GetID("Landscape tools")));
            }
            if (frame == 166) {
                navigationCheck(changed() == expected && doc.CanUndo(), "apply only touched owners");
                if (terrain) std::fprintf(stderr, "Brush status: %s %s\n", terrain->error.c_str(), ui.status.c_str());
            }
            chord(170, ImGuiKey_Z);
            if (frame == 177)
                navigationCheck(!changed() && doc.CanRedo(), "scene undo restores every owner");
            chord(180, ImGuiKey_Z, true);
            if (frame == 187)
                navigationCheck(changed() == expected && doc.IsDirty(), "scene redo restores all revisions");
            chord(190, ImGuiKey_S);
            if (frame == 210) {
                navigationCheck(!doc.IsDirty() && changed() == expected, "saved connected terrain");
                screenshot(std::string(autotest) + ".applied.png");
            }
            if (frame == 216) app.m_quit = true;
            return;
        }
        const int finish = flatten ? 254 : 150;
        if (frame == finish) io.AddKeyEvent(ImGuiKey_Escape, true);
        if (frame == finish + 2) {
            io.AddKeyEvent(ImGuiKey_Escape, false);
            navigationCheck(terrain && !terrain->Editing(), "Escape returns Scene picking");
            desktopClose();
        }
        if (frame == finish + 6) {
            screenshot(std::string(autotest) + ".landscape-close.png");
            choose("Before closing", "Discard drafts and close");
        }
        if (frame == finish + 10) {
            navigationCheck(false, "landscape discard must exit");
            app.m_quit = true;
        }
        return;
    }
    if (std::string(route) == "ui-workspace") {
        // Only exercise asset creation in a deliberately marked scratch project.
        if (!fs::is_regular_file(fs::path(app.m_project.RootDir()) / ".ui-workspace-fixture")) {
            navigationCheck(false, "missing isolated UI fixture marker");
            app.m_quit = true;
            return;
        }
        auto *bar = ImGui::FindWindowByName("##workspaceToolbar");
        auto *panel = ImGui::FindWindowByName("UI document");
        auto &stack = ImGui::GetCurrentContext()->OpenPopupStack;
        auto press = [&](ImGuiWindow *window, const char *label) {
            if (window) ImGui::ActivateItemByID(window->GetID(label));
            else navigationCheck(false, label);
        };
        ImGuiWindow *structure = nullptr;
        for (auto *w : ImGui::GetCurrentContext()->Windows)
            if (w->Active && w->ParentWindow == panel && std::strstr(w->Name, "UI document/UI structure")) structure = w;
        const auto has = [&](const char *id) { return ui.uiPreviewLayout.count(id) != 0; };
        switch (autotestFrame) {
        case 12: press(bar, "###workspacePreset"); break;
        case 15: if (!stack.empty()) press(stack.back().Window, "UI"); break;
        case 21:
            navigationCheck(panel && panel->DockTabIsVisible && panel->Size.x > width*.85f &&
                            app.m_preferences.WorkspaceName() == "UI", "dedicated UI workspace");
            press(panel, "New menu");
            break;
        case 26:
            navigationCheck(has("volume") && has("hints") && ui.uiPreviewToken && !doc.IsDirty(),
                            "menu preview leaves scene clean");
            screenshot(std::string(autotest) + ".menu.png");
            press(structure, "Add child panel");
            break;
        case 29:
            navigationCheck(has("element_5"), "add UI child");
            for (auto *w : ImGui::GetCurrentContext()->Windows)
                if (w->Active && w->ParentWindow == panel && std::strstr(w->Name, "UI properties and source"))
                    press(w, "Anchor preset");
            break;
        case 32:
            if (!stack.empty()) press(stack.back().Window, "Bottom right");
            break;
        case 35:
            navigationCheck(has("element_5") && ui.uiPreviewLayout.at("element_5").rect.position.x > 900,
                            "bottom right anchor moves child");
            press(structure, "Undo UI");
            break;
        case 38:
            navigationCheck(has("element_5") && ui.uiPreviewLayout.at("element_5").rect.position.x < 10,
                            "anchor undo restores origin");
            press(structure, "Redo UI");
            break;
        case 40:
            press(structure, "Modal (pause gameplay)");
            break;
        case 42:
            navigationCheck(ui.uiPreviewDocument.modal, "modal keyboard focus enabled");
            break;
        case 45:
            navigationCheck(has("element_5") && ui.uiPreviewLayout.at("element_5").rect.position.x > 900, "anchor redo");
            press(structure, "Save UI source");
            break;
        case 48: press(panel, "Add to scene"); break;
        case 51:
            navigationCheck(doc.IsDirty() && doc.CanUndo(), "menu scene binding");
            press(panel, "New HUD");
            break;
        case 56:
            navigationCheck(has("score") && has("objective"), "HUD preview");
            press(panel, "Add to scene");
            break;
        case 60: {
            std::string error;
            const auto count = [&] {
                const auto &objects = doc.GetScene().Objects();
                return std::count_if(objects.begin(), objects.end(), [](const auto &o) {
                    return o.ui && o.ui->name.find("ui_") == 0;
                });
            };
            navigationCheck(count() == 2, "two independent UI documents");
            doc.Undo();
            navigationCheck(count() == 1 && has("score"), "scene undo retains UI asset");
            doc.Redo();
            navigationCheck(count() == 2 && doc.Save(error), "scene redo and save");
            screenshot(std::string(autotest) + ".hud.png");
            const auto *hud = ui.assets->FindByRelativePath("Assets/ui/hud.judasui");
            if (panel && hud) {
                const auto seed = panel->GetID(hud->id.c_str());
                const auto table = ImHashStr("UI authoring columns", 0, seed);
                ImGui::ActivateItemByID(ImHashStr("Phone", 0, table));
            }
            break;
        }
        case 65:
            navigationCheck(ui.uiPreviewResolution == glm::ivec2(390,844) && has("score") &&
                            ui.uiPreviewLayout.at("score").rect.position.y > 300,
                            "portrait preview uses runtime layout");
            screenshot(std::string(autotest) + ".phone.png");
            break;
        case 66:
        case 68:
        case 70: {
            // Map the real preview image and runtime element bounds back to desktop pixels.
            if (!panel || !has("score")) break;
            const auto &box = ui.uiPreviewLayout.at("score").rect;
            const auto point = (box.position + box.size*.5f) / glm::vec2(ui.uiPreviewResolution);
            auto *draw = panel->DrawList;
            for (const auto &cmd : draw->CmdBuffer) {
                if (cmd.GetTexID() != ImTextureID(ui.uiPreviewToken) || cmd.ElemCount != 6) continue;
                auto a = draw->VtxBuffer[draw->IdxBuffer[cmd.IdxOffset]+cmd.VtxOffset].pos;
                auto b = draw->VtxBuffer[draw->IdxBuffer[cmd.IdxOffset+2]+cmd.VtxOffset].pos;
                const glm::vec2 target{a.x+(b.x-a.x)*point.x, a.y+(b.y-a.y)*point.y};
                WarpPoint(target, "UI document");
                if (autotestFrame != 66) io.AddMouseButtonEvent(0, autotestFrame == 68);
                break;
            }
            break;
        }
        case 73: press(structure, "Add child panel"); break;
        case 76: {
            const auto &elements = ui.uiPreviewDocument.elements;
            navigationCheck(elements.size() == 4 && elements.back().parent == "score",
                            "canvas pick directs child to HUD score");
            const auto *menuAsset = ui.assets->FindByRelativePath("Assets/ui/menu.judasui");
            if (menuAsset) OpenUIDocument(ui, menuAsset->id);
            break;
        }
        case 79: press(panel, "Keep editing"); break;
        case 82:
            navigationCheck(has("score") && has("element_4") && !doc.IsDirty(),
                            "cancel document switch keeps draft outside scene history");
            break;
        case 85:
            navigationCheck(!stack.empty() && ui.mode == EditorMode::Edit && has("element_4"),
                            "unsaved HUD blocks Play");
            if (!stack.empty()) press(stack.back().Window, "Review draft");
            break;
        case 88:
            navigationCheck(ui.session.asset.label == "UI" && ui.session.asset.undo,
                            "recovered HUD owns keyboard history");
            chord(88, ImGuiKey_Z);
            break;
        case 89: chord(88, ImGuiKey_Z); break;
        case 92:
            if (!ui.assetBrowser) ui.assetBrowser = std::make_shared<EditorAssetBrowserState>();
            ui.assetBrowser->drafts["missing-material"].saved = "original";
            break;
        case 95:
            navigationCheck(!stack.empty() && ui.mode == EditorMode::Edit, "missing material blocks Play");
            if (!stack.empty()) press(stack.back().Window, "Discard draft");
            break;
        case 98:
            navigationCheck(!ui.assetBrowser->drafts.count("missing-material") && !doc.IsDirty(),
                            "discard missing material without scene mutation");
            navigationCheck(has("score") && !has("element_4"), "undo recovered draft");
            if (auto *hierarchy = draftPanel("UI hierarchy")) {
                const int index = 2;
                ImGui::ActivateItemByID(ImHashStr("canvas / score", 0, ImHashData(&index,sizeof(index),hierarchy->ID)));
            }
            break;
        case 102: press(draftPanel("UI properties and source"), "##label"); break;
        case 105: case 106: chord(105, ImGuiKey_A); break;
        case 108: io.AddInputCharactersUTF8("Points 0"); break;
        case 110: case 111: io.AddKeyEvent(ImGuiKey_Enter, frame == 110); break;
        case 114: press(draftPanel("UI properties and source"), "Anchor preset"); break;
        case 117: if (!stack.empty()) press(stack.back().Window, "Bottom right"); break;
        case 121: press(structure, "Save UI source"); break;
        case 125:
            navigationCheck(has("score") && ui.uiPreviewDocument.elements.size() == 3 &&
                            ui.uiPreviewDocument.elements[2].text == "Points 0" &&
                            ui.uiPreviewDocument.elements[2].anchorMin == glm::vec2(1,1) && !doc.IsDirty(),
                            "HUD label and anchor saved outside scene history");
            screenshot(std::string(autotest) + ".label.png");
            app.m_quit = true;
            break;
        }
        return;
    }
    if (std::string(route) == "layouts" || std::string(route) == "restart") {
        auto &prefs = app.m_preferences;
        const float scale = std::getenv("JUDAS_EDITOR_AUTOTEST_LARGE") ? 1.5f : 1.f;
        if (std::string(route) == "restart") {
            if (autotestFrame == 15) {
                auto *scene = ImGui::FindWindowByName("Scene###Judas.Scene");
                navigationCheck(scene && scene->DockId && scene->Size.x < width * .8f &&
                                    prefs.WorkspaceName() == "World Building" && ui.showWorldBuilding &&
                                    prefs.layouts.size() == 1 && prefs.layouts[0].name == "QA" &&
                                    prefs.appearance.scale == scale && !doc.IsDirty(),
                                "restart restores task and named layout without authoring changes");
                app.m_quit = true;
            }
            return;
        }
        if (autotestFrame == 3) {
            prefs.appearance.scale = scale;
            prefs.RefreshAppearance();
        }
        auto *bar = ImGui::FindWindowByName("##workspaceToolbar");
        if (autotestFrame == 5 || autotestFrame == 9) {
            if (autotestFrame == 5)
                navigationCheck(!ui.showAssetBrowser && !ui.showConsole, "Scene starts without a bottom drawer");
            else {
                auto *assets = ImGui::FindWindowByName("Asset Browser");
                navigationCheck(ui.showAssetBrowser && assets && assets->DockTabIsVisible && assets->DockId,
                                "toolbar reveals the docked Asset Browser");
            }
            if (bar) ImGui::ActivateItemByID(bar->GetID("Assets"));
        }
        if (autotestFrame < 12) return;
        if (autotestFrame == 12) {
            auto *scene = ImGui::FindWindowByName("Scene###Judas.Scene");
            navigationCheck(scene && scene->Size.y > io.DisplaySize.y * .72f &&
                            !ui.showAssetBrowser && !ui.showConsole,
                            "closing Assets returns the height to Scene");
            if (doc.GetScene().Objects().empty()) {
                navigationCheck(false, "missing workspace fixture");
                app.m_quit = true;
                return;
            }
            doc.Select(doc.GetScene().Objects().front().id);
            std::string error;
            SaveSceneToString(doc.GetScene(), workspaceOriginal);
            navigationCheck(doc.RenameSelection("Pending", error) && doc.IsDirty() && doc.CanUndo() &&
                                prefs.SaveLayout("QA", ui, false, error), "dirty workspace fixture");
            SaveSceneToString(doc.GetScene(), autotestBaseline);
            navigationStartPosition = app.m_sceneViewport.camera.Position();
        }
        constexpr const char *actions[] = {"World Building", "Materials", "Previous workspace",
                                           "Playtest", "Recover panels here", "Reset to Scene defaults",
                                           "World Building"};
        if (autotestFrame < 26) {
            auto *scene = ImGui::FindWindowByName("Scene###Judas.Scene");
            if (autotestFrame == 12 && scene)
                WarpPoint({scene->Pos.x + scene->Size.x / 2, scene->Pos.y + scene->Size.y / 2}, scene->Name);
            if (autotestFrame == 14 || autotestFrame == 15) {
                io.AddKeyEvent(ImGuiMod_Shift, autotestFrame == 14);
                io.AddKeyEvent(ImGuiKey_Space, autotestFrame == 14);
            }
            if (autotestFrame == 20) {
                navigationCheck(prefs.Maximized() && scene && scene->DockTabIsVisible &&
                                    scene->Size.x > width * .9f, "Shift+Space maximizes hovered Scene");
                if (bar) ImGui::ActivateItemByID(bar->GetID("Restore panels"));
            }
            if (autotestFrame == 25)
                navigationCheck(!prefs.Maximized() && scene && scene->Size.x < width * .8f,
                                "toolbar restores split view");
            return;
        }
        const int index = (autotestFrame - 26) / 10;
        if (index >= IM_ARRAYSIZE(actions)) {
            if (autotestFrame == 100) {
                navigationCheck(prefs.Maximized(), "exit with temporary zoom active");
                app.m_quit = true;
            }
            return;
        }
        const int offset = (autotestFrame - 26) % 10;
        if (index == 0 && offset == 3)
            screenshot(std::string(autotest) + ".layouts.png");
        auto &stack = ImGui::GetCurrentContext()->OpenPopupStack;
        if (offset == 0 && bar)
            ImGui::ActivateItemByID(bar->GetID("###workspacePreset"));
        if (offset == 3 && !stack.empty() && stack.back().Window)
            ImGui::ActivateItemByID(stack.back().Window->GetID(actions[index]));
        if (offset == 9) {
            auto *game = ImGui::FindWindowByName("Game###Judas.Game");
            const bool visible = index == 1 ? prefs.WorkspaceName() == "Materials" &&
                                                   ui.assetBrowser && ui.assetBrowser->page == 2 :
                                 index == 3 || index == 4 ? prefs.WorkspaceName() == "Playtest" &&
                                                   game && game->DockTabIsVisible && ui.showProfiler &&
                                                   ui.showInspector :
                                 index == 5 ? prefs.WorkspaceName() == "Scene" && !ui.showProfiler :
                                              prefs.WorkspaceName() == "World Building" && ui.showWorldBuilding;
            std::string current;
            SaveSceneToString(doc.GetScene(), current);
            navigationCheck(visible && stack.empty() && doc.IsDirty() && doc.CanUndo() &&
                                doc.Selected() == doc.GetScene().Objects().front().id &&
                                current == autotestBaseline && ui.mode == EditorMode::Edit &&
                                glm::distance(app.m_sceneViewport.camera.Position(), navigationStartPosition) < .001f,
                            actions[index]);
            if (index == 3) ui.showInspector = false;
            if (index == 4) {
                auto *inspector = ImGui::FindWindowByName("Inspector");
                navigationCheck(game && inspector && inspector->DockId && inspector->DockId != game->DockId,
                                "recovery restores inspector rail");
            }
            if (index == 6) {
                doc.Undo();
                std::string afterUndo;
                SaveSceneToString(doc.GetScene(), afterUndo);
                navigationCheck(afterUndo == workspaceOriginal && afterUndo != autotestBaseline &&
                                    !doc.CanUndo() && doc.CanRedo(), "layout switch preserved undo");
                prefs.ToggleMaximize("Scene###Judas.Scene");
            }
        }
        return;
    }
    const int step = (autotestFrame - 12) / 12;
    const int tick = (autotestFrame - 12) % 12;
    if (autotestFrame < 12) return;
    constexpr const char *labels[] = {"Landscape (terrain)...", "Road spline...", "Water Brush...",
                                      "Third-person player (JS + motor)", "Undo scene"};
    constexpr const char *terms[] = {"heightmap", "kerb", "pond", "tps", "undo"};
    if (step == 5 && !menu) {
        // Enter the palette through Edit, then open the existing asset tools.
        if (tick == 0) {
            auto *bar = ImGui::FindWindowByName("##MainMenuBar");
            if (bar) ImGui::ActivateItemByID(ImHashStr("Edit", 0, ImHashStr("##MenuBar", 0, bar->ID)));
        }
        auto &stack = ImGui::GetCurrentContext()->OpenPopupStack;
        if (tick == 3 && !stack.empty() && stack.back().Window)
            ImGui::ActivateItemByID(stack.back().Window->GetID("Find command..."));
        if (tick == 7) io.AddInputCharactersUTF8("import tools");
        if (tick == 8) io.AddKeyEvent(ImGuiKey_Enter, true);
        if (tick == 9) io.AddKeyEvent(ImGuiKey_Enter, false);
        if (tick == 11) {
            navigationCheck(ui.showAssetBrowser && ui.assetBrowser && ui.assetBrowser->page == 2 && doc.CanRedo(),
                            "Edit menu opens palette and material tools without losing Redo");
            app.m_quit = true;
        }
        return;
    }
    if (step >= 5) {
        app.m_quit = true;
        return;
    }
    if (tick == 0) {
        if (menu) {
            const auto *bar = ImGui::FindWindowByName("##MainMenuBar");
            if (!bar) {
                navigationCheck(false, "main menu missing");
                app.m_quit = true;
                return;
            }
            if (step == 4)
                ImGui::ActivateItemByID(ImHashStr("Edit", 0, ImHashStr("##MenuBar", 0, bar->ID)));
            else if (auto *tools = ImGui::FindWindowByName("##workspaceToolbar"))
                ImGui::ActivateItemByID(tools->GetID("Create"));
        } else if (step == 2) {
            if (const auto *bar = ImGui::FindWindowByName("##MainMenuBar"))
                ImGui::ActivateItemByID(ImHashStr("Find tools...", 0, ImHashStr("##MenuBar", 0, bar->ID)));
        } else {
            io.AddKeyEvent(ImGuiMod_Ctrl, true);
            io.AddKeyEvent(ImGuiMod_Shift, true);
            io.AddKeyEvent(ImGuiKey_P, true);
        }
    }
    if (!menu && tick == 1) {
        io.AddKeyEvent(ImGuiKey_P, false);
        io.AddKeyEvent(ImGuiMod_Shift, false);
        io.AddKeyEvent(ImGuiMod_Ctrl, false);
    }
    if (tick == 4) {
        auto &stack = ImGui::GetCurrentContext()->OpenPopupStack;
        if (stack.empty() || !stack.back().Window) {
            navigationCheck(false, "command surface did not open");
            app.m_quit = true;
            return;
        }
        if (menu) {
            playRequestedAt = SDL_GetPerformanceCounter();
            ImGui::ActivateItemByID(stack.back().Window->GetID(labels[step]));
        }
        else
            io.AddInputCharactersUTF8(terms[step]);
    }
    if (!menu && tick == 6) {
        if (step == 1) screenshot(std::string(autotest) + ".palette.png");
        playRequestedAt = SDL_GetPerformanceCounter();
        io.AddKeyEvent(ImGuiKey_Enter, true);
    }
    if (!menu && tick == 7) io.AddKeyEvent(ImGuiKey_Enter, false);
    if (tick == (menu ? 5 : 7))
        std::fprintf(stderr, "[dispatch] %s %s %.2f ms to next rendered frame\n", route, labels[step],
                     1000.0 * (SDL_GetPerformanceCounter() - playRequestedAt) / SDL_GetPerformanceFrequency());
    if (tick == 10) {
        std::string current;
        SaveSceneToString(doc.GetScene(), current);
        const auto *player = doc.SelectedObject();
        const bool unchanged = current == autotestBaseline && !doc.IsDirty() && !doc.CanUndo();
        const bool ok = step == 0 ? unchanged && ui.showTerrain && !ui.terrainCreateRequested :
                        step == 1 ? unchanged && ui.showRoadSpline && !ui.showLakeBrush :
                        step == 2 ? unchanged && !ui.showRoadSpline && ui.showLakeBrush :
                        step == 3 ? player && player->characterMotor && !player->scripts.empty() &&
                                        player->name == "Third-person player" && doc.IsDirty() && doc.CanUndo() :
                                    current == autotestBaseline && !doc.IsDirty() && doc.CanRedo() && !doc.CanUndo();
        navigationCheck(ok, labels[step]);
        std::fprintf(stderr, "[commands] %s %s %s\n", route, labels[step], ui.status.c_str());
        if (!ok) app.m_quit = true;
    }
}
