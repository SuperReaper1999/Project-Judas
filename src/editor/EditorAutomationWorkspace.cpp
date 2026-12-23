#include "AssetBrowserPanel.h"
#include "../authoring/AuthoringDocument.h"
#include "AnimationTimeline.h"
#include "AuthoringJSON.h"
#include "ComponentEditors.h"
#include "EditorApplication.h"
#include "EditorAutomation.h"
#include "EngineHost.h"
#include "InteractivePlay.h"
#include "ModAuthoring.h"
#include "ModelCook.h"
#include "PerformanceProfiler.h"
#include "Prefab.h"
#include "RetargetPanel.h"
#include "RuntimeWorld.h"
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
        if (autotestFrame < 12) return;
        if (autotestFrame == 12) {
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
        auto *bar = ImGui::FindWindowByName("##workspaceToolbar");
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
                                      "Third-person player (JS + motor)", "Undo"};
    constexpr const char *terms[] = {"heightmap", "kerb", "shoreline", "tps", "undo"};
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
            ImGui::ActivateItemByID(ImHashStr(step == 4 ? "Edit" : "Create", 0, ImHashStr("##MenuBar", 0, bar->ID)));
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
                                    current == autotestBaseline && doc.CanRedo() && !doc.CanUndo();
        navigationCheck(ok, labels[step]);
        std::fprintf(stderr, "[commands] %s %s %s\n", route, labels[step], ui.status.c_str());
        if (!ok) app.m_quit = true;
    }
}
