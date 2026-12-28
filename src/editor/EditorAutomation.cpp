#include "EditorAutomation.h"
#include "../authoring/AuthoringDocument.h"
#include "AnimationTimeline.h"
#include "AuthoringJSON.h"
#include "ComponentEditors.h"
#include "EditorApplication.h"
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
#include <chrono>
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
EditorAutomation::EditorAutomation(EditorApplication &application, EngineHost &engine)
    : app(application), host(engine), window(engine.GetWindow()), renderer(engine.GetRenderer()),
      initialWindowWidth(window.Width()), initialWindowHeight(window.Height()),
      autotest(std::getenv("JUDAS_EDITOR_AUTOTEST")),
      navigationAutotest(autotest && std::getenv("JUDAS_EDITOR_AUTOTEST_PAN")),
      projectUnsavedAutotest(autotest && std::getenv("JUDAS_EDITOR_AUTOTEST_PROJECT_UNSAVED")),
      polishAutotest(autotest && (std::getenv("JUDAS_EDITOR_AUTOTEST_POLISH") || projectUnsavedAutotest)),
      pickingAutotest(autotest && std::getenv("JUDAS_EDITOR_AUTOTEST_PICKING")),
      workspaceAutotest(autotest && std::getenv("JUDAS_EDITOR_AUTOTEST_WORKSPACE")),
      animationTimelineAutotest(autotest && std::getenv("JUDAS_EDITOR_AUTOTEST_ANIMATION")),
      importRecipe(autotest ? std::getenv("JUDAS_EDITOR_AUTOTEST_IMPORT") : nullptr),
      retargetAutotest(autotest ? std::getenv("JUDAS_EDITOR_AUTOTEST_RETARGET") : nullptr) {}

EditorAutomationNativePoint EditorAutomation::NativePoint(glm::vec2 point, const char *panelName) const {
    // The presenter supplies the current Scene native owner once it has drawn.
    auto result =
        EditorAutomationPointInWindow(point, window.NativeWindow(), true, panelName);
    const auto &surface = app.m_shell.views.Scene();
    if (panelName && std::string(panelName) == "Scene###Judas.Scene")
        if (auto *owner = SDL_GetWindowFromID(surface.windowId)) {
            result.window = owner;
            result.position = {int(point.x - surface.nativeOrigin.x), int(point.y - surface.nativeOrigin.y)};
        }
    return result;
}
SDL_Window *EditorAutomation::SceneWindow() const {
    return NativePoint(app.m_panels.workspace.viewport.position).window;
}
void EditorAutomation::WarpPoint(glm::vec2 point, const char *panelName) {
    const auto native = NativePoint(point, panelName);
    SDL_WarpMouseInWindow(native.window, native.position.x, native.position.y);
    // Pump the real native warp before queuing a synthetic button. PushEvent
    // alone does not update SDL mouse state used by the ImGui platform backend.
    SDL_PumpEvents();
}

void EditorAutomation::navigationCheck(bool ok, const char *label) {
    if (!ok)
        ++navigationFailures;
    std::fprintf(stderr, "[editor navigation] %s: %s\n", label, ok ? "PASS" : "FAIL");
}

void EditorAutomation::navigationButton(bool down, bool right) {
    if (down && !window.IsMouseCaptured())
        WarpPoint(app.m_panels.workspace.viewport.position + app.m_panels.workspace.viewport.size * .5f);
    const auto native =
        NativePoint(app.m_panels.workspace.viewport.position + app.m_panels.workspace.viewport.size * .5f);
    SDL_Event event{};
    event.type = down ? SDL_MOUSEBUTTONDOWN : SDL_MOUSEBUTTONUP;
    event.button.windowID = SDL_GetWindowID(native.window);
    event.button.button = right ? SDL_BUTTON_RIGHT : SDL_BUTTON_MIDDLE;
    event.button.state = down ? SDL_PRESSED : SDL_RELEASED;
    event.button.x = native.position.x;
    event.button.y = native.position.y;
    SDL_PushEvent(&event);
}

void EditorAutomation::navigationMotion(int dx, int dy) {
    if (!window.IsMouseCaptured())
        WarpPoint(app.m_panels.workspace.viewport.position + app.m_panels.workspace.viewport.size * .5f);
    const auto native =
        NativePoint(app.m_panels.workspace.viewport.position + app.m_panels.workspace.viewport.size * .5f);
    SDL_Event event{};
    event.type = SDL_MOUSEMOTION;
    event.motion.windowID = SDL_GetWindowID(native.window);
    event.motion.x = native.position.x;
    event.motion.y = native.position.y;
    event.motion.xrel = dx;
    event.motion.yrel = dy;
    SDL_PushEvent(&event);
}

void EditorAutomation::navigationFocus(bool focused) {
    SDL_Event event{};
    event.type = SDL_WINDOWEVENT;
    event.window.windowID = SDL_GetWindowID(SceneWindow());
    event.window.event = focused ? SDL_WINDOWEVENT_FOCUS_GAINED : SDL_WINDOWEVENT_FOCUS_LOST;
    SDL_PushEvent(&event);
}





void EditorAutomation::screenshot(const std::string &path) {
    std::vector<unsigned char> pixels;
    renderer.CaptureFrame(window.Width(), window.Height(), pixels);
    const bool written = WriteRgbPng(path, window.Width(), window.Height(), pixels);
    std::fprintf(stderr, "[editor autotest] %s: %s\n", written ? "wrote" : "FAILED", path.c_str());
}

bool EditorAutomation::Initialize() {
    if (navigationAutotest || pickingAutotest) {
        app.m_panels.showSceneView = true;
        app.m_shell.views.RequestSceneFocus();
    }
    if (autotest) {
        if (const char *scene = std::getenv("JUDAS_EDITOR_AUTOTEST_OPEN_SCENE")) {
            std::string error;
            if (!app.m_project.IsLoaded() || !app.OpenScene(app.m_project.Resolve(scene), error)) {
                std::fprintf(stderr, "[editor autotest] cannot open project scene %s: %s\n", scene, error.c_str());
                return false;
            }
        }
        if (const char *directory = std::getenv("JUDAS_EDITOR_AUTOTEST_NEW_PROJECT")) {
            std::string error;
            const char *twoD = std::getenv("JUDAS_EDITOR_AUTOTEST_NEW_2D");
            const int template2D = twoD ? (std::string(twoD) == "grid"        ? 3
                                           : std::string(twoD) == "side-view" ? 2
                                                                              : 1)
                                        : 0;
            const bool created = !fs::exists(fs::u8path(directory)) &&
                                 app.CreateProject(directory, template2D ? "SDK 2D Game" : "SDK First Game",
                                                   error, !template2D, template2D);
            std::fprintf(stderr, "[editor onboarding] packaged visible starter: %s %s\n",
                         created ? "PASS" : "FAIL", error.c_str());
            if (!created)
                return false;
        }
    }

    if (autotest && std::getenv("JUDAS_EDITOR_AUTOTEST_NAV_BAKE")) {
        std::vector<SceneObjectId> surfaces;
        for (const auto &o : app.m_document.GetScene().Objects())
            if (o.navigationSurface)
                surfaces.push_back(o.id);
        for (auto id : surfaces) {
            bool ok = BakeEditorNavigation(app.m_document, id, app.m_panels);
            std::fprintf(stderr, "[editor autotest] navigation bake %llu: %s: %s\n",
                         static_cast<unsigned long long>(id), ok ? "PASS" : "FAIL",
                         app.m_panels.status.c_str());
        }
    }
    if (autotest && std::getenv("JUDAS_EDITOR_AUTOTEST_DEFORMABLE")) {
        app.m_panels.deformableColumns = 9;
        app.m_panels.deformableRows = 13;
        app.m_panels.deformableSubdivision = 2;
        app.m_panels.deformableSize = {2, 3, 1};
        app.m_panels.deformableDestination = "deformables/editor-sheet.judasdeform";
        bool sheet = BakeEditorDeformable(app.m_document, 100, app.m_panels, 1);
        app.m_panels.deformableColumns = 4;
        app.m_panels.deformableRows = 2;
        app.m_panels.deformableSubdivision = 2;
        app.m_panels.deformableSize = {3, 1, 1};
        app.m_panels.deformableDestination = "deformables/editor-block.judasdeform";
        bool block = BakeEditorDeformable(app.m_document, 300, app.m_panels, 2);
        std::fprintf(stderr, "[editor autotest] deformable sheet/block authoring: %s / %s: %s\n",
                     sheet ? "PASS" : "FAIL", block ? "PASS" : "FAIL", app.m_panels.status.c_str());
        if (const char *source = std::getenv("JUDAS_EDITOR_AUTOTEST_DEFORMABLE_SOURCE")) {
            app.m_panels.deformableSource = source;
            app.m_panels.deformableDestination = "deformables/editor-import.judasdeform";
            bool imported = BakeEditorDeformable(app.m_document, 501, app.m_panels, 3);
            std::fprintf(stderr, "[editor autotest] deformable indexed import authoring: %s: %s\n",
                         imported ? "PASS" : "FAIL", app.m_panels.status.c_str());
        }
    }
    if(autotest)if(const char* source=std::getenv("JUDAS_EDITOR_AUTOTEST_PANEL_SOURCE")){
        SceneObjectId owner=0;for(const auto& object:app.m_document.GetScene().Objects())if(object.deformable){owner=object.id;break;}
        if(const char* selected=std::getenv("JUDAS_EDITOR_AUTOTEST_SELECT"))owner=std::strtoull(selected,nullptr,10);
        app.m_panels.deformableSource=source;app.m_panels.deformableSourcePart.clear();
        app.m_panels.deformableColumns=6;app.m_panels.deformableRows=6;app.m_panels.deformableNormalAxis=1;
        app.m_panels.deformableDestination="deformables/editor-panel.judasdeform";
        bool baked=BakeEditorDeformable(app.m_document,owner,app.m_panels,8);
        const auto* object=app.m_document.GetScene().Find(owner);
        bool native=baked&&object&&object->deformable&&object->deformable->panel.enabled;
        std::fprintf(stderr,"[editor autotest] native panel import authoring: %s: %s\n",native?"PASS":"FAIL",app.m_panels.status.c_str());
    }
    if (autotest && std::getenv("JUDAS_EDITOR_AUTOTEST_FRACTURE")) {
        app.m_panels.deformableColumns = 3;
        app.m_panels.deformableRows = 1;
        app.m_panels.deformableSubdivision = 1;
        app.m_panels.deformableSize = {3, 1, 1};
        app.m_panels.deformableDestination = "deformables/editor-fracture-rigid.judasdeform";
        bool rigid = BakeEditorDeformable(app.m_document, 100, app.m_panels, 5);
        app.m_panels.deformableDestination = "deformables/editor-fracture-soft.judasdeform";
        bool soft = BakeEditorDeformable(app.m_document, 200, app.m_panels, 4);
        app.m_panels.deformableDestination = "deformables/editor-fracture-import.judasdeform";
        app.m_panels.deformableSource = "deformables/L-partition.source";
        bool imported = BakeEditorDeformable(app.m_document, 450, app.m_panels, 6);
        std::fprintf(stderr, "[editor autotest] fracture rigid/soft/partition authoring: %s / %s / %s: %s\n",
                     rigid ? "PASS" : "FAIL", soft ? "PASS" : "FAIL", imported ? "PASS" : "FAIL",
                     app.m_panels.status.c_str());
    }
    if (autotest && std::getenv("JUDAS_EDITOR_AUTOTEST_BENDING")) {
        app.m_panels.deformableColumns = 4;
        app.m_panels.deformableRows = 1;
        app.m_panels.deformableSubdivision = 1;
        app.m_panels.deformableSize = {4, 1, 1};
        app.m_panels.deformableDestination = "deformables/editor-bendable.judasdeform";
        bool baked = BakeEditorDeformable(app.m_document, 300, app.m_panels, 7);
        const auto *owner = app.m_document.GetScene().Find(300);
        const auto assigned = owner && owner->deformable ? owner->deformable->asset : std::string();
        bool duplicate = BakeEditorDeformable(app.m_document, 300, app.m_panels, 7);
        const auto *retained = app.m_document.GetScene().Find(300);
        bool safe = !duplicate && retained && retained->deformable && retained->deformable->asset == assigned;
        std::fprintf(stderr,
                     "[M80 editor] bake bendable structural cook: %s; existing destination leaves assignment "
                     "unchanged: %s\n",
                     baked ? "PASS" : "FAIL", safe ? "PASS" : "FAIL");
        if (!baked || !safe)
            ++navigationFailures;
    }
    if (autotest && std::getenv("JUDAS_EDITOR_AUTOTEST_COLLISION")) {
        auto *object = app.m_document.GetScene().Find(100);
        auto source = object && object->render ? object->render->meshAsset : AssetId{};
        CollisionCookSettings settings;
        bool ok = BakeEditorCollision(app.m_document, 100, app.m_panels, source, settings,
                                      "collision/editor-check.judascollision");
        std::fprintf(stderr, "[editor autotest] shared collision cook/assign: %s: %s\n", ok ? "PASS" : "FAIL",
                     app.m_panels.status.c_str());
    }
    if (autotest)
        SaveSceneToString(app.m_document.GetScene(), autotestBaseline);
    if (importRecipe) {
        app.m_panels.showAssetBrowser = true;
        app.m_panels.modelRecipe = importRecipe;
        app.m_panels.importTask = QueueModelImport(host.Jobs(), importRecipe);
        app.m_panels.importPublished = false;
    }
    if (retargetAutotest) {
        std::string error;
        if (!BeginRetargetAutotest(app.m_panels, retargetAutotest, error)) {
            std::fprintf(stderr, "[M74 editor retarget] FAIL: %s\n", error.c_str());
            app.m_quit = true;
        }
    }


    return true;
}

void EditorAutomation::BeforeRequests(EditorRequests &requests) {
    if (autotest && std::getenv("JUDAS_EDITOR_AUTOTEST_PLAY_CYCLES")) {
        if (autotestFrame == 1 && std::getenv("JUDAS_EDITOR_AUTOTEST_PLAY_SIZE")) {
            const bool full = std::getenv("JUDAS_EDITOR_AUTOTEST_1080") != nullptr;
            SDL_SetWindowBordered(window.NativeWindow(), SDL_FALSE);
            SDL_SetWindowSize(window.NativeWindow(), full ? 1920 : 1280, full ? 1080 : 720);
            if (full) SDL_SetWindowFullscreen(window.NativeWindow(), SDL_WINDOW_FULLSCREEN_DESKTOP);
        }
        if (playFrame == 1) {
            navigationCheck(requests.play, "toolbar Play activated");
            playFrame = 2;
            playRequestedAt = SDL_GetPerformanceCounter();
        }
        if (playFrame == -1)
            navigationCheck(requests.stop, "toolbar Stop activated");
        return;
    }
    exportDestination = std::getenv("JUDAS_EDITOR_AUTOTEST_EXPORT");
    // Polish intentionally queues Escape at frame 14. Test export only
    // after that cancellation/release has completed, not in the same frame.
    const int exportRequestFrame = polishAutotest ? 17 : 14;
    if (autotest && exportDestination && !awaitingExport && autotestFrame == exportRequestFrame) {
        awaitingExport = true;
        exportStarted = SDL_GetTicks();
        app.m_projectWorkflow.lastDesktopExport.reset();
        app.m_document.BeginEdit();
        app.m_document.GetScene().Settings().name += " [unsaved export]";
        app.m_document.CommitEdit();
        app.m_project.Settings().name += " [unsaved export]";
        app.m_panels.exportDestination = exportDestination;
        requests.exportProject = true;
    }
    if (importRecipe && autotestFrame == 1)
        requests.dropMeshAssetId = app.m_panels.importAccepted->assetId;
    if (polishAutotest && autotestFrame == 11) {
        if (!projectUnsavedAutotest) {
            // The earlier Duplicate + Undo round trip is clean. Exercise the
            // confirmation with a real edit, not a stale dirty flag.
            auto &doc = app.m_document;
            navigationCheck(!doc.IsDirty(), "duplicate undo returns to a clean scene");
            doc.BeginEdit();
            doc.GetScene().Settings().name += " [pending scene]";
            doc.CommitEdit();
            navigationCheck(doc.IsDirty(), "pending scene edit requires confirmation");
            SaveSceneToString(doc.GetScene(), autotestBaseline);
        }
        requests.newScene = true;
    }
    if (projectUnsavedAutotest && autotestFrame == 11) {
        std::string error;
        app.m_document.Save(error);
        app.m_project.Settings().name += " - unsaved";
        requests.newScene = false;
        requests.quit = true;
    }
    // A later close prompt also sets documentActionPending. A cached window
    // from the export popup can have an empty ID stack by then.
    const auto &flow = app.m_projectWorkflow;
    if (awaitingExport && !exportChoiceQueued && flow.documentActionPending &&
        flow.pendingDocumentAction.exportProject && !flow.documentActionApproved &&
        flow.confirmationTitle == "Save before run or export") {
        auto *dialog = ImGui::FindWindowByName(flow.confirmationTitle.c_str());
        if (dialog && dialog->WasActive && !dialog->IDStack.empty() &&
            !std::getenv("JUDAS_EDITOR_AUTOTEST_EXPORT_NO_CHOICE") &&
            ImGui::IsPopupOpen(flow.confirmationTitle.c_str())) {
            ImGui::ActivateItemByID(dialog->GetID(std::getenv("JUDAS_EDITOR_AUTOTEST_EXPORT_SAVED")
                                                      ? "Use saved version"
                                                      : "Save all and continue"));
            exportChoiceQueued = true;
        }
    }
}

void EditorAutomation::DuringPlayBuild() {
    if (!autotest || !std::getenv("JUDAS_EDITOR_AUTOTEST_PLAY_CYCLES"))
        return;
    const auto marker = std::string(autotest) + "." + std::to_string(playCycle) + ".cancel";
    if (fs::exists(marker))
        if (auto *dialog = ImGui::FindWindowByName("Native Play###Judas.CompilePlay"))
            ImGui::ActivateItemByID(dialog->GetID("Cancel"));
}

void EditorAutomation::AfterRequests() {
    if (projectUnsavedAutotest && autotestFrame == 11)
        navigationCheck(app.m_project.IsDirty() && !app.m_document.IsDirty() &&
                            app.m_projectWorkflow.confirmationTitle == "Unsaved project" && !app.m_quit,
                        "project-only edits receive their own close guard");
    if (awaitingExport) {
        const auto &flow = app.m_projectWorkflow;
        // HandleRequests runs the bounded exporter synchronously after approval.
        // This separate deadline only covers waiting for the confirmation UI.
        if (!flow.lastDesktopExport) {
            const bool pending = flow.documentActionPending && flow.pendingDocumentAction.exportProject;
            if (pending && SDL_GetTicks() - exportStarted < 10000u)
                return;
            navigationCheck(false, pending ? "export confirmation timed out" : "export request interrupted");
            awaitingExport = false;
            app.m_quit = true;
            return;
        }
        awaitingExport = false;
        const bool success = exportChoiceQueued && *flow.lastDesktopExport;
        navigationCheck(success, "explicit export choice produces the requested package");
        if (success) {
            Project packaged;
            Scene scene;
            std::string error;
            const bool savedOnly = std::getenv("JUDAS_EDITOR_AUTOTEST_EXPORT_SAVED") != nullptr;
            const bool loaded =
                packaged.Load((fs::u8path(exportDestination) / "game.judasproj").string(), error) &&
                LoadSceneFromFile(packaged.StartupScenePath(), scene, error);
            navigationCheck(
                loaded &&
                    ((packaged.Settings().name.find("[unsaved export]") != std::string::npos) ==
                     !savedOnly) &&
                    ((scene.Settings().name.find("[unsaved export]") != std::string::npos) == !savedOnly),
                "exported scene and project match the explicit saved-content choice");
            navigationCheck(app.m_document.IsDirty() == savedOnly && app.m_project.IsDirty() == savedOnly,
                            "use-saved preserves live edits; save-all clears both dirty baselines");
        }
        // Authoring changed deliberately before export; Play/Stop must
        // preserve that current document, whichever disk version shipped.
        SaveSceneToString(app.m_document.GetScene(), autotestBaseline);
        std::fprintf(stderr, "[editor export choice] %s\n", app.m_panels.runProjectInfo.c_str());
        if (navigationFailures)
            app.m_quit = true;
    }
    if (polishAutotest) {
        if (autotestFrame == 11) {
            std::string actual;
            SaveSceneToString(app.m_document.GetScene(), actual);
            navigationCheck(app.m_projectWorkflow.documentActionPending &&
                                !app.m_projectWorkflow.documentActionApproved && actual == autotestBaseline,
                            "new-scene request preserves unsaved document until a choice");
        } else if (autotestFrame == 13) {
            navigationCheck(ImGui::IsPopupOpen(app.m_projectWorkflow.confirmationTitle.c_str()) &&
                                app.m_projectWorkflow.documentActionPending,
                            "unsaved-document confirmation remains open across frames");
        } else if (autotestFrame == 14) {
            navigationCheck(!app.m_projectWorkflow.documentActionPending &&
                                !app.m_projectWorkflow.documentActionApproved &&
                                !app.m_projectWorkflow.documentActionSaveAs,
                            "Escape cancels unsaved-document action");
            if (!projectUnsavedAutotest) {
                auto &doc = app.m_document;
                std::string actual;
                SaveSceneToString(doc.GetScene(), actual);
                navigationCheck(doc.IsDirty() && actual == autotestBaseline,
                                "cancel keeps the pending scene edit");
                if (exportDestination) {
                    doc.Undo();
                    navigationCheck(!doc.IsDirty(), "undo temporary edit before export");
                    SaveSceneToString(doc.GetScene(), autotestBaseline);
                }
            }
        } else if (autotestFrame == 15) {
            const auto &viewport = app.m_panels.workspace.viewport;
            const auto size = renderer.RenderTargetSize(app.m_sceneViewport.target);
            navigationCheck(size == glm::ivec2(viewport.size),
                            "resized scene target follows workspace dimensions");
            glm::vec3 origin, direction;
            app.ViewportRay(static_cast<int>(viewport.position.x + viewport.size.x * .5f),
                            static_cast<int>(viewport.position.y + viewport.size.y * .5f), origin, direction);
            navigationCheck(glm::dot(direction, app.m_sceneViewport.camera.Forward()) > .99999f,
                            "scene picking uses the central viewport projection after resize");
        } else if (autotestFrame == 144) {
            navigationCheck(app.m_projectWorkflow.documentActionPending && !app.m_quit &&
                                !window.ShouldClose(),
                            "desktop close request waits for unsaved-document confirmation");
        } else if (autotestFrame == 145) {
            std::string actual;
            SaveSceneToString(app.m_document.GetScene(), actual);
            navigationCheck(!app.m_projectWorkflow.documentActionPending && !app.m_quit &&
                                actual == autotestBaseline,
                            "cancelled desktop close preserves authored state and editor session");
        }
    }
}

void EditorAutomation::AfterRender(EditorRequests &deferredRequests) {
    if (!autotest)
        return;
    // Do not enqueue Play or close while the export still owns the modal.
    if (awaitingExport)
        return;
    ++autotestFrame;
    if (const char *route = std::getenv("JUDAS_EDITOR_AUTOTEST_COMMANDS")) {
        if (std::string(route) == "ui-workspace" && (autotestFrame == 82 || autotestFrame == 92))
            deferredRequests.play = true;
        RunCommandCheck(route);
        return;
    }
    if (const char *mode = std::getenv("JUDAS_EDITOR_AUTOTEST_PLUGIN")) {
        if (std::string(mode)=="context") { RunContextCheck(deferredRequests); return; }
        if (std::string(mode)=="builder" || std::string(mode)=="builder-cold") { RunBuilderCheck(mode,deferredRequests); return; }
        if (std::string(mode)=="routes" || std::string(mode)=="routes-cold") { RunRouteCheck(mode,deferredRequests); return; }
        if (std::string(mode).find("outdoor")==0) { RunOutdoorCheck(mode,deferredRequests); return; }
        if (std::string(mode)=="lift" || std::string(mode)=="lift-controls" || std::string(mode)=="lift-cold") {
            RunLiftCheck(mode,deferredRequests); return;
        }
        if (std::string(mode) == "author-play" && autotestFrame == 18) deferredRequests.play = true;
        RunPluginCheck(mode);
        return;
    }
    if (std::getenv("JUDAS_EDITOR_AUTOTEST_PLAY_CYCLES")) {
        RunPlayCycle();
        return;
    }
    RunTerrainAndAsyncChecks(deferredRequests);
    RunAssetsChecks();
    RunWorkspaceChecks();
    RunSimulationChecks(deferredRequests);
}

// Explicit automation only. Never save over the input project.
void EditorAutomation::RunPluginCheck(const std::string &mode) {
    if (autotestFrame < 12)
        return;
    if (mode=="palette" || mode=="palette-cold" || mode=="palette-controls") { RunPaletteCheck(mode); return; }
    if (mode.rfind("worker", 0) == 0) {
        RunProcessCheck(mode);
        return;
    }
    if (mode == "multi" || mode == "multi-invalid" || mode == "multi-fault") {
        RunMultiPluginCheck(mode);
        return;
    }
    auto *entry = app.m_shell.plugins.Find(mode == "room" ? "room" : mode == "physics" ? "physics" : "");
    if (!entry) {
        navigationCheck(false, "expected test plugin configuration missing");
        app.m_quit = true;
        return;
    }
    if (mode == "drop" || mode == "drop-hidden" || mode == "drop-cancel" || mode == "drop-unload" ||
        mode == "drop-reset" || mode == "drop-shutdown" || mode == "drop-invalid") {
        RunDropCheck(mode);
        return;
    }
    auto &hostPanel = entry->host;
    auto &doc = app.m_document;
    const auto &objects = doc.GetScene().Objects();
    auto check = [&](bool ok, const char *label) {
        navigationCheck(ok, label);
        if (!ok)
            app.m_quit = true;
        return ok;
    };
    if (mode == "physics" || mode == "component-controls") {
        auto &set = app.m_shell.plugins;
        EditorRequests requests;
        auto ctx = app.Context(requests);
        auto &s = doc.GetScene();
        const int f = autotestFrame;
        if (f == 12) {
            if (!check(!doc.IsDirty() && s.NextId()==9 && set.Act(*entry, EditorPluginHost::Action::Enable),
                       "component baseline")) return;
            if (mode == "component-controls") return;
            hostPanel.ShowPanel(false);
            doc.Select(2);
            if (!check(!set.OpenTool("physics",ctx),"missing renderer refused")) return;
            doc.Select(3);
            doc.Select(4,true);
            if (!check(!set.OpenTool("physics",ctx),"mixed selection refused")) return;
            doc.Select(3);
        }
        if (mode == "component-controls") {
            if (f == 40) {
                check(hostPanel.Enabled() && !doc.IsDirty() && !doc.CanUndo() && !s.Find(3)->body &&
                      s.NextId()==9,"component controls clean");
                app.m_quit=true;
            }
            return;
        }
        if (f == 16)
            for (auto *w : ImGui::GetCurrentContext()->Windows)
                if (w->Active && strstr(w->Name,"Inspector component properties"))
                    ImGui::ActivateItemByID(w->GetID("###plugin.tool.physics"));
        if (f == 20) {
            if (!check(hostPanel.Visible() && !doc.IsDirty(),"Inspector context tool")) return;
            hostPanel.ShowPanel(false);
        }
        auto &io = ImGui::GetIO();
        if (f==23 || f==24) {
            io.AddKeyEvent(ImGuiMod_Ctrl,f==23);
            io.AddKeyEvent(ImGuiMod_Shift,f==23);
            io.AddKeyEvent(ImGuiKey_P,f==23);
        }
        if (f==27) io.AddInputCharactersUTF8("inspect with physics");
        if (f==30 || f==31) io.AddKeyEvent(ImGuiKey_Enter,f==30);
        auto *panel = ImGui::FindWindowByName(hostPanel.WindowName().c_str());
        if (f==35) {
            auto *dock=ImGui::FindWindowByName("Hierarchy");
            if (!check(hostPanel.Visible() && panel && dock && dock->DockId && !doc.IsDirty(),"palette context tool")) return;
            ImGui::DockBuilderDockWindow(panel->Name,dock->DockId);
        }
        if (f==37 && panel) ImGui::SetWindowFocus(panel->Name);
        auto click = [&](const char *label) {
            if (check(panel && !panel->Hidden,"component tool visible")) ImGui::ActivateItemByID(panel->GetID(label));
        };
        if (f==40) click("Preview physics");
        if (f==44 && check(!doc.IsDirty() && !s.Find(3)->body,"read-only physics preview")) click("Apply changes");
        auto equipped = [&] {
            return s.NextId()==12 && s.Find(3)->body && s.Find(8)->body &&
                   s.Find(8)->body->motion==SceneBodyMotion::Dynamic && s.Find(9)->light &&
                   s.Find(10)->renderCamera && s.Find(11)->characterMotor;
        };
        if (f==48 && !check(doc.IsDirty() && equipped(),"physics applied")) return;
        if (f==48 || f==58 || f==68) {
            doc.Select(f==48 ? 3 : f==58 ? 7 : 11);
            app.m_panels.browserSelection = f==48 ? "bfba9e223dc34eae4920dff7b0032f97" :
                f==58 ? "60606060606060606060606060606004" : "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa";
        }
        if (f==50 || f==60 || f==70) click("Preview binding");
        if (f==54 || f==64 || f==74) click("Apply changes");
        if (f==78) {
            doc.Select(9);
            app.m_panels.revealComponent="Light";
        }
        if (f==83) {
            screenshot(std::string(autotest)+".inspector.png");
            for (auto *w : ImGui::GetCurrentContext()->Windows)
                if (w->Active && strstr(w->Name,"Inspector component properties"))
                    ImGui::ActivateItemByID(w->GetID("Enabled##light"));
        }
        if (f==88) {
            if (!check(!s.Find(9)->light->enabled,"Inspector edits plugin light")) return;
            doc.Undo();
            if (!check(s.Find(9)->light->enabled,"Inspector light undo")) return;
            auto bound = [&] {
                return equipped() && !s.Find(3)->render->materials.empty() &&
                    s.Find(3)->render->materials.front().asset=="bfba9e223dc34eae4920dff7b0032f97" &&
                    s.Find(7)->audioEmitter && s.Find(7)->audioEmitter->volume==.5f &&
                    s.Find(11)->scripts.size()==1;
            };
            if (!check(bound(),"three asset bindings")) return;
            if (!check(set.Act(*entry,EditorPluginHost::Action::Disable) && !set.OpenTool("physics",ctx),
                       "unloaded tool unavailable")) return;
            for (int i=0;i<4;++i) doc.Undo();
            if (!check(!doc.IsDirty() && !doc.CanUndo() && !s.Find(3)->body && s.NextId()==9,"four component undos")) return;
            for (int i=0;i<4;++i) doc.Redo();
            std::string error, path=std::string(autotest)+".saved.judas";
            check(bound() && !fs::exists(path) && doc.SaveAs(path,error) && doc.Load(path,error) &&
                  !doc.IsDirty() && bound(),"component redo and reopen");
            app.m_quit=true;
        }
        return;
    }
    if (mode == "room-cold") {
        const auto *stool = doc.GetScene().Find(8);
        check(!hostPanel.Configured() && !doc.IsDirty() && !doc.CanUndo() && objects.size() == 8 &&
              stool && stool->parent == 2 && stool->name == "Stool" && stool->render &&
              stool->transform.position.x == .5f, "cold room without plugin");
        app.m_quit = true;
        return;
    }
    if (mode == "room" || mode == "author-controls" || mode == "author-play") {
        if (autotestFrame == 12) {
            if (!check(!doc.IsDirty() && !hostPanel.Enabled() &&
                       app.m_shell.plugins.Act(*entry, EditorPluginHost::Action::Enable) && hostPanel.AuthorPanel(),
                       "enable ABI 6 on a clean scene")) return;
            autotestBaseline = std::to_string(doc.GetScene().NextId());
            return;
        }
        const uint64_t root = std::stoull(autotestBaseline);
        if (mode == "author-play") {
            if (app.m_panels.mode == EditorMode::Play && ++authorPlayFrames == 12) {
                check(!doc.IsDirty() && !doc.CanUndo() && doc.GetScene().NextId() == root,
                      "Play refuses authored changes");
                app.m_quit = true;
            }
            if (autotestFrame > 1800) check(false,"Play timed out");
            return;
        }
        if (mode == "author-controls") {
            if (autotestFrame == 54) {
                check(hostPanel.Enabled() && !doc.IsDirty() && !doc.CanUndo() && doc.CanRedo() &&
                      doc.GetScene().NextId() == root, "control history and next ID");
                app.m_quit = true;
            }
            if (autotestFrame == 47 && doc.CanUndo()) doc.Undo();
            return;
        }
        auto click = [&](const char *label) {
            auto *panel = ImGui::FindWindowByName(hostPanel.WindowName().c_str());
            if (check(panel && !panel->Hidden, "room panel visible")) ImGui::ActivateItemByID(panel->GetID(label));
        };
        auto room = [&] {
            auto &s = doc.GetScene();
            if (!s.Find(root) || s.Find(root)->name != "Workshop" || s.NextId() != root + 7) return false;
            for (auto id = root+1; id < root+7; ++id)
                if (!s.Find(id) || s.Find(id)->parent != root || !s.Find(id)->render) return false;
            return s.Find(root+1)->render->halfExtents.x == 3 && s.Find(root+6)->name == "Stool";
        };
        if (autotestFrame == 14) {
            auto *panel = ImGui::FindWindowByName(hostPanel.WindowName().c_str());
            auto *dock = ImGui::FindWindowByName("Inspector");
            if (!check(panel && dock && dock->DockId, "room dock available")) return;
            ImGui::DockBuilderDockWindow(panel->Name, dock->DockId);
        }
        if (autotestFrame == 15) ImGui::SetWindowFocus(hostPanel.WindowName().c_str());
        if (autotestFrame == 16) click("Preview room");
        if (autotestFrame == 19) {
            check(!doc.CanUndo() && !doc.IsDirty() && doc.GetScene().NextId()==root, "read-only room preview");
            screenshot(std::string(autotest)+".preview.png");
            click("Discard");
        }
        if (autotestFrame == 22) click("Preview room");
        if (autotestFrame == 25 && check(!objects.empty(), "origin exists")) doc.Select(objects.back().id);
        if (autotestFrame == 27) {
            check(!doc.IsDirty() && app.m_panels.status.find("Preview again")!=std::string::npos,
                  "selection change retires preview");
            click("Preview room");
        }
        if (autotestFrame == 30) click("Apply room");
        if (autotestFrame == 31) ImGui::SetWindowFocus("Game###Judas.Game");
        if (autotestFrame == 33 && check(room() && doc.IsDirty(), "room hierarchy applied")) click("Frame floor");
        if (autotestFrame == 37 && check(app.m_shell.views.Scene().visible, "frame reveals scene"))
            click("Preview stool move");
        if (autotestFrame == 40 && check(room() && doc.GetScene().Find(root+6)->transform.position.x == 0,
                                        "move preview is read only")) click("Apply move");
        if (autotestFrame == 45) {
            app.m_quit = true;
            screenshot(std::string(autotest)+".room.png");
            if (!check(doc.Selected()==root+1,"selected floor")) return;
            if (!check(app.m_shell.plugins.Act(*entry, EditorPluginHost::Action::Disable), "disable room builder")) return;
            auto moved = [&] { return room() && doc.GetScene().Find(root+6)->transform.position.x == .5f; };
            if (!check(moved(), "stool moved independently")) return;
            doc.Undo();
            if (!check(room() && doc.GetScene().Find(root+6)->transform.position.x == 0, "one undo restores stool")) return;
            doc.Undo();
            if (!check(!doc.CanUndo() && !doc.IsDirty() && !doc.GetScene().Find(root) &&
                       doc.GetScene().NextId()==root, "one undo restores room baseline")) return;
            doc.Redo();
            if (!check(doc.IsDirty() && room(), "redo restores room")) return;
            doc.Redo();
            if (!check(moved(), "redo restores stool")) return;
            std::string error, path = std::string(autotest)+".saved.judas";
            check(!fs::exists(path) && doc.SaveAs(path,error) && doc.Load(path,error) &&
                  !doc.IsDirty() && moved(), "room reopened without plugin");
        }
        return;
    }
    const bool audio = mode == "audio" || mode == "audio-reject";
    const auto *clip = audio ? host.Assets().FindByRelativePath("Assets/audio/pulse.wav") : nullptr;
    if (autotestFrame == 12) {
        if (mode == "reopen") {
            check(!hostPanel.Configured() && !doc.IsDirty() && !objects.empty() &&
                      objects.front().name.rfind("Review - ", 0) == 0, "cold reopen without plugin");
            app.m_quit = true;
            return;
        }
        if (!check(audio || mode == "counter" || mode == "review" || mode == "reject", "known plugin test"))
            return;
        if (!check(objects.size() >= 2 && !doc.IsDirty() && !hostPanel.Enabled() && hostPanel.Enable(),
                   "explicitly enable trusted test panel"))
            return;
        if (audio) {
            if (!check(clip && doc.GetScene().Find(21) && doc.GetScene().Find(21)->audioEmitter,
                       "audio assignment fixture"))
                return;
            doc.Select(21);
            app.m_panels.browserSelection = clip->id;
            app.m_panels.revealComponent = "Audio emitter";
            autotestBaseline = doc.SelectedObject()->audioEmitter->asset;
        } else {
            doc.Select(objects.front().id);
            autotestBaseline = objects.front().name;
        }
        return;
    }
    if (mode == "audio-reject") {
        // Let the panel retain a token, then change the asset and selection.
        if (autotestFrame == 16)
            app.m_panels.browserSelection = "not-an-asset-id";
        if (autotestFrame == 18) {
            if (auto *wrong = host.Assets().FindByRelativePath("Assets/audio/hall.judasreverb"))
                app.m_panels.browserSelection = wrong->id;
            else
                check(false, "wrong-type fixture");
        }
        if (autotestFrame == 20) {
            app.m_panels.browserSelection = clip->id;
            doc.Select(objects.front().id);
        }
        if (autotestFrame == 23) {
            doc.Select(21);
            if (auto *bad = host.Assets().FindByRelativePath("Assets/audio/corrupt.wav"))
                app.m_panels.browserSelection = bad->id;
            else
                check(false, "corrupt fixture");
        }
        if (autotestFrame == 26) {
            check(!doc.IsDirty() && !doc.CanUndo() && hostPanel.Enabled() && doc.SelectedObject() &&
                      doc.SelectedObject()->audioEmitter &&
                      doc.SelectedObject()->audioEmitter->asset == autotestBaseline,
                  "invalid clip requests leave emitter and history unchanged");
            app.m_quit = true;
        }
        return;
    }
    if (mode == "reject") {
        if (autotestFrame == 16)
            doc.Select(objects[1].id);
        if (autotestFrame == 21)
            doc.Select(objects.front().id, true);
        if (autotestFrame == 24)
            doc.Select(0);
        if (autotestFrame == 27) {
            check(!doc.IsDirty() && !doc.CanUndo() && hostPanel.Enabled(), "rejected edits leave no history");
            app.m_quit = true;
        }
        return;
    }
    auto *panel = ImGui::FindWindowByName("###judas.external.panel");
    if (autotestFrame == 14 && check(panel && panel->Active, "plugin panel active")) {
        auto *inspector = ImGui::FindWindowByName(audio ? "Hierarchy" : "Inspector");
        if (check(inspector && inspector->DockId, "panel dock available"))
            ImGui::DockBuilderDockWindow(panel->Name, inspector->DockId);
    }
    if (autotestFrame == 17 && check(panel && panel->DockIsActive, "plugin panel docked"))
        ImGui::SetWindowFocus(panel->Name);
    if (autotestFrame == 21 && check(panel && !panel->Hidden, "plugin panel visible")) {
        screenshot(std::string(autotest) + ".panel.png");
        if (audio && !check(!doc.IsDirty() && !doc.CanUndo() && doc.SelectedObject() && doc.SelectedObject()->audioEmitter &&
                            doc.SelectedObject()->audioEmitter->asset == autotestBaseline,
                            "preview is read only"))
            return;
        ImGui::ActivateItemByID(panel->GetID(audio ? "Apply clip" : mode == "counter" ? "Add one" : "Mark for review"));
    }
    if (autotestFrame != 24)
        return;
    app.m_quit = true;
    screenshot(std::string(autotest) + ".result.png");
    hostPanel.Disable();
    if (mode == "counter") {
        check(!doc.IsDirty() && !doc.CanUndo(), "ABI 1 leaves document unchanged");
        return;
    }
    const auto id = audio ? 21 : objects.front().id;
    const auto expected = audio ? clip->id : "Review - " + autotestBaseline;
    auto matches = [&](const std::string &value) {
        auto *object = doc.GetScene().Find(id);
        return object && (audio ? object->audioEmitter && object->audioEmitter->asset == value
                                : object->name == value);
    };
    if (!check(matches(expected) && doc.IsDirty() && doc.CanUndo(), "edit dirty after unload"))
        return;
    doc.Undo();
    if (!check(matches(autotestBaseline) && !doc.CanUndo() && doc.CanRedo(), "one undo restores property"))
        return;
    doc.Redo();
    if (!check(matches(expected) && doc.IsDirty(), "redo restores property"))
        return;
    std::string error;
    const auto path = std::string(autotest) + ".saved.judas";
    if (check(!fs::exists(path) && doc.SaveAs(path, error) && !doc.IsDirty(), "save clears dirty flag"))
        check(doc.Load(path, error) && matches(expected) && !doc.IsDirty(), "reopen without plugin");
}

void EditorAutomation::RunDropCheck(const std::string &mode) {
    auto &legacy = *app.m_shell.plugins.Find("");
    auto &plugin = legacy.host;
    auto &job = legacy.simulation;
    auto &doc = app.m_document;
    auto finish = [&](bool ok, const char *label) {
        std::string actual;
        SaveSceneToString(doc.GetScene(), actual);
        navigationCheck(ok, label);
        navigationCheck(!doc.IsDirty() && !doc.CanUndo() && actual == autotestBaseline,
                        "drop preserved authored document");
        app.m_quit = true;
    };
    if (autotestFrame == 12) {
        if (!plugin.Enable() || !plugin.SimulationPanel() || doc.GetScene().Objects().size() < 2)
            finish(false, "enable simulation panel");
        return;
    }
    auto *panel = ImGui::FindWindowByName("###judas.external.panel");
    if (autotestFrame > 1200 || !plugin.Enabled()) {
        finish(false, "simulation panel timeout or fault");
        return;
    }
    if (mode == "drop-invalid") {
        if (autotestFrame == 24)
            finish(job.State() == JUDAS_DROP_FAILED && !job.Error().empty() && !job.Completed(),
                   "invalid drop rejected");
        return;
    }
    if (autotestFrame == 16 && panel)
        ImGui::ActivateItemByID(panel->GetID("Run drop"));
    if (job.State() == JUDAS_DROP_FAILED) {
        std::fprintf(stderr, "[drop] %s\n", job.Error().c_str());
        finish(false, "simulation failed");
        return;
    }
    if (job.State() == JUDAS_DROP_RUNNING && lastDropSteps == job.Completed())
        return;
    lastDropSteps = job.Completed();
    const auto target = doc.GetScene().Objects()[1].id;
    if (job.State() == JUDAS_DROP_RUNNING && job.Completed() == 48) {
        doc.Select(target);
        screenshot(std::string(autotest) + ".progress.png");
    }
    if (job.State() == JUDAS_DROP_RUNNING && job.Completed() == 96) {
        navigationCheck(doc.Selected() == target, "selection changed during simulation");
        if (mode == "drop-hidden")
            plugin.ShowPanel(false);
        if (mode == "drop-cancel" && panel)
            ImGui::ActivateItemByID(panel->GetID("Cancel drop"));
        if (mode == "drop-unload") {
            plugin.Disable();
            finish(job.State() == JUDAS_DROP_IDLE && !plugin.Enabled(), "unload retires drop");
        }
        if (mode == "drop-reset") {
            std::string error;
            const auto file = app.m_project.ProjectFile();
            finish(app.OpenProject(file, error) && job.State() == JUDAS_DROP_IDLE, "project replacement retires drop");
        }
        if (mode == "drop-shutdown")
            finish(true, "quit while drop active");
    }
    if (mode == "drop-hidden" && job.Completed() == 160) {
        navigationCheck(!plugin.NeedsSelection(), "simulation advanced with panel hidden");
        plugin.ShowPanel(true);
    }
    if (job.State() == JUDAS_DROP_CANCELLED)
        finish(mode == "drop-cancel" && job.Completed() < 480, "drop cancelled");
    if (job.State() == JUDAS_DROP_COMPLETE) {
        screenshot(std::string(autotest) + ".result.png");
        std::fprintf(stderr, "[drop] steps=%u height=%.9g peak=%.9g\n",
                     job.Completed(), job.Height(), job.PeakSpeed());
        finish((mode == "drop" || mode == "drop-hidden") && job.Completed() == 480 && std::abs(job.Height() - .25f) < .02f &&
                   job.PeakSpeed() > 5 && job.PeakSpeed() < 6.5f, "supported drop result");
    }
}

void EditorAutomation::RunMultiPluginCheck(const std::string &mode) {
    using Action = EditorPluginHost::Action;
    auto &set = app.m_shell.plugins;
    auto &doc = app.m_document;
    auto check = [&](bool ok, const char *label) {
        navigationCheck(ok, label);
        if (!ok)
            app.m_quit = true;
        return ok;
    };
    if (mode == "multi-invalid") {
        fprintf(stderr, "[plugins] %s\n", set.error.c_str());
        check(!set.error.empty() && set.order.empty(), "invalid configuration rejected");
        app.m_quit = true;
        return;
    }
    auto *review = set.Find("review"), *counter = set.Find("counter"), *drop = set.Find("drop");
    auto *twin = set.Find("twin");
    if (!review || !counter || !drop || (!twin && mode == "multi") || autotestFrame > 900) {
        check(false, "multi plugin configuration or timeout");
        return;
    }
    if (autotestFrame == 12) {
        std::vector<EditorAction> actions;
        std::string focus;
        EditorRequests actionRequests;
        set.AppendActions(actions, app.Context(actionRequests));
        if (!check(actions.empty() && !set.Reveal("gone", focus) && !set.Reveal("counter", focus),
                   "search cannot load disabled or missing plugins"))
            return;
        if (!check(!review->host.Enabled() && !drop->host.Enabled() && !counter->host.Enabled() &&
                       !set.Act(*review, Action::Enable) && set.Act(*drop, Action::Enable) &&
                       set.Act(*counter, Action::Enable) && set.Act(*review, Action::Enable) &&
                       !set.Act(*counter, Action::Disable) && !set.Act(*counter, Action::Reload),
                   "explicit activation and dependency locks"))
            return;
        set.AppendActions(actions, app.Context(actionRequests));
        counter->host.ShowPanel(false);
        if (!check(std::any_of(actions.begin(), actions.end(), [](const auto &a) {
                       return a.id == "plugin.counter" && a.Matches("counter");
                   }) && set.Reveal("counter", focus) && counter->host.Visible() &&
                       focus == counter->host.WindowName(), "enabled plugin resolves by stable ID"))
            return;
        doc.Select(doc.GetScene().Objects().front().id);
        autotestBaseline = doc.SelectedObject()->name;
        return;
    }
    if (mode == "multi-fault") {
        if (autotestFrame == 18) {
            check(!review->host.Enabled() && !counter->host.Enabled() && !counter->host.Error().empty() &&
                      drop->host.Enabled(), "provider failure isolated");
            app.m_quit = true;
        }
        return;
    }
    auto *a = ImGui::FindWindowByName("###judas.external.plugin.counter");
    auto *b = ImGui::FindWindowByName("###judas.external.plugin.review");
    auto *c = ImGui::FindWindowByName("###judas.external.plugin.drop");
    if (autotestFrame == 14)
        check(a && b && c && a != b && b != c && a != c, "distinct panels");
    if (autotestFrame == 21) {
        screenshot(std::string(autotest) + ".panels.png");
        if (check(!a->Hidden && !b->Hidden && !c->Hidden, "three visible panels"))
            ImGui::ActivateItemByID(c->GetID("Run drop"));
    }
    auto &job = drop->simulation;
    if (lastDropSteps == 480) {
        if (job.State() != JUDAS_DROP_RUNNING || !job.Completed()) return;
        std::string error;
        const auto *target = std::getenv("JUDAS_EDITOR_AUTOTEST_SECOND_PROJECT");
        if (!check(target && app.OpenProject(target, error) &&
                   app.OpenScene(app.m_project.Resolve(app.m_project.Settings().startupScene), error) &&
                   job.State() == JUDAS_DROP_IDLE && counter->host.Enabled() && drop->host.Enabled() &&
                   !review->host.Enabled() && !doc.IsDirty() && !doc.CanRedo() &&
                   app.m_panels.browserSelection.empty() && app.m_panels.uiCanvasSelected.empty(),
                   "project switch retires job and clears selection history")) return;
        set.Shutdown();
        check(job.State() == JUDAS_DROP_IDLE && !drop->host.Enabled() && !counter->host.Enabled(), "set shutdown");
        app.m_quit = true;
        return;
    }
    if (job.Completed() == lastDropSteps)
        return;
    lastDropSteps = job.Completed();
    if (lastDropSteps == 48)
        ImGui::ActivateItemByID(a->GetID("Add one"));
    if (lastDropSteps == 96)
        ImGui::ActivateItemByID(b->GetID("Mark for review"));
    if (lastDropSteps == 160) {
        screenshot(std::string(autotest) + ".edit.png");
        if (!check(doc.IsDirty() && doc.CanUndo() && doc.SelectedObject()->name == "Review - " + autotestBaseline &&
                       set.Act(*review, Action::Reload) && set.Act(*review, Action::Disable) &&
                       job.State() == JUDAS_DROP_RUNNING && counter->host.Enabled(), "edit and reload during job"))
            return;
        doc.Undo();
        check(doc.SelectedObject()->name == autotestBaseline && !doc.CanUndo(), "undo after panel unload");
    }
    if (lastDropSteps == 192)
        check(set.Act(*twin, Action::Enable), "enable second simulation");
    if (lastDropSteps == 256) {
        auto *other = ImGui::FindWindowByName("###judas.external.plugin.twin");
        if (check(other && other != c && !other->Hidden, "independent equal titles"))
            ImGui::ActivateItemByID(other->GetID("Run drop"));
    }
    if (lastDropSteps == 368) {
        screenshot(std::string(autotest) + ".jobs.png");
        check(twin->simulation.State() == JUDAS_DROP_RUNNING && twin->simulation.Completed() > 0 &&
                  set.Act(*twin, Action::Disable) && twin->simulation.State() == JUDAS_DROP_IDLE &&
                  job.State() == JUDAS_DROP_RUNNING, "independent job retirement");
    }
    if (job.State() == JUDAS_DROP_COMPLETE) {
        screenshot(std::string(autotest) + ".result.png");
        check(lastDropSteps == 480 && std::abs(job.Height() - .25f) < .02f && counter->host.Enabled() &&
                  !review->host.Enabled() && doc.CanRedo(), "independent simulation completed");
        app.m_panels.uiCanvasSelected = "old-hud";
        app.m_panels.browserSelection = "old-material";
        ImGui::ActivateItemByID(c->GetID("Run drop"));
    }
}

void EditorAutomation::RunProcessCheck(const std::string &mode) {
    auto &set = app.m_shell.plugins;
    auto finish = [&](bool ok) {
        std::string scene;
        SaveSceneToString(app.m_document.GetScene(), scene);
        navigationCheck(ok && scene == autotestBaseline && !app.m_document.IsDirty(), "worker and unchanged scene");
        if (!processFrames.empty()) {
            std::sort(processFrames.begin(), processFrames.end());
            fprintf(stderr, "[worker] frames=%zu p95_ms=%.3f max_ms=%.3f\n", processFrames.size(),
                    processFrames[processFrames.size() * 95 / 100], processFrames.back());
        }
        app.m_quit = true;
    };
    auto *entry = set.Find("worker");
    if (!entry || autotestFrame > 30000) {
        finish(false);
        return;
    }
    auto &job = entry->process;
    if (autotestFrame == 12) {
        if (!set.Act(*entry, EditorPluginHost::Action::Enable) || !entry->host.ProcessPanel())
            finish(false);
        return;
    }
    if (autotestFrame < 18)
        return;
    auto *panel = ImGui::FindWindowByName("###judas.external.plugin.worker");
    if (!panel || !entry->host.Enabled()) {
        finish(false);
        return;
    }
    auto click = [&](const char *name) { ImGui::ActivateItemByID(panel->GetID(name)); };
    if (autotestFrame == 18) {
        click(mode == "worker-restore" ? "Restore job" : "Start job");
        return;
    }
    double now = std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
    if (processFrameTime)
        processFrames.push_back((now - processFrameTime) * 1000);
    processFrameTime = now;
    if (job.State() == JUDAS_JOB_FAILED) {
        fprintf(stderr, "[worker] %s\n", job.Error().c_str());
        finish(mode == "worker-fail");
    } else if (job.State() == JUDAS_JOB_RUNNING && job.Completed() && !processPhase) {
        processPhase = 1;
        if (mode == "worker-unload") {
            finish(set.Act(*entry, EditorPluginHost::Action::Disable) && job.State() == JUDAS_JOB_IDLE);
        } else if (mode == "worker-close") {
            std::string error;
            const auto file = app.m_project.ProjectFile();
            finish(app.OpenProject(file, error) && job.State() == JUDAS_JOB_IDLE);
        } else if (mode == "worker-cancel")
            click("Cancel job");
        else if (mode == "worker")
            click("Pause job");
    } else if (job.State() == JUDAS_JOB_PAUSED && processPhase == 1) {
        processPhase = 2;
        screenshot(std::string(autotest) + ".paused.png");
        click("Resume job");
    } else if (job.State() == JUDAS_JOB_DONE) {
        screenshot(std::string(autotest) + ".done.png");
        finish((mode == "worker" && processPhase == 2) || mode == "worker-restore");
    } else if (job.State() == JUDAS_JOB_CANCELLED)
        finish(mode == "worker-cancel");
}
