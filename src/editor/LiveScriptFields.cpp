#include "LiveScriptFields.h"
#include "AssetDatabase.h"
#include "EditorDesign.h"
#include "EditorDocument.h"
#include "EditorPanels.h"
#include "EditorPlaySession.h"
#include "EditorTheme.h"
#include "Project.h"
#include "RuntimeWorld.h"
#include "SceneSession.h"
#include "imgui.h"
#include "imgui_internal.h"
#include "../../third_party/nlohmann/json.hpp"
#include <algorithm>
#include <charconv>
#include <cctype>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <limits>
#include <map>

// Retain checkmarks only. The value shown on the next frame always comes
// back from the running instance, even after a clamp or script-side edit.
struct PlayFieldSelection {
    SceneObjectId entity = 0;
    std::map<uint64_t, std::set<std::string>> byInstance;
};

namespace {
// Keep acronym runs intact. The exact script path stays in the tooltip.
std::string fieldLabel(const std::string &name) {
    std::string label;
    for (size_t i = 0; i < name.size(); ++i) {
        const auto c = static_cast<unsigned char>(name[i]);
        if (c == '_' || c == '-') {
            if (!label.empty() && label.back() != ' ')
                label += ' ';
            continue;
        }
        const bool nextLower = i + 1 < name.size() && std::islower(static_cast<unsigned char>(name[i+1]));
        if (std::isupper(c) && !label.empty() && label.back() != ' ' &&
            (nextLower || std::islower(static_cast<unsigned char>(label.back()))))
            label += ' ';
        label += char(label.empty() ? std::toupper(c) :
                      label.back() == ' ' && nextLower ? std::tolower(c) : c);
    }
    return label.empty() ? name : label;
}

bool copyAllowed(const EditorDocument &doc, const RuntimeWorld &world, const PlayScriptSnapshot &snapshot) {
    const auto *record = world.FindEntity(snapshot.entity);
    const auto *object = doc.GetScene().Find(snapshot.entity);
    return doc.Selection().size() == 1 && doc.Selected() == snapshot.entity && object && record &&
           record->authored && !record->transient && IsEditorPlaySource(doc, world) &&
           !world.SceneControl()->ProjectConfig().ModSession() &&
           std::any_of(object->scripts.begin(), object->scripts.end(), [&](const SceneScriptSlot &s) {
               return s.id == snapshot.slot && s.asset == snapshot.asset && s.enabled;
           });
}

bool numberInput(double &value, float width, std::string &status) {
    const float handle = ImGui::CalcTextSize("Drag").x + ImGui::GetFontSize() * 1.5f;
    const float gap = ImGui::GetStyle().ItemInnerSpacing.x;
    const bool drag = width > handle + gap + ImGui::GetFontSize() * 4;
    bool changed = false;
    char buffer[64];
    const auto formatted = std::to_chars(buffer, buffer + sizeof(buffer) - 1, value);
    *formatted.ptr = '\0';
    {
        ImGui::SetNextItemWidth(drag ? width - handle - gap : width);
        EditorDesign::FieldFrame frame;
        if (ImGui::InputText("##value", buffer, sizeof(buffer), ImGuiInputTextFlags_EnterReturnsTrue |
                             ImGuiInputTextFlags_AutoSelectAll | ImGuiInputTextFlags_CharsScientific)) {
            const char *end = buffer + std::strlen(buffer);
            double number = 0;
            const auto parsed = std::from_chars(buffer + (buffer[0] == '+' && buffer[1] != '-'), end, number);
            if (parsed.ptr == end && parsed.ec == std::errc{} && std::isfinite(number)) {
                value = number;
                changed = true;
            } else
                status = "Enter a finite number to change this field.";
        }
    }
    if (!ImGui::IsItemActive())
        ImGui::SetItemTooltip("Enter applies. Escape cancels.");
    if (drag) {
        ImGui::SameLine(0, gap);
        ImGui::SetNextItemWidth(handle);
        EditorDesign::FieldFrame frame;
        if (ImGui::DragScalar("##drag", ImGuiDataType_Double, &value, .005f, nullptr, nullptr,
                              "Drag", ImGuiSliderFlags_NoInput | ImGuiSliderFlags_NoRoundToFormat)) {
            // ImGui takes a float speed. Keep its binary rounding noise out
            // of the double field, down to the Alt-drag step of 0.00005.
            if (std::abs(value) < 1e10)
                value = std::round(value * 1e5) / 1e5;
            changed = true;
        }
        if (ImGui::IsItemHovered() || ImGui::IsItemActive())
            ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeEW);
        ImGui::SetItemTooltip("Drag left or right to adjust live. Hold Alt for fine control.");
    }
    return changed;
}

bool entityInput(RuntimeWorld &world, std::string &value) {
    const auto label = [&](const std::string &id) {
        if (id == "0")
            return std::string("None");
        auto *record = world.FindEntity(std::stoull(id));
        return (record ? record->name : "Missing") + " (" + id + ")";
    };
    if (!ImGui::BeginCombo("##value", label(value).c_str()))
        return false;
    bool changed = false;
    auto option = [&](const std::string &id) {
        if (ImGui::Selectable(label(id).c_str(), value == id)) {
            value = id;
            changed = true;
        }
    };
    option("0");
    for (auto id : world.QueryEntities(0, 0))
        option(std::to_string(id));
    ImGui::EndCombo();
    return changed;
}

bool valueInput(EditorPanelState &state, ScriptProperty &value, float width) {
    if (value.type == "number")
        return numberInput(value.number, width, state.status);
    if (value.type == "boolean") {
        bool changed = EditorDesign::Toggle("##value", &value.boolean);
        ImGui::SameLine();
        ImGui::TextUnformatted(value.boolean ? "True" : "False");
        return changed;
    }
    ImGui::SetNextItemWidth(width);
    EditorDesign::FieldFrame frame;
    if (value.type == "entity")
        return entityInput(*state.runtime, value.text);
    // Match the engine's 64 KiB property limit. ImGui owns the active draft.
    char text[65537];
    std::memcpy(text, value.text.c_str(), value.text.size() + 1);
    if (!ImGui::InputText("##value", text, sizeof(text), ImGuiInputTextFlags_EnterReturnsTrue)) {
        if (!ImGui::IsItemActive())
            ImGui::SetItemTooltip("Enter applies. Escape cancels.");
        return false;
    }
    value.text = text;
    return true;
}

void drawField(EditorPanelState &state, const PlayScriptSnapshot &snapshot, PlayScriptField &field) {
    auto &value = field.value;
    const auto label = fieldLabel(value.name);
    if (!field.unavailable.empty()) {
        ImGui::TextDisabled("%s  (unavailable)", label.c_str());
        ImGui::SetItemTooltip("%s", field.unavailable.c_str());
        return;
    }
    const char *path = value.live == ScriptFieldSource::Properties ? "properties." :
                       value.live == ScriptFieldSource::State ? "this.state." : "this.";
    if (field.locked) {
        ImGui::TextColored(EditorSecondaryAccent(), "LOCKED");
        ImGui::SameLine();
    }
    ImGui::TextWrapped("%s", label.c_str());
    ImGui::SetItemTooltip("%s%s (%s)", path, value.name.c_str(), value.type.c_str());
    auto apply = [&](PlayScriptInspector::Action action) {
        std::string error;
        if (!PlayScriptInspector::Edit(*state.runtime, snapshot, value, action, error))
            state.status = error;
    };
    const float button = ImGui::CalcTextSize("Unlock").x + 2 * ImGui::GetStyle().FramePadding.x + 6;
    const float width = ImGui::GetContentRegionAvail().x - button - ImGui::GetStyle().ItemSpacing.x;
    const bool separate = width < ImGui::GetFontSize() * 5;
    if (valueInput(state, value, separate ? ImGui::GetContentRegionAvail().x : width))
        apply(PlayScriptInspector::Action::Set);
    if (!separate)
        ImGui::SameLine(ImGui::GetWindowContentRegionMax().x - button);
    if (EditorDesign::ActionButton(field.locked ? "Unlock" : "Lock",
                                  field.locked ? EditorDesign::Tone::Primary : EditorDesign::Tone::Secondary,
                                  {button, ImGui::GetFrameHeight()}))
        apply(field.locked ? PlayScriptInspector::Action::Unlock : PlayScriptInspector::Action::Lock);
    ImGui::SetItemTooltip("%s", field.locked ? "Let the game change this value again. Stop also clears the lock."
                                             : "Lock first, then edit. The value holds until Unlock or Stop.");
}

std::string copyValue(const ScriptProperty &value, RuntimeWorld &world) {
    if (value.type == "boolean")
        return value.boolean ? "True" : "False";
    if (value.type == "number") {
        char text[64];
        const auto result = std::to_chars(text, text + sizeof(text), value.number);
        return std::string(text, result.ptr);
    }
    if (value.type == "entity") {
        if (value.text == "0")
            return "None";
        if (const auto *record = world.FindEntity(std::stoull(value.text)))
            return record->name + " (" + value.text + ")";
    }
    return value.text;
}
} // namespace

bool CopyLiveScriptFields(EditorDocument &doc, RuntimeWorld &world, const PlayScriptSnapshot &target,
                          const std::set<std::string> &names, std::string &error) {
    auto reject = [&](const char *message) {
        error = message;
        return false;
    };
    if (names.empty() || doc.EditInProgress() || !copyAllowed(doc, world, target))
        return reject("Select fields on one authored script in the original scene.");
    // Re-read on click. A request to set 999 might already have been capped.
    const auto live = PlayScriptInspector::Read(world, target.entity, target.slot);
    if (!live.token || live.token != target.token || live.asset != target.asset)
        return reject("The running instance changed. Select the fields again.");
    auto &slots = doc.SelectedObject()->scripts;
    auto &slot = *std::find_if(slots.begin(), slots.end(), [&](const auto &s) { return s.id == target.slot; });
    std::vector<ScriptProperty> values;
    for (const auto &field : live.fields) {
        const auto &v = field.value;
        if (!names.count(v.name))
            continue;
        if (!field.unavailable.empty())
            return reject("A selected live field is no longer available.");
        if (v.type == "entity" && v.text != "0") {
            const auto id = std::stoull(v.text);
            const auto *record = world.FindEntity(id);
            if (!doc.GetScene().Find(id) || (record && (!record->authored || record->transient)))
                return reject("A runtime-only entity cannot be copied into this scene.");
        }
        values.push_back(v);
    }
    if (values.size() != names.size())
        return reject("Only exposed live fields can be copied.");
    // Do not materialise unselected defaults or discard other slot settings.
    using Json = nlohmann::ordered_json;
    auto properties = Json::parse(slot.properties, nullptr, false);
    auto patch = Json::parse(ScriptSystem::WriteProperties(values), nullptr, false);
    if (!properties.is_object() || !patch.is_object() || patch.size() != values.size())
        return reject("Script properties could not be encoded.");
    properties.update(patch);
    auto text = properties.dump();
    if (!ScriptSystem::ValidateJson(text, error))
        return false;
    doc.BeginEdit();
    slot.properties = std::move(text);
    doc.CommitEdit();
    error = doc.ValidationError();
    return error.empty();
}

void DrawLiveScriptTargets(EditorDocument &doc, EditorPanelState &state) {
    if (state.mode != EditorMode::Play || !state.runtime)
        return;
    auto &world = *state.runtime;
    ImGui::TextColored(EditorSecondaryAccent(), "LIVE TUNING");
    ImGui::SameLine();
    ImGui::TextDisabled("Temporary until Stop");
    if (!IsEditorPlaySource(doc, world)) {
        ImGui::TextWrapped("Return to the scene you started Play from to tune its objects.");
        return;
    }
    // Common small scenes get one-click targets. Only enumerate a long list
    // when the chooser is open. Never read fields of unselected instances.
    const auto targets = PlayScriptInspector::Targets(world, 3);
    if (targets.empty()) {
        ImGui::TextWrapped("No running scripts have exposed fields here.");
        return;
    }
    const auto choose = [&](SceneObjectId id) {
        if (doc.GetScene().Find(id)) {
            doc.Select(id);
            state.revealHierarchyObject = id;
        }
    };
    const auto title = [&](SceneObjectId id) {
        const auto &name = world.FindEntity(id)->name;
        return name.empty() ? "Object " + std::to_string(id) : name;
    };
    if (targets.size() <= 2) {
        if (doc.Selection().size() != 1)
            ImGui::TextWrapped("Choose an object to tune");
        const float space = ImGui::GetContentRegionAvail().x;
        const bool pair = targets.size() == 2;
        const bool duplicate = pair && title(targets[0]) == title(targets[1]);
        const float width = pair ? (space - ImGui::GetStyle().ItemSpacing.x) * .5f : space;
        const bool stack = pair && (duplicate ||
            std::max(ImGui::CalcTextSize(title(targets[0]).c_str()).x,
                     ImGui::CalcTextSize(title(targets[1]).c_str()).x) + 32 * ImGui::GetIO().FontGlobalScale > width);
        for (auto id : targets) {
            if (!stack && id != targets.front())
                ImGui::SameLine();
            const auto name = title(id) + (duplicate ? " (" + std::to_string(id) + ")" : "");
            const bool current = doc.Selection().size() == 1 && id == doc.Selected();
            if (EditorDesign::ActionButton((name + "###live-object-" + std::to_string(id)).c_str(),
                    current ? EditorDesign::Tone::Primary : EditorDesign::Tone::Secondary, {stack ? space : width, 0}))
                choose(id);
            ImGui::SetItemTooltip("Tune %s (object %llu)", name.c_str(), static_cast<unsigned long long>(id));
        }
        return;
    }
    const auto *selected = doc.Selection().size() == 1 ? doc.SelectedObject() : nullptr;
    ImGui::SetNextItemWidth(-1);
    const auto preview = selected ? selected->name + " (" + std::to_string(selected->id) + ")"
                                  : "Choose an object to tune";
    if (ImGui::BeginCombo("##live-targets", preview.c_str())) {
        static char search[128]{};
        if (ImGui::IsWindowAppearing()) {
            search[0] = 0;
            ImGui::SetKeyboardFocusHere();
        }
        EditorDesign::Search("##name", "Search by name or ID", search, sizeof(search));
        bool matches = false;
        for (auto id : PlayScriptInspector::Targets(world, std::numeric_limits<size_t>::max())) {
            const auto name = title(id) + " (" + std::to_string(id) + ")";
            if (*search && !ImStristr(name.c_str(), nullptr, search, nullptr))
                continue;
            matches = true;
            if (ImGui::Selectable((name + "###live-object-" + std::to_string(id)).c_str(),
                                  selected && selected->id == id))
                choose(id);
        }
        if (!matches)
            ImGui::TextDisabled("No matching objects");
        ImGui::EndCombo();
    }
}

std::vector<PlayScriptSnapshot> SelectedLiveScripts(const EditorDocument &doc, EditorPanelState &state) {
    auto &selection = state.playFieldSelection;
    if (selection && (selection->entity != doc.Selected() || doc.Selection().size() != 1))
        selection.reset();
    if (state.mode != EditorMode::Play || !state.runtime || doc.Selection().size() != 1)
        return {};
    auto &world = *state.runtime;
    const auto *record = world.FindEntity(doc.Selected());
    const auto *object = world.RuntimeDefinition(doc.Selected());
    if (!object || !record || !record->authored || object->scripts.empty() || !IsEditorPlaySource(doc, world))
        return {};
    std::vector<PlayScriptSnapshot> scripts;
    for (const auto &slot : object->scripts) {
        if (!slot.enabled)
            continue;
        auto live = PlayScriptInspector::Read(world, doc.Selected(), slot.id);
        if (!live.fields.empty())
            scripts.push_back(std::move(live));
    }
    if (selection) {
        auto &checks = selection->byInstance;
        for (auto it = checks.begin(); it != checks.end();) {
            auto matches = [&](const PlayScriptSnapshot &script) { return script.token == it->first; };
            if (std::none_of(scripts.begin(), scripts.end(), matches))
                it = checks.erase(it);
            else
                ++it;
        }
    }
    return scripts;
}

void DrawLiveScriptFields(EditorDocument &doc, EditorPanelState &state,
                          std::vector<PlayScriptSnapshot> &scripts) {
    if (scripts.empty())
        return;
    auto &selection = state.playFieldSelection;
    auto &world = *state.runtime;
    if (!selection) {
        selection = std::make_shared<PlayFieldSelection>();
        selection->entity = doc.Selected();
    }
    if (selection->byInstance.empty())
        ImGui::TextWrapped("Type a value and press Enter, or drag to adjust. Lock first to hold a value.");
    for (auto &live : scripts) {
        ImGui::PushID(std::to_string(live.token).c_str());
        EditorDesign::Surface card(EditorDesign::Tone::Secondary);
        const auto *asset = state.assets ? state.assets->Find(live.asset) : nullptr;
        const auto file = asset ? std::filesystem::u8path(asset->relativePath).filename().u8string() : live.asset;
        ImGui::TextDisabled("%s  /  slot %llu", file.c_str(), static_cast<unsigned long long>(live.slot));
        const bool canCopy = copyAllowed(doc, world, live);
        auto &copies = selection->byInstance;
        if (!canCopy)
            copies.erase(live.token);
        if (canCopy && !copies.count(live.token)) {
            const float width = ImGui::CalcTextSize("Copy to scene...").x + 28.f * ImGui::GetIO().FontGlobalScale;
            if (ImGui::GetContentRegionAvail().x > width + ImGui::GetItemRectSize().x + ImGui::GetStyle().ItemSpacing.x)
                ImGui::SameLine(ImGui::GetWindowContentRegionMax().x - width);
            if (EditorDesign::ActionButton("Copy to scene...", EditorDesign::Tone::Secondary, {width, ImGui::GetFrameHeight()}))
                copies.try_emplace(live.token);
            ImGui::SetItemTooltip("Choose which live values to keep after Stop.");
        }
        ImGui::Separator();
        if (copies.count(live.token)) {
            auto &checked = copies.at(live.token);
            ImGui::TextWrapped("Choose the current values to keep on %s after Stop.", doc.SelectedObject()->name.c_str());
            for (const auto &field : live.fields)
                if (!field.unavailable.empty())
                    checked.erase(field.value.name);
            // Keep the decision visible even when the field list is long.
            const float cancelWidth = ImGui::CalcTextSize("Cancel").x + 28 * ImGui::GetIO().FontGlobalScale;
            const float space = ImGui::GetContentRegionAvail().x - cancelWidth - ImGui::GetStyle().ItemSpacing.x;
            const bool inlineCancel = space >= ImGui::CalcTextSize("Copy selected to scene").x +
                                                   28 * ImGui::GetIO().FontGlobalScale;
            ImGui::BeginDisabled(checked.empty());
            const bool copy = EditorDesign::ActionButton("Copy selected to scene", EditorDesign::Tone::Primary,
                                                         {inlineCancel ? space : -1, 0});
            ImGui::EndDisabled();
            if (inlineCancel)
                ImGui::SameLine();
            const bool cancel = EditorDesign::ActionButton("Cancel", EditorDesign::Tone::Quiet,
                                                           {inlineCancel ? cancelWidth : -1, 0});
            for (size_t i = 0; i < live.fields.size(); ++i) {
                const auto &field = live.fields[i];
                const auto &key = field.value.name;
                if (!field.unavailable.empty())
                    continue;
                ImGui::PushID(static_cast<int>(i));
                bool include = checked.count(key);
                if (ImGui::Checkbox("##copy", &include)) {
                    if (include) checked.insert(key);
                    else checked.erase(key);
                }
                ImGui::SameLine();
                ImGui::TextWrapped("%s   %s", fieldLabel(key).c_str(), copyValue(field.value, world).c_str());
                ImGui::PopID();
            }
            if (copy) {
                std::string error;
                if (CopyLiveScriptFields(doc, world, live, checked, error)) {
                    state.status = "Copied to the scene. Stop, then Save or Undo.";
                    copies.erase(live.token);
                } else
                    state.status = error;
            } else if (cancel)
                copies.erase(live.token);
        } else {
            for (size_t i = 0; i < live.fields.size(); ++i) {
                ImGui::PushID(static_cast<int>(i));
                drawField(state, live, live.fields[i]);
                ImGui::PopID();
            }
        }
        ImGui::PopID();
    }
}
