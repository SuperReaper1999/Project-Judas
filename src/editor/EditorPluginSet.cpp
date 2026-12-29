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
#include <fstream>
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

using Entry = EditorPluginSet::Entry;

Json Parse(const std::string &raw) {
    std::vector<std::string> fields[4];
    return Json::parse(raw, [&](int depth, Json::parse_event_t event, Json &value) {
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
}

std::unique_ptr<Entry> ReadEntry(const Json &item, const std::vector<std::unique_ptr<Entry>> &entries) {
    if (!item.is_object() || !item.contains("id") || !item.contains("path") ||
        item.size() != 2 + item.count("version") + item.count("requires"))
        throw std::invalid_argument("Expected id, path and optional version and requires.");
    auto id = item.at("id").get<std::string>();
    auto path = item.at("path").get<std::string>();
    if (id.empty() || id.size() > 64 ||
        id.find_first_not_of("abcdefghijklmnopqrstuvwxyz0123456789._-") != std::string::npos)
        throw std::invalid_argument("Expected a lowercase plugin ID of 1-64 letters, digits, ._-");
    if (std::any_of(entries.begin(), entries.end(), [&](const auto &e) { return e->id == id; }))
        throw std::invalid_argument("Duplicate plugin ID: " + id);
    if (path.empty() || path.front() != '/' || path.find('\0') != std::string::npos)
        throw std::invalid_argument("Expected an absolute library path for " + id);
    for (const auto &other : entries)
        if (SameLibrary(other->path, path))
            throw std::invalid_argument("Duplicate library: " + other->id + " and " + id);
    auto entry = std::make_unique<Entry>();
    entry->id = id;
    entry->path = path;
    if (item.contains("version"))
        entry->version = Version(item.at("version"));
    entry->host.Configure(path.c_str(), id);
    return entry;
}

template<class Lookup>
void Resolve(Entry &entry, const Json &item, Lookup find) {
    if (!item.contains("requires"))
        return;
    const auto &deps = item.at("requires");
    if (!deps.is_object())
        throw std::invalid_argument("Expected a map of dependency IDs to versions.");
    for (auto it = deps.begin(); it != deps.end(); ++it) {
        auto *dep = find(it.key());
        const auto version = Version(it.value());
        if (!dep)
            throw std::invalid_argument(entry.id + " missing dependency: " + it.key());
        if (dep->version != version)
            throw std::invalid_argument(entry.id + " requires " + dep->id + " version " +
                                        std::to_string(version));
        entry.dependencies.push_back(dep);
    }
}

// Read only the selected kit manifest. Never probe a library with dlopen.
Json ReadBundle(const std::filesystem::path &manifest) {
    namespace fs = std::filesystem;
    if (!manifest.is_absolute() || manifest.filename() != "plugin.json")
        throw std::invalid_argument("Choose a bundle's plugin.json file.");
    const auto directory = fs::canonical(manifest.parent_path());
    const auto library = directory / "plugin.so";
    const auto file = directory / "plugin.json";
    for (const auto &path : {file, library})
        if (!fs::is_regular_file(fs::symlink_status(path)))
            throw std::invalid_argument("Expected a regular, non-symlink file at " + path.string());
    std::ifstream stream(file, std::ios::binary);
    std::string raw(16385, '\0');
    stream.read(raw.data(), raw.size());
    if (stream.bad() || !stream.eof())
        throw std::invalid_argument("Cannot read plugin.json or it exceeds 16 KiB.");
    raw.resize(stream.gcount());
    if (raw.find('\0') != std::string::npos)
        throw std::invalid_argument("Unexpected NUL in plugin.json.");
    auto item = Parse(raw);
    if (!item.is_object() || !item.contains("schema") || !item["schema"].is_number_unsigned() ||
        item["schema"] != 1 || !item.contains("version") || item.contains("path"))
        throw std::invalid_argument("Expected schema 1, id, version and optional requires in plugin.json.");
    item.erase("schema");
    item["path"] = library.string();
    return item;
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
    notice.clear();
    pending = nullptr;
    openManager = false;
    browser = {};
    try {
        if (!list || !*list) {
            auto &legacy = entries.emplace_back(std::make_unique<Entry>());
            legacy->path = single ? single : "";
            legacy->host.Configure(single);
            order.push_back(legacy.get());
        } else {
            if (single && *single)
                throw std::invalid_argument("Set only one of JUDAS_EDITOR_PLUGIN and JUDAS_EDITOR_PLUGINS.");
            if (std::strlen(list) > 16384)
                throw std::invalid_argument("Plugin list exceeds 16 KiB.");
            const auto config = Parse(list);
            if (!config.is_array() || config.empty() || config.size() > 8)
                throw std::invalid_argument("Expected a list of 1 to 8 plugins.");
            for (const auto &item : config) {
                entries.push_back(ReadEntry(item, entries));
            }
            for (size_t i = 0; i < entries.size(); ++i) {
                Resolve(*entries[i], config[i], [this](const auto &id) { return Find(id); });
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
    if (!entry.bundleMetadata.empty()) {
        try {
            auto file = std::filesystem::path(entry.path).parent_path() / "plugin.json";
            if (ReadBundle(file).dump() != entry.bundleMetadata)
                throw std::invalid_argument("Bundle metadata changed. Restart and add it again.");
            for (auto *other : order)
                if (other != &entry && SameLibrary(entry.path, other->path))
                    throw std::invalid_argument("Duplicate library: " + other->id);
        } catch (const std::exception &e) {
            notice = e.what();
            return false;
        }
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

bool EditorPluginSet::AddBundle(const std::string &manifest) {
    notice.clear();
    try {
        if (!error.empty() || (Configured() && entries.front()->id.empty()))
            throw std::invalid_argument("Restart without the conflicting launch configuration first.");
        if (entries.size() >= 8)
            throw std::invalid_argument("At most eight plugins per session.");
        auto item = ReadBundle(manifest);
        auto entry = ReadEntry(item, entries);
        // New bundles can only depend on existing entries, so insertion cannot introduce a cycle.
        Resolve(*entry, item, [this](const auto &id) { return id.empty() ? nullptr : Find(id); });
        entry->bundleMetadata = item.dump();
        entry->host.beforeUnload = [this, ptr = entry.get()] { Retire(*ptr); };
        if (!Configured()) {
            // Replace the empty legacy slot only after validation succeeds.
            order.clear();
            entries.clear();
        }
        entries.push_back(std::move(entry));
        order.push_back(entries.back().get());
        return true;
    } catch (const std::exception &e) {
        notice = e.what();
        return false;
    }
}

void EditorPluginSet::DrawPluginRow(Entry &entry) {
    using Action = EditorPluginHost::Action;
    auto &host = entry.host;
    ImGui::PushID(entry.id.c_str());
    const auto blocker = Blocker(entry);
    if (entry.id.empty())
        ImGui::TextWrapped("%s", std::filesystem::path(entry.path).filename().string().c_str());
    else
        ImGui::TextWrapped("%s   v%u", entry.id.c_str(), entry.version);
    bool enabled = host.Enabled();
    ImGui::BeginDisabled(!blocker.empty());
    if (ImGui::Checkbox(host.Enabled() ? "Enabled###enabled" : "Disabled###enabled", &enabled)) {
        notice.clear();
        if (enabled) {
            pending = &entry;
            pendingAction = Action::Enable;
        } else {
            Act(entry, Action::Disable);
        }
    }
    ImGui::EndDisabled();

    if (!host.Enabled() && host.Error().empty()) {
        ImGui::SameLine();
        ImGui::TextDisabled("ABI unchecked until enabled");
    }
    if (host.Enabled()) {
        ImGui::SameLine();
        bool visible = host.Visible();
        if (ImGui::Checkbox("Show panel", &visible))
            host.ShowPanel(visible);
        ImGui::SameLine();
        ImGui::BeginDisabled(!blocker.empty());
        if (ImGui::Button("Reload")) {
            pending = &entry;
            pendingAction = Action::Reload;
        }
        ImGui::EndDisabled();
    }
    ImGui::TextWrapped("%s", entry.path.c_str());
    if (!blocker.empty())
        ImGui::TextWrapped("%s", blocker.c_str());
    if (!host.Error().empty())
        ImGui::TextWrapped("%s", host.Error().c_str());
    ImGui::Separator();
    ImGui::PopID();
}

void EditorPluginSet::DrawManager() {
    using Action = EditorPluginHost::Action;
    if (openManager) {
        ImGui::OpenPopup("Editor plugins");
        openManager = false;
    }
    ImGui::SetNextWindowSize({720, 500}, ImGuiCond_Appearing);
    if (!ImGui::BeginPopupModal("Editor plugins", nullptr, ImGuiWindowFlags_NoSavedSettings))
        return;

    ImGui::TextWrapped("This session only, across projects. Checking a plugin asks for permission to run native code.");
    const bool legacy = error.empty() && Configured() && entries.front()->id.empty();
    ImGui::BeginDisabled(!error.empty() || legacy || entries.size() >= 8);
    if (ImGui::Button("Find Plugins")) {
        notice.clear();
        browser.Open(EditorFileBrowser::Target::Import, EditorFileBrowser::Mode::OpenFile, lastDirectory, ".json");
    }
    ImGui::EndDisabled();
    ImGui::SameLine();
    if (!error.empty())
        ImGui::TextWrapped("Fix the launch configuration and restart.");
    else if (legacy)
        ImGui::TextWrapped("Restart without JUDAS_EDITOR_PLUGIN to add bundles.");
    else if (entries.size() >= 8)
        ImGui::TextWrapped("Eight plugins configured. Restart with fewer to add more.");
    else
        ImGui::TextDisabled("Choose plugin.json beside plugin.so. Add dependencies first.");

    const bool choosing = browser.Active();
    if (choosing) {
        if (auto choice = browser.Draw(); choice && !choice->path.empty()) {
            lastDirectory = std::filesystem::path(choice->path).parent_path().string();
            if (AddBundle(choice->path))
                notice = "Added " + entries.back()->id + " (disabled).";
        }
    }

    ImGui::BeginChild("Plugin list", {0, -ImGui::GetFrameHeightWithSpacing()}, true);
    if (!error.empty())
        ImGui::TextWrapped("%s", error.c_str());
    if (!notice.empty())
        ImGui::TextWrapped("%s", notice.c_str());
    if (!Configured())
        ImGui::TextDisabled("No plugins configured.");
    for (auto *entry : order)
        if (entry->host.Configured())
            DrawPluginRow(*entry);
    ImGui::EndChild();
    if (ImGui::Button("Done") || (!pending && !choosing && ImGui::IsKeyPressed(ImGuiKey_Escape)))
        ImGui::CloseCurrentPopup();

    if (pending && !ImGui::IsPopupOpen("Trust native plugin?"))
        ImGui::OpenPopup("Trust native plugin?");
    if (pending && ImGui::BeginPopupModal("Trust native plugin?", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + 32 * ImGui::GetFontSize());
        ImGui::TextUnformatted("Only load code you trust. It runs with your permissions before ABI checks.");
        ImGui::TextUnformatted(pending->path.c_str());
        ImGui::PopTextWrapPos();
        const bool cancel = ImGui::Button("Cancel") || ImGui::IsKeyPressed(ImGuiKey_Escape);
        ImGui::SameLine();
        const bool accept = ImGui::Button(pendingAction == Action::Enable ? "Enable trusted plugin" : "Reload trusted plugin");
        if (cancel || accept) {
            if (!cancel) {
                notice.clear();
                Act(*pending, pendingAction);
            }
            pending = nullptr;
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }
    ImGui::EndPopup();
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
