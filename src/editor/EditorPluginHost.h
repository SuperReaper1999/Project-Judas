#pragma once
#include "JudasEditorPlugin.h"
#include <string>
#include <functional>

// One explicitly selected trusted library. No code or pointers from the
// library are stored in the panel registry.
class EditorPluginHost {
  public:
    EditorPluginHost() = default;
    EditorPluginHost(const EditorPluginHost &) = delete;
    EditorPluginHost &operator=(const EditorPluginHost &) = delete;
    ~EditorPluginHost();
    void Configure(const char *absolutePath, const std::string &id = {});
    bool Configured() const { return !path.empty(); }
    const std::string &WindowName() const { return window; }
    bool Enabled() const { return instance != nullptr; }
    bool Visible() const { return visible && Enabled(); }
    const std::string &Error() const { return error; }
    bool Enable();
    bool Reload();
    void Disable();
    enum class Action { None, Enable, Disable, Reload };
    Action DrawMenu(const char *label, const std::string &blocker);
    bool NeedsSelection() const {
        return visible && Enabled() && plugin->abi != JUDAS_EDITOR_PLUGIN_ABI;
    }
    void ShowPanel(bool show) { visible = Enabled() && show; }
    bool ProcessPanel() const { return Enabled() && plugin->abi == JUDAS_EDITOR_PROCESS_ABI; }
    bool SimulationPanel() const { return Enabled() && plugin->abi == JUDAS_EDITOR_SIMULATION_ABI; }
    std::function<void()> beforeUnload;
    bool AuthorPanel() const { return Enabled() && plugin->abi == JUDAS_EDITOR_AUTHOR_ABI; }
    const JudasInspectorTool &Tool() const { return tool; }
    bool AudioPanel() const { return Enabled() && plugin->abi == JUDAS_EDITOR_AUDIO_ABI; }
    bool DrawPanel(JudasPanelUI *extension = nullptr);

  private:
    JudasInspectorTool tool{};
    std::string path, error, window, suffix;
    void *library = nullptr;
    const JudasEditorPlugin *plugin = nullptr;
    void *instance = nullptr;
    bool visible = false;
};
