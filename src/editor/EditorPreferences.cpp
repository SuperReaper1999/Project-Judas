#include "EditorPreferences.h"
#include "../../third_party/nlohmann/json.hpp"
#include "EditorPanels.h"
#include "EditorTheme.h"
#include "PlatformServices.h"
#include "imgui.h"
#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <stdexcept>
#include <utility>

namespace {
using Json = nlohmann::json;
constexpr size_t maxLayouts = 32, maxWindows = 1024 * 1024, maxFile = 4 * 1024 * 1024;
EditorAppearance ThemeDefaults(bool light) {
    EditorAppearance result;
    result.light = light;
    if (light) {
        result.background = {.94f, .95f, .97f};
        result.text = {.10f, .13f, .17f};
        result.accent = {.06f, .40f, .43f};
        result.secondaryAccent = {.58f, .18f, .47f};
    }
    return result;
}
struct Panel {
    const char *name;
    const char *label;
    bool EditorPanelState::*flag;
};
constexpr Panel panels[] = {
    {"hierarchy", "Hierarchy", &EditorPanelState::showHierarchy},
    {"inspector", "Inspector", &EditorPanelState::showInspector},
    {"scene-view", "Scene view", &EditorPanelState::showSceneView},
    {"game-view", "Game view", &EditorPanelState::showGameView},
    {"console", "Console", &EditorPanelState::showConsole},
    {"judas-tools", "Judas Tools", &EditorPanelState::showJudasTools},
    {"world-regions", "World regions", &EditorPanelState::showWorldRegions},
    {"ui", "UI authoring", &EditorPanelState::showUIDocument},
    {"build", "Build and export", &EditorPanelState::showBuildExport},
    {"assets", "Asset browser", &EditorPanelState::showAssetBrowser},
    {"scripts", "JudasJS tools", &EditorPanelState::showScriptTools},
    {"runtimeInspector", "Runtime Inspector", &EditorPanelState::showRuntimeInspector},
    {"profiler", "Profiler", &EditorPanelState::showProfiler},
    {"scene", "Scene settings", &EditorPanelState::showSceneSettings},
    {"project", "Project settings", &EditorPanelState::showProjectSettings},
    {"terrain", "Terrain tools", &EditorPanelState::showTerrain},
    {"animation", "Animation timeline", &EditorPanelState::showAnimationTimeline},
    {"sprite-animation", "Sprite sheets and frame animation", &EditorPanelState::showSpriteSheetEditor},
    {"tilemaps", "Tilemap painter", &EditorPanelState::showTilemapEditor},
    {"utility-ai", "AI actions and decisions", &EditorPanelState::showUtilityAI},
    {"retarget", "Animation retargeting", &EditorPanelState::showRetarget},
    {"world", "World building", &EditorPanelState::showWorldBuilding},
    {"mods", "Local mods", &EditorPanelState::showMods},
    {"help", "Navigation help", &EditorPanelState::showNavigationHelp}};
float Number(const Json &j, const char *key, float fallback, float low, float high) {
    if (!j.contains(key))
        return fallback;
    if (!j[key].is_number())
        throw std::runtime_error(std::string("Invalid preference: ") + key);
    const auto v = j[key].get<double>();
    if (!std::isfinite(v) || v < low || v > high)
        throw std::runtime_error(std::string("Out-of-range preference: ") + key);
    return static_cast<float>(v);
}
std::array<float, 3> Color(const Json &j, const char *key, std::array<float, 3> fallback) {
    if (!j.contains(key))
        return fallback;
    const auto &a = j[key];
    if (!a.is_array() || a.size() != 3)
        throw std::runtime_error("Invalid theme colour");
    for (size_t i = 0; i < 3; ++i) {
        if (!a[i].is_number())
            throw std::runtime_error("Invalid theme colour");
        const auto v = a[i].get<double>();
        if (!std::isfinite(v) || v < 0 || v > 1)
            throw std::runtime_error("Theme colour must be between zero and one");
        fallback[i] = static_cast<float>(v);
    }
    return fallback;
}
EditorLayoutPreset ReadLayout(const Json &j) {
    if (!j.is_object())
        throw std::runtime_error("Invalid layout");
    EditorLayoutPreset l;
    l.name = j.value("name", std::string{});
    if (l.name.empty() || l.name.find_first_not_of(" \t") == std::string::npos || l.name.size() > 128 ||
        l.name.find_first_of("\r\n") != std::string::npos)
        throw std::runtime_error("Layout names need 1–128 characters, without line breaks");
    l.workspace = j.value("workspace", std::string("Scene"));
    const auto workspaces = EditorPreferences::WorkspaceNames();
    if (std::find(workspaces.begin(), workspaces.end(), l.workspace) == workspaces.end())
        throw std::runtime_error("Unknown editor workspace: " + l.workspace);
    l.dockVersion = j.value("dockVersion", 1u);
    if (l.dockVersion != 1 && l.dockVersion != 2)
        throw std::runtime_error("Unknown docking layout version");
    l.windows = j.value("windows", std::string{});
    if (l.windows.size() > maxWindows || l.windows.find('\0') != std::string::npos)
        throw std::runtime_error("Layout window state is too large or invalid");
    l.panels = j.value("panels", std::vector<std::string>{});
    if (l.panels.size() > std::size(panels))
        throw std::runtime_error("Invalid layout panel list");
    for (const auto &name : l.panels)
        if (std::none_of(std::begin(panels), std::end(panels), [&](auto p) { return name == p.name; }))
            throw std::runtime_error("Unknown layout panel: " + name);
    return l;
}
Json LayoutJson(const EditorLayoutPreset &l) {
    return {{"name", l.name},
            {"panels", l.panels},
            {"windows", l.windows},
            {"workspace", l.workspace},
            {"dockVersion", l.dockVersion}};
}
void ApplyLayout(const EditorLayoutPreset &l, EditorPanelState &state) {
    for (auto p : panels)
        state.*(p.flag) = std::find(l.panels.begin(), l.panels.end(), p.name) != l.panels.end();
}
void ApplyAppearance(const EditorAppearance &a) {
    ImGui::GetStyle() = ImGuiStyle{};
    ApplyEditorTheme();
    if (a.light)
        ImGui::StyleColorsLight();
    auto &s = ImGui::GetStyle();
    EditorSecondaryAccentStorage() = {a.secondaryAccent[0], a.secondaryAccent[1], a.secondaryAccent[2], 1};
    auto &c = s.Colors;
    const auto tint = [&](float amount, float alpha = 1.f) {
        return ImVec4(a.background[0] * (1 - amount) + a.accent[0] * amount,
                      a.background[1] * (1 - amount) + a.accent[1] * amount,
                      a.background[2] * (1 - amount) + a.accent[2] * amount, alpha);
    };
    const auto surface = [&](float lift, float alpha = 1.f) {
        const float direction = a.light ? -1.f : 1.f;
        return ImVec4(std::clamp(a.background[0] + direction * lift, 0.f, 1.f),
                      std::clamp(a.background[1] + direction * lift, 0.f, 1.f),
                      std::clamp(a.background[2] + direction * lift, 0.f, 1.f), alpha);
    };
    // Neutral surfaces establish hierarchy. Saturated accents identify focus
    // and primary actions rather than filling every engineering form.
    c[ImGuiCol_Text] = {a.text[0], a.text[1], a.text[2], 1};
    c[ImGuiCol_TextDisabled] = {a.text[0], a.text[1], a.text[2], .60f};
    c[ImGuiCol_WindowBg] = surface(.035f);
    c[ImGuiCol_ChildBg] = {0,0,0,0};
    c[ImGuiCol_PopupBg] = surface(.055f);
    c[ImGuiCol_Border] = surface(a.light ? .17f : .11f);
    c[ImGuiCol_TitleBg] = surface(.055f);
    c[ImGuiCol_MenuBarBg] = surface(-.012f);
    c[ImGuiCol_TitleBgActive] = surface(.085f);
    c[ImGuiCol_DockingPreview] = tint(1, .35f);
    c[ImGuiCol_DockingEmptyBg] = surface(-.025f);
    c[ImGuiCol_FrameBg] = surface(-.015f);
    c[ImGuiCol_FrameBgHovered] = tint(.10f);
    c[ImGuiCol_FrameBgActive] = tint(.17f);
    c[ImGuiCol_Button] = surface(.10f);
    c[ImGuiCol_ButtonHovered] = tint(.16f);
    c[ImGuiCol_ButtonActive] = tint(.28f);
    c[ImGuiCol_Header] = surface(.075f);
    c[ImGuiCol_HeaderHovered] = tint(.12f);
    c[ImGuiCol_HeaderActive] = tint(.23f);
    c[ImGuiCol_Tab] = surface(.055f);
    c[ImGuiCol_TabHovered] = tint(.16f);
    c[ImGuiCol_TabSelected] = surface(.13f);
    c[ImGuiCol_TabDimmed] = surface(.045f);
    c[ImGuiCol_TabDimmedSelected] = surface(.105f);
    c[ImGuiCol_TabSelectedOverline] = tint(1, .85f);
    c[ImGuiCol_TabDimmedSelectedOverline] = tint(.5f, .6f);
    c[ImGuiCol_CheckMark] = c[ImGuiCol_SliderGrabActive] = c[ImGuiCol_NavCursor] = tint(1);
    c[ImGuiCol_SliderGrab] = tint(.8f);
    c[ImGuiCol_Separator] = surface(.10f);
    c[ImGuiCol_SeparatorHovered] = c[ImGuiCol_SeparatorActive] = tint(.85f);
    c[ImGuiCol_ScrollbarBg] = surface(-.005f);
    c[ImGuiCol_ScrollbarGrab] = surface(.15f);
    c[ImGuiCol_ScrollbarGrabHovered] = surface(.23f);
    c[ImGuiCol_ScrollbarGrabActive] = tint(.5f);
    c[ImGuiCol_TableHeaderBg] = surface(.04f);
    c[ImGuiCol_TableBorderStrong] = surface(.12f);
    c[ImGuiCol_TableBorderLight] = surface(.07f);
    c[ImGuiCol_TextSelectedBg] = tint(.6f, .4f);
    s.ScaleAllSizes(a.scale);
    ImGui::GetIO().FontGlobalScale = a.scale;
}
} // namespace

EditorLayoutPreset EditorPreferences::Capture(const std::string &name, const EditorPanelState &state) const {
    if (Maximized()) {
        auto saved = m_maximized;
        saved.name = name;
        return saved;
    }
    EditorLayoutPreset l;
    l.name = name;
    l.workspace = m_workspace;
    for (auto p : panels)
        if (state.*(p.flag))
            l.panels.emplace_back(p.name);
    size_t bytes = 0;
    const char *ini = ImGui::SaveIniSettingsToMemory(&bytes);
    if (bytes > maxWindows)
        throw std::runtime_error("Too many tool-window settings to save this layout");
    l.windows.assign(ini, bytes);
    return l;
}

bool EditorPreferences::Load(const std::string &text, EditorPanelState &state, std::string &error) {
    error.clear();
    try {
        if (text.size() > maxFile)
            throw std::runtime_error("Editor preferences exceed 4 MiB");
        auto j = Json::parse(text);
        if (!j.is_object())
            throw std::runtime_error("Invalid editor preferences");
        const auto version = j.value("version", 0);
        if (version != 3)
            throw std::runtime_error("Unsupported editor preferences version");
        EditorPreferences next;
        // Storage identity belongs to this preferences owner, not to the
        // serialized appearance/layout payload being replaced.
        next.m_storagePath = m_storagePath;
        next.m_iniPath = m_iniPath;
        EditorLayoutPreset current;
            current = ReadLayout(j.at("current"));
            const auto &a = j.at("appearance");
            const auto mode = a.value("mode", std::string("dark"));
            if (mode != "dark" && mode != "light")
                throw std::runtime_error("Unknown editor theme");
            next.appearance = ThemeDefaults(mode == "light");
            next.appearance.accent = Color(a, "accent", next.appearance.accent);
            next.appearance.secondaryAccent = Color(a, "secondaryAccent", next.appearance.secondaryAccent);
            next.appearance.background = Color(a, "background", next.appearance.background);
            next.appearance.text = Color(a, "text", next.appearance.text);
            next.appearance.scale = Number(a, "scale", 1, .85f, 1.5f);
            const auto &list = j.at("layouts");
            if (!list.is_array() || list.size() > maxLayouts)
                throw std::runtime_error("Too many saved layouts");
            for (const auto &entry : list) {
                auto l = ReadLayout(entry);
                if (std::any_of(next.layouts.begin(), next.layouts.end(),
                                [&](const auto &existing) { return l.name == existing.name; }))
                    throw std::runtime_error("Duplicate saved layout name");
                next.layouts.push_back(std::move(l));
            }
        if (j.contains("updates")) {
            const auto &updates = j.at("updates");
            next.automaticUpdates = updates.at("automaticAtStartup").get<bool>();
            next.updateChannel = updates.at("channel").get<std::string>();
            if (!next.updateChannel.empty() && next.updateChannel != "Alpha" &&
                next.updateChannel != "Beta" && next.updateChannel != "Stable" &&
                next.updateChannel != "Experimental")
                throw std::runtime_error("Unknown update channel");
        }
        ApplyLayout(current, state);
        // Current windows.ini remains the normal window store. Named layouts
        // carry their own snapshots and are restored only when explicitly chosen.
        *this = std::move(next);
        if (ImGui::GetCurrentContext() && !m_iniPath.empty())
            ImGui::GetIO().IniFilename = m_iniPath.c_str();
        // First launch with the compact shell. Start with Scene visible instead
        // of restoring the old permanent lower rail. Later launches restore normally.
        if (current.dockVersion == 1) {
            QueueWorkspace("Scene");
            m_saveAfterLayout = false;
            return true;
        }
        m_workspace = current.workspace;
        m_pendingLayout = std::move(current);
        m_layoutPending = true;
        return true;
    } catch (const std::exception &e) {
        error = e.what();
        return false;
    }
}

std::string EditorPreferences::Serialize(const EditorPanelState &state) const {
    Json saved = Json::array();
    for (const auto &l : layouts)
        saved.push_back(LayoutJson(l));
    return Json{{"version", 3},
                {"current", LayoutJson(Capture("Current", state))},
                {"appearance",
                 {{"mode", appearance.light ? "light" : "dark"},
                  {"accent", appearance.accent},
                  {"background", appearance.background},
                  {"text", appearance.text},
                  {"scale", appearance.scale},
                  {"secondaryAccent", appearance.secondaryAccent}}},
                {"updates", {{"automaticAtStartup", automaticUpdates}, {"channel", updateChannel}}},
                {"layouts", saved}}
               .dump(2) +
           "\n";
}

bool EditorPreferences::SaveFile(const std::string &path, const EditorPanelState &state,
                                 std::string &error) const {
    std::string staged;
    try {
        const auto bytes = Serialize(state);
        if (bytes.size() > maxFile)
            throw std::runtime_error(
                "Saved layouts exceed the 4 MiB preference budget; delete unused layouts");
        EditorPreferences validated;
        EditorPanelState scratch;
        if (!validated.Load(bytes, scratch, error))
            throw std::runtime_error("Preferences could not be saved: " + error);
        staged = CreateImportStagingFile(std::filesystem::u8path(path));
        std::ofstream file(staged, std::ios::binary);
        file << bytes;
        file.close();
        if (!file)
            throw std::runtime_error("Cannot write editor preferences");
        if (std::filesystem::exists(path))
            std::filesystem::copy_file(path, path + ".bak",
                                       std::filesystem::copy_options::overwrite_existing);
        ReplaceStagedFile(staged, path);
        error.clear();
        return true;
    } catch (const std::exception &e) {
        if (!staged.empty()) {
            std::error_code ignored;
            std::filesystem::remove(staged, ignored);
        }
        error = e.what();
        return false;
    }
}

bool EditorPreferences::SaveLayout(const std::string &name, const EditorPanelState &state, bool replace,
                                   std::string &error) {
    try {
        if (Maximized())
            throw std::runtime_error("Restore the panel before saving a layout.");
        auto l = ReadLayout(LayoutJson(Capture(name, state)));
        auto found =
            std::find_if(layouts.begin(), layouts.end(), [&](const auto &x) { return x.name == name; });
        if (found != layouts.end()) {
            if (!replace)
                throw std::runtime_error("Name already exists. Update the saved layout, "
                                         "or choose another name");
            *found = std::move(l);
        } else {
            if (layouts.size() >= maxLayouts)
                throw std::runtime_error("Maximum 32 saved layouts");
            layouts.push_back(std::move(l));
        }
        m_selected = name;
        m_saveRequested = true;
        error.clear();
        return true;
    } catch (const std::exception &e) {
        error = e.what();
        return false;
    }
}
bool EditorPreferences::DeleteLayout(const std::string &name) {
    const auto old = layouts.size();
    layouts.erase(
        std::remove_if(layouts.begin(), layouts.end(), [&](const auto &l) { return l.name == name; }),
        layouts.end());
    if (old != layouts.size()) {
        m_saveRequested = true;
        m_selected.clear();
        return true;
    }
    return false;
}
bool EditorPreferences::QueueLayout(const std::string &name) {
    for (const auto &l : layouts)
        if (l.name == name) {
            m_selected = name;
            m_pendingLayout = l;
            m_layoutPending = true;
            m_saveAfterLayout = true;
            return true;
        }
    return false;
}
bool EditorPreferences::CanUseWorkspace(const std::string &name, const EditorPanelState &state) {
    return state.mode == EditorMode::Edit ||
           (name != "Audio" && name != "UI" && name != "Materials" && name != "World Building");
}

bool EditorPreferences::HasPrevious(const EditorPanelState &state) const {
    return !m_previous.name.empty() && CanUseWorkspace(m_previous.workspace, state);
}

bool EditorPreferences::QueuePrevious(const EditorPanelState &state) {
    if (!HasPrevious(state))
        return false;
    m_pendingLayout = m_previous;
    m_layoutPending = m_saveAfterLayout = true;
    return true;
}

void EditorPreferences::ToggleMaximize(const std::string &window) {
    if (Maximized()) {
        m_pendingLayout = m_maximized;
        m_layoutPending = m_restore = true;
    } else if (!window.empty()) {
        m_zoomTarget = window;
    }
}

std::string EditorPreferences::TakeMaximizeRequest() {
    return std::exchange(m_zoomTarget, {});
}

void EditorPreferences::RecoverPanels() {
    QueueWorkspace(m_workspace);
    m_recover = true;
}

void EditorPreferences::ResetLayout() {
    QueueWorkspace("Scene");
}
void EditorPreferences::ApplyPending(EditorPanelState &state) {
    if (m_appearancePending) {
        ApplyAppearance(appearance);
        m_appearancePending = false;
    }
    if (m_layoutPending && m_saveAfterLayout && !CanUseWorkspace(m_pendingLayout.workspace, state)) {
        status = "Stop Play to use this authoring workspace.";
        m_layoutPending = m_saveAfterLayout = m_recover = false;
    }
    if (m_layoutPending || !m_zoomTarget.empty()) {
        try {
            if (m_layoutPending) {
                m_zoomTarget.clear();
                if (m_saveAfterLayout && !m_restore)
                    m_previous = Capture("Previous", state);
                m_maximized = {};
            } else {
                m_maximized = Capture("Restore", state);
            }
        } catch (const std::exception &e) {
            status = e.what();
            m_zoomTarget.clear();
            m_layoutPending = m_saveAfterLayout = m_recover = m_restore = false;
            return;
        }
    }
    if (m_layoutPending) {
        ApplyLayout(m_pendingLayout, state);
        if (m_recover)
            state.status = "Panels brought back. Previous workspace restores the prior arrangement.";
        else if (m_saveAfterLayout && !m_restore)
            state.status = "Workspace: " + m_pendingLayout.workspace + " / " + m_pendingLayout.name;
        m_workspace = m_pendingLayout.workspace;
        if (!m_restore && m_workspace == "Audio")
            state.projectSettingsPage = 4;
        m_dockRebuildRequested = m_pendingLayout.windows.empty();
        if (m_workspace == "Materials" && state.showAssetBrowser && !m_restore)
            state.selectModelImportTools = true;
        if (!m_dockRebuildRequested)
            ImGui::LoadIniSettingsFromMemory(m_pendingLayout.windows.data(), m_pendingLayout.windows.size());
        m_layoutPending = m_restore = false;
        if (m_saveAfterLayout)
            m_saveRequested = true;
        m_saveAfterLayout = false;
    }
}
bool EditorPreferences::ConsumeSaveRequest() {
    const bool requested = m_saveRequested;
    m_saveRequested = false;
    return requested;
}

void EditorPreferences::Draw(EditorPanelState &state) {
    if (!state.showEditorPreferences)
        return;
    ImGui::SetNextWindowSize({560, 610}, ImGuiCond_FirstUseEver);
    if (ImGui::Begin("Editor preferences", &state.showEditorPreferences)) {
        ImGui::TextWrapped("Editor-only settings, shared across your projects. Game UI and project "
                           "settings are unaffected.");
        if (ImGui::BeginTabBar("preferences")) {
            if (ImGui::BeginTabItem("Appearance")) {
                int mode = appearance.light ? 1 : 0;
                if (ImGui::Combo("Theme", &mode, "Dark\0Light\0")) {
                    const auto scale = appearance.scale;
                    appearance = ThemeDefaults(mode == 1);
                    appearance.scale = scale;
                    m_appearancePending = true;
                }
                m_appearancePending |= ImGui::ColorEdit3("Accent", appearance.accent.data());
                m_appearancePending |=
                    ImGui::ColorEdit3("Secondary accent", appearance.secondaryAccent.data());
                m_appearancePending |= ImGui::ColorEdit3("Background", appearance.background.data());
                m_appearancePending |= ImGui::ColorEdit3("Text", appearance.text.data());
                m_appearancePending |= ImGui::SliderFloat("UI scale", &appearance.scale, .85f, 1.5f, "%.2fx");
                int presetIndex = 0;
                for (auto preset : {std::array<float, 3>{.30f, .70f, .69f},
                                    {.56f, .35f, .88f},
                                    {.18f, .52f, .92f},
                                    {.83f, .42f, .16f}}) {
                    ImGui::PushID(presetIndex++);
                    if (ImGui::ColorButton("Accent preset", {preset[0], preset[1], preset[2], 1})) {
                        appearance.accent = preset;
                        m_appearancePending = true;
                    }
                    ImGui::PopID();
                    ImGui::SameLine();
                }
                ImGui::NewLine();
                ImGui::TextWrapped("Colours preview immediately. Save preferences, or close the "
                                   "editor normally, to keep them.");
                if (ImGui::Button("Reset appearance")) {
                    appearance = EditorAppearance{};
                    m_appearancePending = true;
                }
                ImGui::EndTabItem();
            }
            if (ImGui::BeginTabItem("Layouts")) {
                ImGui::TextWrapped("Drag panel tabs to dock, split or float tools. Save a named "
                                   "layout to keep your arrangement. Reset recovers hidden or "
                                   "off-screen tools without changing your project.");
                if (ImGui::BeginCombo("Workspace", m_workspace.c_str())) {
                    for (const auto &name : WorkspaceNames())
                        if (ImGui::Selectable(name.c_str(), name == m_workspace,
                                              CanUseWorkspace(name, state) ? 0 : ImGuiSelectableFlags_Disabled))
                            QueueWorkspace(name);
                    ImGui::EndCombo();
                }
                ImGui::TextUnformatted("Visible panels");
                if (ImGui::BeginTable("visibleTools", 2)) {
                    for (auto p : panels) {
                        ImGui::TableNextColumn();
                        ImGui::Checkbox(p.label, &(state.*(p.flag)));
                    }
                    ImGui::EndTable();
                }
                if (ImGui::BeginCombo("Saved layout",
                                      m_selected.empty() ? "Choose a layout" : m_selected.c_str())) {
                    for (const auto &l : layouts)
                        if (ImGui::Selectable(l.name.c_str(), m_selected == l.name))
                            m_selected = l.name;
                    ImGui::EndCombo();
                }
                ImGui::BeginDisabled(m_selected.empty());
                if (ImGui::Button("Apply selected"))
                    QueueLayout(m_selected);
                ImGui::SameLine();
                if (ImGui::Button("Update selected"))
                    SaveLayout(m_selected, state, true, status);
                ImGui::SameLine();
                if (ImGui::Button("Delete selected"))
                    ImGui::OpenPopup("Delete layout?");
                ImGui::EndDisabled();
                if (ImGui::BeginPopupModal("Delete layout?", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
                    ImGui::Text("Delete '%s'?", m_selected.c_str());
                    if (ImGui::Button("Delete")) {
                        DeleteLayout(m_selected);
                        ImGui::CloseCurrentPopup();
                    }
                    ImGui::SameLine();
                    if (ImGui::Button("Cancel"))
                        ImGui::CloseCurrentPopup();
                    ImGui::EndPopup();
                }
                char name[129];
                std::snprintf(name, sizeof(name), "%s", m_newName.c_str());
                const bool submit = ImGui::InputText("New layout name", name, sizeof(name),
                                                     ImGuiInputTextFlags_EnterReturnsTrue);
                if (ImGui::IsItemEdited() || submit)
                    m_newName = name;
                if ((ImGui::Button("Save as new layout") || submit) &&
                    SaveLayout(m_newName, state, false, status)) {
                    state.status = "Layout saved: " + m_newName;
                    m_newName.clear();
                }
                if (ImGui::Button("Reset panel layout"))
                    ResetLayout();
                ImGui::EndTabItem();
            }
            if (ImGui::BeginTabItem("Updates")) {
                ImGui::Checkbox("Check for updates at startup", &automaticUpdates);
                const char *names[] = {"Installed build channel", "Alpha", "Beta", "Stable (GA only)",
                                       "Experimental (opt in)"};
                const char *values[] = {"", "Alpha", "Beta", "Stable", "Experimental"};
                int selected = 0;
                for (int i = 1; i < 5; ++i)
                    if (updateChannel == values[i])
                        selected = i;
                if (ImGui::Combo("Update channel", &selected, names, 5))
                    updateChannel = values[selected];
                ImGui::TextWrapped("Notification only. No automatic installation or project changes. Manual "
                                   "checks are in Help. Stable is reserved for GA; Alpha is not stable.");
                ImGui::EndTabItem();
            }
            ImGui::EndTabBar();
        }
        ImGui::Separator();
        if (ImGui::Button("Save preferences"))
            m_saveRequested = true;
        if (!status.empty())
            ImGui::TextWrapped("%s", status.c_str());
    }
    ImGui::End();
}

std::vector<std::string> EditorPreferences::WorkspaceNames() {
    return {"Scene", "Playtest", "World Building", "Scripting", "Materials", "Animation", "UI", "Audio"};
}

bool EditorPreferences::QueueWorkspace(const std::string &name) {
    const auto names = WorkspaceNames();
    if (std::find(names.begin(), names.end(), name) == names.end())
        return false;
    m_pendingLayout = EditorLayoutPreset{};
    m_pendingLayout.name = name;
    m_pendingLayout.workspace = name;
    m_pendingLayout.panels = {"hierarchy", "inspector", "scene-view", "game-view"};
    if (name != "Scene" && name != "World Building") {
        m_pendingLayout.panels.emplace_back("assets");
        m_pendingLayout.panels.emplace_back("console");
    }
    if (name == "Playtest")
        m_pendingLayout.panels.emplace_back("profiler");
    if (name == "World Building") {
        m_pendingLayout.panels.emplace_back("world");
        m_pendingLayout.panels.emplace_back("terrain");
    }
    if (name == "Scripting") {
        m_pendingLayout.panels.emplace_back("scripts");
        m_pendingLayout.panels.emplace_back("judas-tools");
    }
    if (name == "Animation")
        m_pendingLayout.panels.emplace_back("animation");
    if (name == "Audio")
        m_pendingLayout.panels.emplace_back("project");
    if (name == "UI")
        m_pendingLayout.panels.emplace_back("ui");
    m_layoutPending = true;
    m_saveAfterLayout = true;
    return true;
}

bool EditorPreferences::ConsumeDockRebuild(std::string &name) {
    if (!m_dockRebuildRequested)
        return false;
    name = m_workspace;
    m_recover = false;
    m_dockRebuildRequested = false;
    return true;
}
