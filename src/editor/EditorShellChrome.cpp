#include "EditorDocumentActions.h"
#include "EditorCreationMenu.h"
#include "EditorOverlayMenu.h"
#include "EditorVisuals.h"
#include "EditorAssetActions.h"
#include "ComponentEditors.h"
#include "EditorPanelWidgets.h"
#include "EditorPanels.h"
#include "EditorTheme.h"
#include "EditorWidgets.h"
#include "EditorWorkspace.h"
#include "Project.h"
#include "RuntimeWorld.h"
#include "imgui.h"
#include "imgui_internal.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <glm/gtc/quaternion.hpp>
#include <set>
#include <sstream>

using namespace EditorPanelWidgets;
#include "SceneSession.h"
#include "WorldStreaming.h"

void DrawEditorWorkspaceChrome(EditorDocument &doc, EditorPanelState &state, EditorRequests &requests,
                               const std::function<void()> &workspaceSelector) {
    using Tool = EditorToolSession;
    const bool editing = state.mode == EditorMode::Edit;
    const float scale = std::max(.85f, ImGui::GetIO().FontGlobalScale);
    const float width = state.workspace.toolbar.size.x / scale;
    PlaceWorkspacePanel(state.workspace.toolbar);
    ImGui::SetNextWindowViewport(ImGui::GetMainViewport()->ID);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {10 * scale, 7 * scale});
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, {5 * scale, 5 * scale});
    ImGui::Begin("##workspaceToolbar", nullptr, kWorkspacePanelFlags | ImGuiWindowFlags_NoDocking |
                 ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    const ImVec2 button{0, 32 * scale};
    auto &session = state.session;
    const auto transform = [&](const char *label, GizmoMode mode, const char *hint, bool menu) {
        const bool active = session.active == Tool::Transform && state.gizmoMode == mode;
        if (menu ? ImGui::MenuItem(label, nullptr, active) :
            active ? EditorDesign::HighlightButton(label, button) : ImGui::Button(label, button)) {
            session.active = Tool::Transform;
            state.gizmoMode = mode;
        }
        ToolbarHint(hint);
        if (!menu) ImGui::SameLine();
    };
    if (editing) {
        if (session.active == Tool::Select ? EditorDesign::HighlightButton("Select", button)
                                           : ImGui::Button("Select", button))
            session.active = Tool::Select;
        ToolbarHint("Pick objects without moving them. Keeps unfinished drafts.");
        ImGui::SameLine();
        const bool compact = width < 750;
        const auto modes = [&] {
            transform("Move", GizmoMode::Translate, "W: move selected objects", compact);
            transform("Rotate", GizmoMode::Rotate, "E: rotate selected objects", compact);
            transform("Scale", GizmoMode::Scale, "R: resize selected objects", compact);
        };
        if (!compact) modes();
        if (EditorVisuals::ActionButton("Create", EditorVisuals::Icon::Plus, false, button))
            ImGui::OpenPopup("toolbarCreate");
        if (ImGui::BeginPopup("toolbarCreate")) {
            DrawEditorCreationItems(state, requests);
            ImGui::EndPopup();
        }
        ImGui::SameLine();
        if (ImGui::Button(compact ? "Tools" : state.gizmoSnap ? "Axes + snap" :
                          state.gizmoSpace == GizmoSpace::Local ? "Local" : "World", button))
            ImGui::OpenPopup("transformOptions");
        ToolbarHint("Transform axes and snapping");
        if (ImGui::BeginPopup("transformOptions")) {
            if (compact) {
                modes();
                ImGui::Separator();
            }
            if (ImGui::MenuItem("Local axes", "X", state.gizmoSpace == GizmoSpace::Local))
                state.gizmoSpace = state.gizmoSpace == GizmoSpace::Local ? GizmoSpace::World : GizmoSpace::Local;
            ImGui::MenuItem("Snap", "hold Ctrl", &state.gizmoSnap);
            ImGui::EndPopup();
        }
        if (width >= 815) {
            ImGui::SameLine(0, 14 * scale);
            if (EditorDesign::ActionButton("Assets", state.showAssetBrowser ? EditorDesign::Tone::Primary
                                                                            : EditorDesign::Tone::Secondary, button)) {
                state.showAssetBrowser = !state.showAssetBrowser;
                if (state.showAssetBrowser) state.focusCommandWindow = "Asset Browser";
            }
            ToolbarHint("Show or hide the Asset Browser");
        }
    } else {
        if (ImGui::Button("Tune values", button)) state.focusLiveInspector = true;
        ToolbarHint("Shift+F1 releases the mouse and opens live tuning in the Inspector.");
        if (width > 780) {
            ImGui::SameLine(0, 12 * scale);
            ImGui::AlignTextToFramePadding();
            ImGui::TextUnformatted("Shift+F1 frees the mouse. Click Game to resume.");
        }
    }

    // One line, including at raised UI scale. Menus retain secondary commands.
    const bool tune = editing && width >= 1160;
    const bool history = editing && width >= 910;
    const bool save = editing && width >= 580;
    const auto right = ImGui::GetWindowContentRegionMax().x;
    const float end = right - (workspaceSelector ? 166 : 0) * scale;
    const float actions = (82 + (save ? 70 : 0) + (tune ? 114 : 0)) * scale;
    if (history) {
        const float room = end - actions - (ImGui::GetItemRectMax().x - ImGui::GetWindowPos().x) - 30 * scale;
        const auto historyButton = [&](const EditorDocumentActions::Command &cmd) {
            const auto title = EditorDocumentActions::Label(cmd, doc, state);
            const bool full = ImGui::CalcTextSize(title.c_str()).x + 2 * ImGui::GetStyle().FramePadding.x < room * .5f;
            const char *reason = EditorDocumentActions::Blocker(cmd, doc, state);
            ImGui::BeginDisabled(reason != nullptr);
            if (ImGui::Button(full ? title.c_str() : cmd.label, button))
                EditorDocumentActions::Request(cmd, doc, state, requests);
            ImGui::EndDisabled();
            if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
                ImGui::SetTooltip("%s (%s)%s%s", title.c_str(), cmd.keys, reason ? "\n" : "", reason ? reason : "");
        };
        ImGui::SameLine(0, 16 * scale);
        historyButton(EditorDocumentActions::undo);
        ImGui::SameLine();
        historyButton(EditorDocumentActions::redo);
    }
    ImGui::SameLine(std::max(end - actions, ImGui::GetItemRectMax().x - ImGui::GetWindowPos().x + 8 * scale));
    if (save) {
        if (ImGui::Button("Save", {65 * scale, button.y}))
            EditorDocumentActions::Request(EditorDocumentActions::save, doc, state, requests);
        ToolbarHint("Ctrl+S saves the scene. Apply unfinished drafts first.");
        ImGui::SameLine();
    }
    if (tune) {
        if (ImGui::Button("Play & tune", {109 * scale, button.y})) {
            state.focusLiveInspector = true;
            requests.play = true;
        }
        ToolbarHint("Start with the mouse free for live Inspector changes.");
        ImGui::SameLine();
    }
    if (editing) {
        if (EditorDesign::HighlightButton("Play", {82 * scale, button.y})) requests.play = true;
        ToolbarHint("F5 starts gameplay. Use Play & tune in the Play menu for live changes.");
    } else {
        if (EditorDesign::ActionButton("Stop", EditorDesign::Tone::Danger, {82 * scale, button.y}))
            requests.stop = true;
        ToolbarHint("F5 stops Play and discards temporary changes and locks.");
    }
    if (workspaceSelector) {
        ImGui::SameLine(0, 12 * scale);
        workspaceSelector();
    }
    ImGui::End();
    ImGui::PopStyleVar(2);
}

void DrawEditorNavigationHelp(EditorPanelState &state, EditorRequests &requests) {
    if (!state.showNavigationHelp)
        return;

    ImGui::SetNextWindowSize({440, 340}, ImGuiCond_FirstUseEver);
    if (ImGui::Begin("Editor help", &state.showNavigationHelp)) {
        ImGui::TextWrapped("Ctrl+Shift+P: find a command, tool or enabled plugin panel.");
        ImGui::TextUnformatted("SCENE NAVIGATION");
        ImGui::Separator();
        ImGui::TextWrapped("Wheel: zoom in / out. Middle drag: pan. Right drag: orbit selection or look if empty. Shift: free look. Hold WASD / Q "
                           "/ E to fly. Shift flies faster. F frames selection.");
        ImGui::Spacing();
        ImGui::TextWrapped("Start a camera drag inside the scene view. Release, Escape or leaving "
                           "the app ends capture.");
        ImGui::Spacing();
        ImGui::TextUnformatted("LIVE TUNING");
        ImGui::Separator();
        ImGui::TextWrapped("Use Play & tune or press Shift+F1 during Play. Choose an object in the Inspector "
                           "or click it in Scene. Click Game to return to gameplay controls.");
        ImGui::Spacing();
        ImGui::TextUnformatted("AUTHORING");
        ImGui::Separator();
        ImGui::TextWrapped("Right-click hierarchy space to create an object, or a row to create a "
                           "child. Player presets include an editable JavaScript controller and "
                           "camera; V switches first/third person.");
        ImGui::TextWrapped("Select an object, then use Create script & attach or Attach existing script in "
                           "the "
                           "Inspector. Edit script opens its source. Save source and scene before Play.");
        ImGui::TextWrapped("W / E / R: move / rotate / scale. X: local / world axes. Ctrl: snap. "
                           "Left click selects; Ctrl adds; Shift selects a range in the hierarchy.");
        ImGui::Spacing();
        ImGui::TextWrapped("Ctrl+S: save. Ctrl+Z / Ctrl+Y: undo / redo. Ctrl+D: duplicate. F5: Play "
                           "/ Stop. Drag the dividers to resize this workspace.");
        ImGui::Separator();
        if (ImGui::Button("JudasJS reference"))
            requests.openJudasJS = true;
        ImGui::SameLine();
        if (ImGui::Button("First project guide"))
            requests.openQuickStart = true;
        if (ImGui::Button("Ownership, readiness and saves"))
            requests.openWorkflowGuide = true;
    }
    ImGui::End();
}

void DrawEditorMainMenu(EditorDocument &doc, EditorPanelState &state, EditorRequests &requests,
                        const std::function<void()> &windowMenu) {
    if (!doc.ValidationError().empty())
        state.status = "Edit rejected; previous document restored: " + doc.ValidationError();
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, {10, 7});
    if (!ImGui::BeginMainMenuBar()) {
        ImGui::PopStyleVar();
        return;
    }
    const auto brandAt = ImGui::GetCursorScreenPos();
    const float brandSize = ImGui::GetFontSize() * 1.15f;
    EditorVisuals::BrandMark(ImGui::GetWindowDrawList(), {brandAt.x, brandAt.y + 1}, brandSize, state.brandImage);
    ImGui::Dummy({brandSize + 5, brandSize});
    ImGui::SameLine();
    ImGui::PushFont(EditorVisuals::HeadingFont());
    ImGui::TextUnformatted("Judas");
    ImGui::PopFont();
    ImGui::SameLine(0, 20 * ImGui::GetIO().FontGlobalScale);
    const bool editing = state.mode == EditorMode::Edit;
    const bool hasProject = state.project && state.project->IsLoaded();
    if (ImGui::BeginMenu("File")) {
        if (ImGui::MenuItem("New project...", nullptr, false, editing))
            requests.newProject = true;
        if (ImGui::MenuItem("Open project...", nullptr, false, editing))
            requests.openProject = true;
        if (ImGui::MenuItem("Project settings", nullptr, state.showProjectSettings, hasProject)) {
            state.showProjectSettings = !state.showProjectSettings;
        }
        if (ImGui::MenuItem("Import assets...", nullptr, false, editing && hasProject))
            requests.browseImport = true;
        if (ImGui::MenuItem("Build & Export...", nullptr, false, editing && hasProject)) {
            state.showBuildExport = true;
            ImGui::SetWindowFocus("Build & Export");
        }
        if (state.experimentalBrowserSupport &&
            ImGui::MenuItem("Export browser game (Experimental)...", nullptr, false, editing && hasProject)) {
            state.showBrowserExport = true;
        }
        ImGui::Separator();
        if (ImGui::MenuItem("New scene", nullptr, false, editing))
            requests.newScene = true;
        if (ImGui::MenuItem("Open scene...", nullptr, false, editing))
            requests.open = true;
        if (ImGui::MenuItem("Save scene", "Ctrl+S", false, editing))
            EditorDocumentActions::Request(EditorDocumentActions::save, doc, state, requests);
        if (ImGui::MenuItem("Save scene as...", nullptr, false, editing))
            requests.saveAs = true;
        ImGui::Separator();
        if (ImGui::MenuItem("Quit"))
            requests.quit = true;
        ImGui::EndMenu();
    }
    if (ImGui::BeginMenu("Edit")) {
        if (ImGui::MenuItem("Find command...", "Ctrl+Shift+P"))
            state.commandPaletteRequested = true;
        ImGui::Separator();
        if (ImGui::MenuItem(EditorDocumentActions::Label(EditorDocumentActions::undo, doc, state).c_str(), "Ctrl+Z", false, EditorDocumentActions::Blocker(EditorDocumentActions::undo, doc, state) == nullptr))
            EditorDocumentActions::Request(EditorDocumentActions::undo, doc, state, requests);
        if (ImGui::MenuItem(EditorDocumentActions::Label(EditorDocumentActions::redo, doc, state).c_str(), "Ctrl+Y", false, EditorDocumentActions::Blocker(EditorDocumentActions::redo, doc, state) == nullptr))
            EditorDocumentActions::Request(EditorDocumentActions::redo, doc, state, requests);
        ImGui::Separator();
        const bool selected = doc.Selected() != kInvalidSceneObjectId;
        if (ImGui::MenuItem("Duplicate", "Ctrl+D", false, editing && selected))
            requests.duplicateId = doc.Selected();
        if (ImGui::MenuItem("Rename", "F2", false, editing && doc.Selection().size() == 1))
            BeginEditorRename(doc, state);
        if (ImGui::MenuItem("Focus selection", "F", false, selected))
            EditorDocumentActions::Request(EditorDocumentActions::frame, doc, state, requests);
        ImGui::Separator();
        if (ImGui::MenuItem("Translate gizmo", "W", state.gizmoMode == GizmoMode::Translate)) {
            state.session.active = EditorToolSession::Transform;
            state.gizmoMode = GizmoMode::Translate;
        }
        if (ImGui::MenuItem("Rotate gizmo", "E", state.gizmoMode == GizmoMode::Rotate)) {
            state.session.active = EditorToolSession::Transform;
            state.gizmoMode = GizmoMode::Rotate;
        }
        if (ImGui::MenuItem("Scale gizmo", "R", state.gizmoMode == GizmoMode::Scale)) {
            state.session.active = EditorToolSession::Transform;
            state.gizmoMode = GizmoMode::Scale;
        }
        if (ImGui::MenuItem("Local space", "X", state.gizmoSpace == GizmoSpace::Local)) {
            state.gizmoSpace = state.gizmoSpace == GizmoSpace::Local ? GizmoSpace::World : GizmoSpace::Local;
        }
        ImGui::MenuItem("Snap (hold Ctrl)", nullptr, &state.gizmoSnap);
        ImGui::Separator();
        ImGui::MenuItem("Editor preferences", nullptr, &state.showEditorPreferences);
        ImGui::EndMenu();
    }
    if (windowMenu && ImGui::BeginMenu("Window")) {
        windowMenu();
        ImGui::Separator();
        ImGui::MenuItem("2D scene view", nullptr, &state.view2D, editing);
        ImGui::MenuItem("Editor preferences / layouts", nullptr, &state.showEditorPreferences);
        ImGui::EndMenu();
    }
    if (!windowMenu && ImGui::BeginMenu("View")) {
        ImGui::MenuItem("Editor preferences (appearance / layouts)", nullptr, &state.showEditorPreferences);
        ImGui::Separator();
        ImGui::MenuItem("Asset Browser", nullptr, &state.showAssetBrowser);
        ImGui::MenuItem("Scene settings", nullptr, &state.showSceneSettings, editing);
        ImGui::MenuItem("JudasJS developer tools", nullptr, &state.showScriptTools);
        ImGui::MenuItem("AI actions and decisions", nullptr, &state.showUtilityAI);
        if (ImGui::BeginMenu("Terrain and world tools")) {
            ImGui::MenuItem("Terrain sculpt / paint", nullptr, &state.showTerrain);
            ImGui::MenuItem("World building / named source", nullptr, &state.showWorldBuilding);
            ImGui::EndMenu();
        }
        if (ImGui::BeginMenu("2D authoring")) {
            ImGui::MenuItem("Tilemap painter", nullptr, &state.showTilemapEditor);
            ImGui::MenuItem("Sprite sheets and frame animation", nullptr, &state.showSpriteSheetEditor);
            ImGui::EndMenu();
        }
        if (ImGui::BeginMenu("Animation tools")) {
            ImGui::MenuItem("Animation timeline", nullptr, &state.showAnimationTimeline);
            ImGui::MenuItem("Sprite sheets and frame animation", nullptr, &state.showSpriteSheetEditor);

            ImGui::MenuItem("Animation retargeting", nullptr, &state.showRetarget);
            ImGui::EndMenu();
        }
        if (ImGui::BeginMenu("Diagnostics and extensions")) {
            ImGui::MenuItem("Profiler", nullptr, &state.showProfiler);
            ImGui::MenuItem("Runtime Inspector (ownership / readiness / saves)", nullptr,
                            &state.showRuntimeInspector);
            ImGui::MenuItem("Local mods / game kits", nullptr, &state.showMods);
            ImGui::EndMenu();
        }
        ImGui::Separator();
        ImGui::MenuItem("Navigation and shortcuts", nullptr, &state.showNavigationHelp);
        if (ImGui::MenuItem("Check this channel for updates"))
            requests.checkMilestones = true;
        if (ImGui::MenuItem("JudasJS reference"))
            requests.openJudasJS = true;
        if (ImGui::MenuItem("Making your first project"))
            requests.openQuickStart = true;
        if (ImGui::MenuItem("Ownership, readiness and saves guide"))
            requests.openWorkflowGuide = true;
        if (ImGui::MenuItem("Reset workspace layout"))
            requests.resetWorkspace = true;
        ImGui::Separator();
        ImGui::TextDisabled("Scene navigation (press in the viewport)");
        ImGui::TextUnformatted("Mouse wheel: zoom toward / away from focus");
        ImGui::TextUnformatted("Middle drag: pan in the view plane");
        ImGui::TextUnformatted("Right drag: orbit selection or look if empty. Shift: free look. Hold WASD / Q / E to fly");
        ImGui::TextUnformatted("Shift: faster flight; F: focus selection");
        ImGui::TextUnformatted("Release or Escape: finish camera drag");
        ImGui::EndMenu();
    }
    if (windowMenu && ImGui::BeginMenu("Help")) {
        ImGui::MenuItem("Navigation and shortcuts", nullptr, &state.showNavigationHelp);
        if (ImGui::MenuItem("Making your first project"))
            requests.openQuickStart = true;
        if (ImGui::MenuItem("JudasJS reference"))
            requests.openJudasJS = true;
        if (ImGui::MenuItem("Ownership, readiness and saves guide"))
            requests.openWorkflowGuide = true;
        ImGui::Separator();
        if (ImGui::MenuItem("Check this channel for updates"))
            requests.checkMilestones = true;
        ImGui::EndMenu();
    }
    if (ImGui::BeginMenu("Debug")) {
        DrawEditorOverlayMenu(state.debug);
        ImGui::EndMenu();
    }

    if (ImGui::BeginMenu("Play")) {
        if (ImGui::MenuItem(editing ? "Play scene" : "Stop", "F5")) {
            if (editing)
                requests.play = true;
            else
                requests.stop = true;
        }
        if (ImGui::MenuItem(editing ? "Play & tune" : "Tune values", editing ? nullptr : "Shift+F1")) {
            state.focusLiveInspector = true;
            if (editing)
                requests.play = true;
        }
        if (ImGui::MenuItem("Run project", nullptr, false, hasProject && editing))
            requests.runProject = true;
        ImGui::Separator();
        ImGui::MenuItem("Show FPS and frame time", nullptr, &state.showGameFps);
        ImGui::SetItemTooltip("Applies to Game and the next Run project. Launch an exported game with --show-fps.");
        ImGui::EndMenu();
    }
    // Always use the same searchable action list as the keyboard shortcut.
    if (ImGui::GetContentRegionAvail().x > ImGui::CalcTextSize("Find tools...").x +
                                             2 * ImGui::GetStyle().FramePadding.x) {
        if (ImGui::SmallButton("Find tools..."))
            state.commandPaletteRequested = true;
        ImGui::SetItemTooltip("Search tools, panels and commands (Ctrl+Shift+P)");
    }
    const char *projectName = hasProject ? state.project->Settings().name.c_str() : "No project";
    const std::string context = std::string(projectName) + "  /  " +
                                (editing            ? "EDIT"
                                 : state.playPaused ? "PLAY PAUSED"
                                                    : "PLAY");
    const float contextWidth = ImGui::CalcTextSize(context.c_str()).x;
    if (ImGui::GetWindowContentRegionMax().x > ImGui::GetItemRectMax().x - ImGui::GetWindowPos().x + contextWidth + 42) {
        ImGui::SameLine(ImGui::GetWindowWidth() - contextWidth - 30.0f);
        ImGui::TextDisabled("%s", context.c_str());
    }
    ImGui::EndMainMenuBar();
    ImGui::PopStyleVar();
}

void DrawStatusBar(EditorDocument &doc, EditorPanelState &state) {
    PlaceWorkspacePanel(state.workspace.status);
    ImGui::SetNextWindowViewport(ImGui::GetMainViewport()->ID);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(10, 4));
    ImGui::Begin("##status", nullptr,
                 ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove |
                     ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoDocking);
    using Tool = EditorToolSession;
    const auto &session = state.session;
    const char *tools[] = {"Select", "Transform", "Terrain brush", "Road", "Water", "Tiles", "Planet terrain", "Foundation"};
    const char *transform = state.gizmoMode == GizmoMode::Translate ? "Move" :
                            state.gizmoMode == GizmoMode::Rotate ? "Rotate" : "Scale";
    std::string message = state.mode == EditorMode::Play ? "Play" :
                          session.active == Tool::Transform ? transform :
                          static_cast<size_t>(session.active) < std::size(tools) ? tools[session.active] : "Tool";
    if (state.mode == EditorMode::Edit) {
        if (session.active >= Tool::Brush) message += " (Esc to stop)";
        if (session.roadDirty) message += "  |  Road draft";
        if (session.waterDirty) message += "  |  Pending " + session.waterLabel + " draft";
    }
    message += doc.IsDirty() ? "  |  Unsaved scene  |  " : "  |  ";
    if (state.mode == EditorMode::Edit && state.status.rfind("Opened project ", 0) == 0)
        message += state.view2D ? "Middle drag to pan. Wheel to zoom. F to frame." :
                                 "Middle drag to pan. Right drag to orbit a selection. F to frame.";
    else if (!doc.Path().empty() && state.status == "Saved " + doc.Path())
        message += "Saved " + std::filesystem::path(doc.Path()).filename().string();
    else
        message += state.status;
    const auto lo = ImGui::GetCursorScreenPos();
    const float end = lo.x + ImGui::GetContentRegionAvail().x;
    ImGui::RenderTextEllipsis(ImGui::GetWindowDrawList(), lo, {end, lo.y + ImGui::GetFontSize()},
                              end, end, message.c_str(), nullptr, nullptr);
    ImGui::Dummy({std::min(end - lo.x, ImGui::CalcTextSize(message.c_str()).x), ImGui::GetFontSize()});
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("%s\n%s", doc.Path().empty() ? "Unsaved scene" : doc.Path().c_str(),
                          message.c_str());
    if (!state.runtimeInfo.empty() &&
        state.workspace.status.size.x - ImGui::CalcTextSize(message.c_str()).x > 480) {
        ImGui::SameLine();
        ImGui::TextDisabled("%s", state.runtimeInfo.c_str());
    }
    ImGui::End();
    ImGui::PopStyleVar();
}
