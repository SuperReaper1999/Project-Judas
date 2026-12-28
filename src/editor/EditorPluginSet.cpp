#include "EditorPluginSet.h"
#include "EditorPluginComponents.h"
#include "EditorDocument.h"
#include "EditorPanels.h"
#include "../../third_party/nlohmann/json.hpp"
#include "imgui.h"
#include <algorithm>
#include <cstring>
#include <cstdlib>
#include <filesystem>
#include <stdexcept>

namespace {
using Json = nlohmann::json;

unsigned Version(const Json &value) {
    if (!value.is_number_unsigned() || value.get<uint64_t>() > 65535 || value == 0)
        throw std::invalid_argument("Plugin versions must be integers from 1 to 65535.");
    return value.get<unsigned>();
}

bool SameLibrary(const std::string &a, const std::string &b) {
    namespace fs = std::filesystem;
    std::error_code ec;
    return fs::path(a).lexically_normal() == fs::path(b).lexically_normal() || fs::equivalent(a, b, ec);
}
} // namespace

EditorPluginSet::~EditorPluginSet() {
    Shutdown();
}

EditorPluginSet::Entry *EditorPluginSet::Find(const std::string &id) const {
    for (const auto &entry : entries)
        if (entry->id == id)
            return entry.get();
    return nullptr;
}

bool EditorPluginSet::Configured() const {
    return !error.empty() || (!entries.empty() && entries.front()->host.Configured());
}

void EditorPluginSet::Configure(const char *single, const char *list) {
    Shutdown();
    order.clear();
    entries.clear();
    error.clear();
    try {
        if (!list || !*list) {
            auto &legacy = entries.emplace_back(std::make_unique<Entry>());
            legacy->host.Configure(single);
            order.push_back(legacy.get());
        } else {
            if (single && *single)
                throw std::invalid_argument("Set only one of JUDAS_EDITOR_PLUGIN and JUDAS_EDITOR_PLUGINS.");
            if (std::strlen(list) > 16384)
                throw std::invalid_argument("Plugin list exceeds 16 KiB.");
            std::vector<std::string> fields[4];
            const auto config = Json::parse(list, [&](int depth, Json::parse_event_t event, Json &value) {
                if (depth > 4)
                    throw std::invalid_argument("Unexpected nested plugin configuration.");
                if (event == Json::parse_event_t::object_start && depth < 3)
                    fields[depth + 1].clear();
                if (event == Json::parse_event_t::key && depth < 4) {
                    auto &keys = fields[depth];
                    auto key = value.get<std::string>();
                    if (std::find(keys.begin(), keys.end(), key) != keys.end())
                        throw std::invalid_argument("Duplicate plugin field: " + key);
                    keys.push_back(key);
                }
                return true;
            });
            if (!config.is_array() || config.empty() || config.size() > 8)
                throw std::invalid_argument("Expected a list of 1 to 8 plugins.");
            for (const auto &item : config) {
                if (!item.is_object() || !item.contains("id") || !item.contains("path") ||
                    item.size() != 2 + item.count("version") + item.count("requires"))
                    throw std::invalid_argument("Expected id, path and optional version and requires.");
                auto id = item.at("id").get<std::string>();
                auto path = item.at("path").get<std::string>();
                if (id.empty() || id.size() > 64 ||
                    id.find_first_not_of("abcdefghijklmnopqrstuvwxyz0123456789._-") != std::string::npos)
                    throw std::invalid_argument("Expected a lowercase plugin ID of 1-64 letters, digits, ._-");
                if (Find(id))
                    throw std::invalid_argument("Duplicate plugin ID: " + id);
                if (path.empty() || path.front() != '/' || path.find('\0') != std::string::npos)
                    throw std::invalid_argument("Expected an absolute library path for " + id);
                for (const auto &other : entries)
                    if (SameLibrary(other->path, path))
                        throw std::invalid_argument("Duplicate library: " + other->id + " and " + id);
                auto &entry = entries.emplace_back(std::make_unique<Entry>());
                entry->id = id;
                entry->path = path;
                if (item.contains("version"))
                    entry->version = Version(item.at("version"));
                entry->host.Configure(path.c_str(), id);
            }
            for (size_t i = 0; i < entries.size(); ++i) {
                if (!config[i].contains("requires"))
                    continue;
                const auto &deps = config[i].at("requires");
                if (!deps.is_object())
                    throw std::invalid_argument("Expected a map of dependency IDs to versions.");
                auto &entry = *entries[i];
                for (auto it = deps.begin(); it != deps.end(); ++it) {
                    auto *dep = Find(it.key());
                    const auto version = Version(it.value());
                    if (!dep)
                        throw std::invalid_argument(entry.id + " missing dependency: " + it.key());
                    if (dep->version != version)
                        throw std::invalid_argument(entry.id + " requires " + dep->id + " version " +
                                                    std::to_string(version));
                    entry.dependencies.push_back(dep);
                }
            }
            // Stable topological draw order and reverse shutdown, including diamonds.
            auto added = [&](Entry *e) { return std::find(order.begin(), order.end(), e) != order.end(); };
            while (order.size() != entries.size()) {
                auto count = order.size();
                for (const auto &e : entries)
                    if (!added(e.get()) && std::all_of(e->dependencies.begin(), e->dependencies.end(), added))
                        order.push_back(e.get());
                if (order.size() == count)
                    throw std::invalid_argument("Dependency cycle blocks " +
                        (*std::find_if(entries.begin(), entries.end(), [&](const auto &e) { return !added(e.get()); }))->id);
            }
        }
        // Operator configuration is read once, before any library is opened.
        if (const char *config = std::getenv("JUDAS_EDITOR_WORKER"); config && *config && list && *list) {
            if (std::strlen(config) > 8192)
                throw std::invalid_argument("Worker configuration exceeds 8 KiB.");
            const auto worker = Json::parse(config);
            if (!worker.is_object() || worker.size() != 2 || !worker.contains("owner") || !worker.contains("argv"))
                throw std::invalid_argument("Expected worker owner and argv.");
            auto *owner = Find(worker.at("owner").get<std::string>());
            if (!owner)
                throw std::invalid_argument("Unknown worker owner.");
            owner->process.Configure(worker.at("argv").get<std::vector<std::string>>());
        }
        for (auto *entry : order)
            entry->host.beforeUnload = [this, entry] { Retire(*entry); };
    } catch (const std::exception &e) {
        order.clear();
        entries.clear();
        error = e.what();
    }
}

std::string EditorPluginSet::Blocker(const Entry &entry) const {
    if (!entry.host.Enabled()) {
        for (auto *dep : entry.dependencies)
            if (!dep->host.Enabled())
                return "Enable " + dep->id + " first.";
    } else {
        for (auto *other : order)
            if (other->host.Enabled() &&
                std::find(other->dependencies.begin(), other->dependencies.end(), &entry) != other->dependencies.end())
                return "Disable " + other->id + " first.";
    }
    return {};
}

bool EditorPluginSet::Act(Entry &entry, EditorPluginHost::Action action) {
    using Action = EditorPluginHost::Action;
    if (action == Action::None || !Blocker(entry).empty())
        return false;
    if (action == Action::Disable) {
        entry.host.Disable();
        return true;
    }
    return action == Action::Enable ? entry.host.Enable() : entry.host.Reload();
}

void EditorPluginSet::Retire(Entry &entry) {
    // A failing draw cannot wait for an operator. Stop dependent panels before
    // destroying their provider. Other branches retain their jobs and state.
    for (auto it = order.rbegin(); it != order.rend(); ++it) {
        auto &child = **it;
        if (child.host.Enabled() &&
            std::find(child.dependencies.begin(), child.dependencies.end(), &entry) != child.dependencies.end())
            child.host.Disable();
    }
    entry.selection.ResetAuthor();
    entry.simulation.Reset();
    entry.process.Reset();
}

void EditorPluginSet::DrawMenu() {
    if (!Configured())
        return;
    const bool legacy = !entries.empty() && entries.front()->id.empty();
    if (!legacy && !ImGui::BeginMenu("Editor plugins"))
        return;
    if (!error.empty())
        ImGui::TextUnformatted(error.c_str());
    for (auto *e : order) {
        auto action = e->host.DrawMenu(legacy ? "Editor plugin" : e->id.c_str(), Blocker(*e));
        if (action != EditorPluginHost::Action::None)
            Act(*e, action);
    }
    if (!legacy)
        ImGui::EndMenu();
}

namespace {
std::string ToolBlocker(const EditorPluginHost &host, const EditorContext &c) {
    if (!host.Enabled() || !host.Tool().version) return "Enable the plugin first.";
    if (const char *why = PluginComponents::Blocker(c)) return why;
    auto *o = c.document.SelectedObject();
    if (!o || c.document.Selection().size() != 1) return "Select one object first.";
    auto view = PluginComponents::Describe(*o, c.document.GetScene());
    if (view.reason) return view.reason;
    if (host.Tool().required & ~view.present) return "The selected object lacks a required component.";
    if (host.Tool().writable & ~view.writable) return "This object's component type, scale or motion is incompatible.";
    return {};
}
}

bool EditorPluginSet::OpenTool(const std::string &id, EditorContext &c) {
    auto *e = Find(id);
    return e && ToolBlocker(e->host,c).empty() && Reveal(id,c.panels.focusCommandWindow);
}

void EditorPluginSet::DrawInspector(EditorContext &c) {
    for (auto *e : order) {
        if (!e->host.Enabled() || !e->host.Tool().version) continue;
        const auto &title = e->host.WindowName();
        const auto why = ToolBlocker(e->host,c);
        ImGui::BeginDisabled(!why.empty());
        const auto label = "Open " + title.substr(0,title.find("###")) + "###plugin.tool." + e->id;
        if (ImGui::Button(label.c_str(),{-1,0})) OpenTool(e->id,c);
        ImGui::EndDisabled();
        if (!why.empty() && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
            ImGui::SetTooltip("%s", why.c_str());
    }
}

void EditorPluginSet::AppendActions(std::vector<EditorAction> &actions, const EditorContext &c) const {
    for (const auto *entry : order) {
        if (!entry->host.Enabled()) continue;
        const auto &window = entry->host.WindowName();
        auto label = window.substr(0, window.find("###"));
        if (!entry->id.empty()) label += " (" + entry->id + ")";
        if (entry->host.Tool().version)
            actions.push_back({"tool." + entry->id, "Inspect with " + label, "Open for the current selection.",
                               "Inspector", entry->id, ToolBlocker(entry->host,c)});
        actions.push_back({"plugin." + entry->id, "Open " + label, "Show this enabled plugin panel.",
                           "Plugins", entry->id, {}});
    }
}

bool EditorPluginSet::Reveal(const std::string &id, std::string &focus) {
    for (auto *entry : order) {
        if (entry->id != id || !entry->host.Enabled()) continue;
        entry->host.ShowPanel(true);
        focus = entry->host.WindowName();
        return true;
    }
    return false;
}

void EditorPluginSet::Draw(EditorContext &context) {
    for (size_t i = 0; i < order.size(); ++i) {
        auto *e = order[i];
        if (!e->host.Enabled())
            continue;
        if (!e->id.empty() && e->host.Visible()) {
            const auto &view = *ImGui::GetMainViewport();
            ImGui::SetNextWindowPos({view.Pos.x + view.Size.x * (.06f + .30f * (i % 3)),
                                     view.Pos.y + view.Size.y * (.2f + .25f * (i / 3))}, ImGuiCond_FirstUseEver);
        }
        if (e->host.ProcessPanel())
            e->process.Draw(e->host, context);
        else if (e->host.SimulationPanel())
            e->simulation.Draw(e->host, context);
        else
            e->selection.Draw(e->host, context);
    }
}

void EditorPluginSet::ResetJobs() {
    for (auto *entry : order) {
        entry->selection.ResetAuthor();
        entry->simulation.Reset();
        entry->process.Reset();
    }
}

void EditorPluginSet::Shutdown() {
    for (auto it = order.rbegin(); it != order.rend(); ++it)
        (*it)->host.Disable();
}
