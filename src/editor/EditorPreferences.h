#pragma once
#include <array>
#include <string>
#include <vector>

struct EditorPanelState;

struct EditorAppearance {
    bool light = false;
    std::array<float, 3> accent{.52f, .89f, .76f};
    std::array<float, 3> secondaryAccent{.47f, .72f, .94f};
    std::array<float, 3> background{.054f, .080f, .105f};
    std::array<float, 3> text{.90f, .93f, .96f};
    float scale = 1;
};

struct EditorLayoutPreset {
    std::string name, windows;
    std::string workspace = "Scene";
    unsigned dockVersion = 2;
    // Stable preference names, independent of scene/component serialization.
    std::vector<std::string> panels;
};

// User-owned editor configuration. Never stored in a game project/export.
class EditorPreferences {
  public:
    EditorAppearance appearance;
    bool automaticUpdates = true;
    std::string updateChannel; // Empty: installed build channel, never an implicit Experimental opt-in.
    std::vector<EditorLayoutPreset> layouts;
    void LoadUserSettings(EditorPanelState &);
    void SaveUserSettings(const EditorPanelState &);
    bool Load(const std::string &json, EditorPanelState &, std::string &error);
    std::string Serialize(const EditorPanelState &) const;
    bool SaveFile(const std::string &path, const EditorPanelState &, std::string &error) const;
    bool SaveLayout(const std::string &name, const EditorPanelState &, bool replace, std::string &error);
    bool DeleteLayout(const std::string &name);
    bool QueueLayout(const std::string &name);
    void ResetLayout();
    static bool CanUseWorkspace(const std::string &, const EditorPanelState &);
    bool QueuePrevious(const EditorPanelState &);
    bool HasPrevious(const EditorPanelState &) const;
    void ToggleMaximize(const std::string &window);
    bool Maximized() const { return !m_maximized.windows.empty(); }
    std::string TakeMaximizeRequest();
    bool Recovering() const { return m_recover; }
    void RecoverPanels();
    void DrawLayoutMenu(EditorPanelState &);
    static std::vector<std::string> WorkspaceNames();
    bool QueueWorkspace(const std::string &name);
    const std::string &WorkspaceName() const {
        return m_workspace;
    }
    bool ConsumeDockRebuild(std::string &name);
    void ApplyPending(EditorPanelState &); // between frames, before NewFrame
    void Draw(EditorPanelState &);
    void RefreshAppearance() {
        m_appearancePending = true;
    }
    bool ConsumeSaveRequest();
    std::string status;

  private:
    std::string m_storagePath, m_iniPath;
    EditorLayoutPreset Capture(const std::string &, const EditorPanelState &) const;
    // Session-only snapshots. Neither consumes a named preset slot.
    EditorLayoutPreset m_pendingLayout, m_previous, m_maximized;
    std::string m_zoomTarget;
    bool m_restore = false, m_recover = false;
    bool m_layoutPending = false, m_appearancePending = true, m_saveRequested = false,
         m_saveAfterLayout = false;
    std::string m_selected, m_newName = "My layout", m_workspace = "Scene";
    bool m_dockRebuildRequested = false;
};
