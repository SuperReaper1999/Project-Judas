#include "EditorPluginHost.h"
#include <algorithm>
#include "imgui.h"
#include <dlfcn.h>
#include <cfloat>
#include <utility>

EditorPluginHost::~EditorPluginHost() {
    Disable();
}

void EditorPluginHost::Configure(const char *absolutePath, const std::string &id) {
    Disable();
    error.clear();
    suffix = id.empty() ? "###judas.external.panel" : "###judas.external.plugin." + id;
    path = absolutePath ? absolutePath : "";
}

bool EditorPluginHost::Enable() {
    if (Enabled())
        return true;
    error.clear();
    if (path.empty() || path.front() != '/') {
        error = "Choose an absolute path to a trusted editor plugin.";
        return false;
    }
    library = dlopen(path.c_str(), RTLD_NOW | RTLD_LOCAL);
    if (!library) {
        error = dlerror();
        return false;
    }
    auto query = reinterpret_cast<decltype(&judas_editor_plugin)>(dlsym(library, "judas_editor_plugin"));
    try {
        if (!query)
            error = "Missing judas_editor_plugin entry point.";
        else if (!(plugin = query()) || (plugin->abi != JUDAS_EDITOR_PLUGIN_ABI &&
                                       plugin->abi != JUDAS_EDITOR_SELECTION_ABI &&
                                       plugin->abi != JUDAS_EDITOR_AUDIO_ABI &&
                                       plugin->abi != JUDAS_EDITOR_SIMULATION_ABI &&
                                       plugin->abi != JUDAS_EDITOR_AUTHOR_ABI &&
                                       plugin->abi != JUDAS_EDITOR_PROCESS_ABI) ||
                 plugin->size != sizeof(JudasEditorPlugin))
            error = "Incompatible editor plugin. Expected ABI 1, 2, 3, 4, 5 or 6.";
        else if (!plugin->title || !*plugin->title || !plugin->create || !plugin->draw || !plugin->destroy)
            error = "Incomplete editor plugin descriptor.";
        else {
            if (plugin->abi == JUDAS_EDITOR_AUTHOR_ABI) {
                auto queryTool = reinterpret_cast<decltype(&judas_editor_tool_v1)>(
                    dlsym(library, "judas_editor_tool_v1"));
                if (queryTool) {
                    const auto *t = queryTool();
                    if (!t || t->version != JUDAS_COMPONENT_SERVICE_V1 || ((t->required | t->writable) & ~255u))
                        error = "Invalid Inspector tool descriptor.";
                    else tool = *t;
                }
            }
            window = std::string(plugin->title) + suffix;
            if (error.empty() && !(instance = plugin->create()))
                error = "Plugin initialization failed.";
        }
    } catch (...) {
        error = "Plugin threw during initialization.";
    }
    // Exception objects must be destroyed before unloading their code.
    if (!Enabled())
        Disable();
    visible = Enabled();
    return visible;
}

bool EditorPluginHost::Reload() {
    if (!Enabled())
        return false;
    Disable();
    return error.empty() && Enable();
}

void EditorPluginHost::Disable() {
    visible = false;
    if (instance && beforeUnload)
        beforeUnload();
    if (auto *state = std::exchange(instance, nullptr)) {
        try {
            plugin->destroy(state);
        } catch (...) {
            error = "Plugin threw during shutdown.";
        }
    }
    tool = {};
    plugin = nullptr;
    if (library && dlclose(std::exchange(library, nullptr)) != 0)
        error = dlerror();
}

bool EditorPluginHost::DrawPanel(JudasPanelUI *extension) {
    if (!visible || !Enabled() || (NeedsSelection() && !extension))
        return false;
    static const JudasPanelUI ui{
        [](const char *text) { ImGui::TextUnformatted(text); },
        [](const char *label) -> int { return ImGui::Button(label); }};
    bool ok = true;
    if (AuthorPanel()) {
        // Wrapped instructions cannot supply a useful automatic window width.
        const auto space = ImGui::GetMainViewport()->WorkSize;
        const float em = ImGui::GetFontSize();
        ImGui::SetNextWindowSize({std::min(32 * em, space.x * .85f),
                                  std::min(23 * em, space.y * .7f)}, ImGuiCond_FirstUseEver);
        ImGui::SetNextWindowSizeConstraints({std::min(21 * em, space.x * .75f),
                                             ImGui::GetFrameHeight() * 6}, {FLT_MAX, FLT_MAX});
    }
    if (SimulationPanel() || ProcessPanel())
        ImGui::SetNextWindowSizeConstraints({ImGui::GetFontSize() * 19, ImGui::GetFrameHeight() * 7},
                                           {FLT_MAX, FLT_MAX});
    if (ImGui::Begin(window.c_str(), &visible, ImGuiWindowFlags_HorizontalScrollbar)) {
        ImGui::PushTextWrapPos(0);
        try {
            if (extension) {
                *extension = ui;
                ok = plugin->draw(instance, extension) != 0;
            } else {
                ok = plugin->draw(instance, &ui) != 0;
            }
        } catch (...) {
            ok = false;
        }
        ImGui::PopTextWrapPos();
    }
    ImGui::End();
    if (!ok) {
        error = "Plugin panel failed and was disabled.";
        Disable();
    }
    return ok;
}
