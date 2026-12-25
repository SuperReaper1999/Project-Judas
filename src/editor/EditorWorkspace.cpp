#include "EditorWorkspace.h"
#include "EditorVisuals.h"
#include "EditorPanels.h"
#include "EditorPreferences.h"
#include "imgui_internal.h"
#include <algorithm>
#include <cmath>
#include <cstdio>

bool BeginEditorPanel(const char *name, bool *open, EditorPanelState &,
                      ImGuiWindowFlags flags) {
    ImGui::PushFont(EditorVisuals::HeadingFont());
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, {12, 7});
    const bool visible = ImGui::Begin(name, open, flags);
    ImGui::PopStyleVar();
    ImGui::PopFont();
    return visible;
}

void EditorWorkspace::BeginFrame(EditorPanelState &state, EditorPreferences &preferences) {
    // New dock windows can focus themselves on their creation frame. Apply
    // the chosen preset once they exist; never override a loaded/user layout.
    const auto selectTab = [](const std::string &name) {
        if (auto *window = ImGui::FindWindowByName(name.c_str()))
            if (window->DockNode && window->DockNode->TabBar)
                window->DockNode->TabBar->NextSelectedTabId = window->TabId;
    };
    if (!pendingBottomTab.empty()) {
        selectTab(pendingBottomTab);
        pendingBottomTab.clear();
    }
    if (!pendingDefaultFocus.empty()) {
        selectTab(pendingDefaultFocus);
        ImGui::SetWindowFocus(pendingDefaultFocus.c_str());
        pendingDefaultFocus.clear();
    }
    const auto *viewport = ImGui::GetMainViewport();
    const float scale = std::max(.85f, ImGui::GetIO().FontGlobalScale);
    const float toolbarHeight = std::min(46.f * scale, viewport->WorkSize.y);
    const float statusHeight = std::min(25.f * scale, std::max(0.f, viewport->WorkSize.y - toolbarHeight));
    const ImVec2 position{viewport->WorkPos.x, viewport->WorkPos.y + toolbarHeight};
    const ImVec2 size{viewport->WorkSize.x,
                      std::max(1.f, viewport->WorkSize.y - toolbarHeight - statusHeight)};
    state.workspace.toolbar = {{viewport->WorkPos.x, viewport->WorkPos.y},
                               {viewport->WorkSize.x, toolbarHeight}};
    state.workspace.status = {
        {viewport->WorkPos.x, viewport->WorkPos.y + viewport->WorkSize.y - statusHeight},
        {viewport->WorkSize.x, statusHeight}};
    state.workspace.showRails = true;
    state.workspace.showAssets = state.showAssetBrowser;
    ImGui::SetNextWindowPos(position);
    ImGui::SetNextWindowSize(size);
    ImGui::SetNextWindowViewport(viewport->ID);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {0, 0});
    ImGui::Begin("##JudasWorkspaceDockHost", nullptr,
                 ImGuiWindowFlags_NoDocking | ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoCollapse |
                     ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove |
                     ImGuiWindowFlags_NoBringToFrontOnFocus | ImGuiWindowFlags_NoNavFocus |
                     ImGuiWindowFlags_NoSavedSettings);
    ImGui::PopStyleVar(3);
    dockspace = ImGui::GetID("Judas.Workspace.Dockspace");
    std::string preset;
    const bool recover = preferences.Recovering();
    const bool reset = preferences.ConsumeDockRebuild(preset);
    if (reset || (firstFrame && !ImGui::DockBuilderGetNode(dockspace)))
        BuildDefault(reset ? preset : preferences.WorkspaceName(), size);
    firstFrame = false;
    if (recover) {
        // Collapse detached groups too. Keep the tool instances and plugin jobs alive.
        auto *center = ImGui::DockBuilderGetCentralNode(dockspace);
        for (auto *w : ImGui::GetCurrentContext()->Windows) {
            if (!w->WasActive || w != w->RootWindow ||
                (w->Flags & (ImGuiWindowFlags_NoDocking | ImGuiWindowFlags_NoSavedSettings |
                             ImGuiWindowFlags_DockNodeHost | ImGuiWindowFlags_Popup)))
                continue;
            auto *node = ImGui::DockBuilderGetNode(w->DockId);
            if (!node || ImGui::DockNodeGetRootNode(node)->ID != dockspace)
                ImGui::DockBuilderDockWindow(w->Name, center ? center->ID : dockspace);
            ImGui::SetWindowCollapsed(w, false, ImGuiCond_Always);
        }
        ImGui::DockBuilderFinish(dockspace);
    }
    const auto zoom = preferences.TakeMaximizeRequest();
    if (!zoom.empty()) {
        // Merge the main splits into tabs. Draw all panels normally so lifecycle
        // callbacks, live diagnostics and owned jobs continue during zoom.
        ImGui::DockBuilderRemoveNodeChildNodes(dockspace);
        ImGui::DockBuilderDockWindow(zoom.c_str(), dockspace);
        ImGui::DockBuilderFinish(dockspace);
        pendingDefaultFocus = zoom;
    }

    // Keep one close button per panel tab. The dock-node close button is a
    // duplicate; tabs still support close, drag, split and their context menu.
    const auto tidyDock = [&](auto &&self, ImGuiDockNode *node) -> void {
        if (!node)
            return;
        node->LocalFlags |= ImGuiDockNodeFlags_NoCloseButton | ImGuiDockNodeFlags_NoWindowMenuButton;
        self(self, node->ChildNodes[0]);
        self(self, node->ChildNodes[1]);
    };
    tidyDock(tidyDock, ImGui::DockBuilderGetNode(dockspace));
    ImGui::PushFont(EditorVisuals::HeadingFont());
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, {12, 7});
    ImGui::DockSpace(dockspace, {0, 0}, ImGuiDockNodeFlags_None);
    ImGui::PopStyleVar();
    ImGui::PopFont();
    ImGui::End();
    RecoverFloatingWindows();
}

void EditorWorkspace::BuildDefault(const std::string &workspace, ImVec2 size) {
    ImGui::DockBuilderRemoveNode(dockspace);
    ImGui::DockBuilderAddNode(dockspace, ImGuiDockNodeFlags_DockSpace);
    ImGui::DockBuilderSetNodeSize(dockspace, size);
    // Fresh layouts must grow their property rails with readable UI text.
    // Loaded/user dock trees are retained verbatim and never resized here.
    const float scale = ImGui::GetIO().FontGlobalScale;
    const float leftWidth = std::min(size.x * .205f, std::clamp(size.x * .155f, 222.f, 250.f) * scale);
    const float rightWidth = std::min(size.x * .35f, std::clamp(size.x * .235f, 300.f, 365.f) * scale);
    ImGuiID center = dockspace;
    if (workspace == "UI") {
        // The UI document owns its hierarchy and properties. Give its canvas
        // the full work area and keep scene tools reachable as sibling tabs.
        for (const char *title : {"Hierarchy", "Inspector", "Scene###Judas.Scene", "Game###Judas.Game",
                                  "Asset Browser", "Console", "UI document"})
            ImGui::DockBuilderDockWindow(title, center);
        ImGui::DockBuilderFinish(dockspace);
        if (auto *node = ImGui::DockBuilderGetNode(center))
            node->SelectedTabId = ImHashStr("UI document");
        pendingDefaultFocus = "UI document";
        pendingBottomTab.clear();
        return;
    }
    ImGuiID left = ImGui::DockBuilderSplitNode(center, ImGuiDir_Left, leftWidth / size.x, nullptr, &center);
    ImGuiID right = ImGui::DockBuilderSplitNode(
        center, ImGuiDir_Right, rightWidth / std::max(1.f, size.x - leftWidth), nullptr, &center);
    const float contentRatio = std::clamp(.34f + .1f * (scale - 1.f), .30f, .42f);
    ImGuiID bottom = ImGui::DockBuilderSplitNode(center, ImGuiDir_Down, contentRatio, nullptr, &center);
    ImGui::DockBuilderDockWindow("Hierarchy", left);
    ImGui::DockBuilderDockWindow("Inspector", right);
    ImGui::DockBuilderDockWindow("Scene###Judas.Scene", center);
    ImGui::DockBuilderDockWindow("Game###Judas.Game", center);
    ImGui::DockBuilderDockWindow("Asset Browser", bottom);
    ImGui::DockBuilderDockWindow("Console", bottom);
    ImGui::DockBuilderDockWindow("Profiler", bottom);
    // Judas Tools starts as a small movable utility, not another inspector tab.
    ImGui::DockBuilderDockWindow("JudasJS developer tools", bottom);
    if (workspace == "World Building") {
        ImGui::DockBuilderDockWindow("World building", right);
        ImGui::DockBuilderDockWindow("Terrain - sculpt / paint", right);
    } else if (workspace == "Materials") {
        ImGui::DockBuilderDockWindow("Asset Browser", center);
    } else if (workspace == "Scripting") {
        ImGui::DockBuilderDockWindow("JudasJS developer tools", center);
    } else if (workspace == "Animation") {
        ImGui::DockBuilderDockWindow("Animation timeline", bottom);
        ImGui::DockBuilderDockWindow("Animation retargeting | IMPORT > MAP > PREVIEW > BAKE", right);
    } else if (workspace == "Audio") {
        ImGui::DockBuilderDockWindow("Project Settings", center);
    }
    ImGui::DockBuilderFinish(dockspace);
    if (auto *node = ImGui::DockBuilderGetNode(center)) {
        const char *selected = workspace == "Scripting" ? "JudasJS developer tools"
                               : workspace == "Playtest" ? "Game###Judas.Game"
                               : workspace == "Materials" ? "Asset Browser"
                               : workspace == "Audio"   ? "Project Settings"
                                                        : "Scene###Judas.Scene";
        node->SelectedTabId = ImHashStr(selected);
        pendingDefaultFocus = selected;
    }
    pendingBottomTab = workspace == "Scripting" || workspace == "Materials"
                           ? "Console" : workspace == "Playtest" ? "Profiler" : "Asset Browser";
    if (auto *node = ImGui::DockBuilderGetNode(bottom))
        node->SelectedTabId = ImHashStr(pendingBottomTab.c_str());
}

void EditorWorkspace::RecoverFloatingWindows() {
    auto *context = ImGui::GetCurrentContext();
    if (!context)
        return;
    const auto *main = ImGui::GetMainViewport();
    const auto &monitors = ImGui::GetPlatformIO().Monitors;
    const auto intersects = [](ImVec2 position, ImVec2 size, ImVec2 workPosition, ImVec2 workSize) {
        return position.x < workPosition.x + workSize.x && position.y < workPosition.y + workSize.y &&
               position.x + size.x > workPosition.x && position.y + std::min(size.y, 32.f) > workPosition.y;
    };
    for (auto *window : context->Windows) {
        if (window->DockId || (window->Flags & (ImGuiWindowFlags_ChildWindow | ImGuiWindowFlags_Popup |
                                                ImGuiWindowFlags_Tooltip | ImGuiWindowFlags_NoSavedSettings)))
            continue;
        bool visible = false;
        if (monitors.empty())
            visible = intersects(window->Pos, window->Size, main->WorkPos, main->WorkSize);
        else
            for (const auto &monitor : monitors)
                visible |= intersects(window->Pos, window->Size, monitor.WorkPos, monitor.WorkSize);
        if (!visible || !std::isfinite(window->Pos.x) || !std::isfinite(window->Pos.y)) {
            ImGui::SetWindowPos(window, {main->WorkPos.x + 35, main->WorkPos.y + 35}, ImGuiCond_Always);
            ImGui::SetWindowSize(
                window,
                {std::min(std::max(200.f, window->Size.x), std::max(200.f, main->WorkSize.x - 70)),
                 std::min(std::max(120.f, window->Size.y), std::max(120.f, main->WorkSize.y - 70))},
                ImGuiCond_Always);
        }
    }
}

void DrawEditorWorkspaceSelector(EditorPreferences &preferences, EditorPanelState &state, bool selected) {
    auto *ctx = ImGui::GetCurrentContext();
    auto *hovered = ctx->HoveredWindow ? ctx->HoveredWindow->RootWindow : nullptr;
    if (!(ctx->CurrentItemFlags & ImGuiItemFlags_Disabled) && !ctx->ActiveId && !ctx->IO.WantTextInput &&
        ctx->OpenPopupStack.empty() && ctx->IO.KeyMods == ImGuiMod_Shift &&
        ImGui::IsKeyPressed(ImGuiKey_Space, false)) {
        if (preferences.Maximized())
            preferences.ToggleMaximize({});
        else if (hovered && hovered->DockNode && !(hovered->Flags & ImGuiWindowFlags_DockNodeHost))
            preferences.ToggleMaximize(hovered->Name);
    }
    if (preferences.Maximized()) {
        if (ImGui::Button("Restore panels"))
            preferences.ToggleMaximize({});
        return;
    }
    const auto label = preferences.WorkspaceName() + "###workspacePreset";
    ImGui::PushStyleVar(ImGuiStyleVar_ButtonTextAlign, {.12f, .5f});
    if (ImGui::Button(label.c_str(), {154 * ctx->IO.FontGlobalScale, 0}))
        ImGui::OpenPopup("Workspace layouts");
    ImGui::PopStyleVar();
    const float arrow = ImGui::GetFontSize();
    ImGui::RenderArrow(ImGui::GetWindowDrawList(),
                       {ImGui::GetItemRectMax().x - 1.25f * arrow, ImGui::GetItemRectMin().y +
                            (ImGui::GetItemRectSize().y - arrow) * .5f},
                       ImGui::GetColorU32(ImGuiCol_Text), ImGuiDir_Down);
    ImGui::SetItemTooltip("Workspaces and saved layouts. Shift+Space over a docked panel to maximize.");
    // Anchor keyboard and mouse opening identically, including with X11
    // platform windows enabled. Scroll the menu on short, high-scale displays.
    const auto *viewport = ImGui::GetMainViewport();
    const auto corner = ImGui::GetItemRectMax();
    ImGui::SetNextWindowViewport(viewport->ID);
    ImGui::SetNextWindowPos(corner, ImGuiCond_Always, {1, 0});
    ImGui::SetNextWindowSizeConstraints({0, 0}, {viewport->WorkSize.x,
        std::max(80.f, viewport->WorkPos.y + viewport->WorkSize.y - corner.y - 5.f)});
    if (ImGui::BeginPopup("Workspace layouts")) {
        if (selected && ImGui::MenuItem("Show selection in Inspector")) {
            state.showInspector = true;
            state.focusCommandWindow = "Inspector";
        }
        preferences.DrawLayoutMenu(state);
        ImGui::EndPopup();
    }
}

void EditorPreferences::DrawLayoutMenu(EditorPanelState &state) {
    if (ImGui::MenuItem("Previous workspace", nullptr, false, HasPrevious(state)))
        QueuePrevious(state);
    ImGui::SeparatorText("Workspaces");
    for (const auto &name : WorkspaceNames()) {
        const bool enabled = CanUseWorkspace(name, state);
        if (ImGui::MenuItem(name.c_str(), nullptr, WorkspaceName() == name, enabled))
            QueueWorkspace(name);
        if (!enabled && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
            ImGui::SetTooltip("Stop Play to use this authoring workspace.");
    }
    ImGui::SeparatorText("Layouts");
    if (ImGui::BeginMenu("Load saved layout", !layouts.empty())) {
        int index = 0;
        for (const auto &layout : layouts) {
            ImGui::PushID(index++);
            if (ImGui::MenuItem(layout.name.c_str(), nullptr, false, CanUseWorkspace(layout.workspace, state)))
                QueueLayout(layout.name);
            ImGui::PopID();
        }
        ImGui::EndMenu();
    }
    if (ImGui::BeginMenu("Save layout...")) {
        char name[129];
        std::snprintf(name, sizeof(name), "%s", m_newName.c_str());
        const bool submit = ImGui::InputText("Name", name, sizeof(name), ImGuiInputTextFlags_EnterReturnsTrue);
        if (ImGui::IsItemEdited() || submit)
            m_newName = name;
        if ((ImGui::Button("Save new") || submit) && SaveLayout(m_newName, state, false, status)) {
            state.status = "Layout saved: " + m_newName;
            m_newName.clear();
            ImGui::CloseCurrentPopup();
        }
        ImGui::Text("%zu / 32 layouts", layouts.size());
        if (!status.empty())
            ImGui::TextWrapped("%s", status.c_str());
        ImGui::EndMenu();
    }
    if (ImGui::BeginMenu("Update saved layout", !layouts.empty())) {
        ImGui::TextDisabled("Replace with current arrangement");
        int index = 0;
        for (const auto &layout : layouts) {
            ImGui::PushID(index++);
            if (ImGui::MenuItem(layout.name.c_str())) {
                const bool saved = SaveLayout(layout.name, state, true, status);
                state.status = saved ? "Layout updated: " + layout.name : status;
            }
            ImGui::PopID();
        }
        ImGui::EndMenu();
    }
    if (ImGui::MenuItem("Recover panels here"))
        RecoverPanels();
    if (ImGui::MenuItem("Reset to Scene defaults"))
        ResetLayout();
    if (ImGui::BeginMenu("Maximize panel")) {
        ImGui::TextDisabled("Shift+Space over a docked panel");
        for (auto *w : ImGui::GetCurrentContext()->Windows) {
            if (!w->WasActive || !w->DockNode || w != w->RootWindow)
                continue;
            if (ImGui::MenuItem(w->Name))
                ToggleMaximize(w->Name);
        }
        ImGui::EndMenu();
    }
}
