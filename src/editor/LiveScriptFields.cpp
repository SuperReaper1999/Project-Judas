#include "LiveScriptFields.h"
#include "AssetDatabase.h"
#include "EditorDesign.h"
#include "EditorDocument.h"
#include "EditorPanels.h"
#include "EditorTheme.h"
#include "Project.h"
#include "RuntimeWorld.h"
#include "SceneSession.h"
#include "imgui.h"
#include "../../third_party/nlohmann/json.hpp"
#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <map>

// Retain checkmarks only. The value shown on the next frame always comes
// back from the running instance, even after a clamp or script-side edit.
struct PlayFieldSelection {
    SceneObjectId entity = 0;
    std::map<uint64_t, std::set<std::string>> byInstance;
};

namespace {
bool originalScene(const EditorDocument &doc, const RuntimeWorld &world) {
    const auto session = world.SceneControl();
    return session && session->IsEditorPlay() &&
           session->ProjectConfig().MakeRelative(doc.Path()) == session->Current();
}

bool copyAllowed(const EditorDocument &doc, const RuntimeWorld &world, const PlayScriptSnapshot &snapshot) {
    const auto *record = world.FindEntity(snapshot.entity);
    const auto *object = doc.GetScene().Find(snapshot.entity);
    return doc.Selection().size() == 1 && doc.Selected() == snapshot.entity && object && record &&
           record->authored && !record->transient && originalScene(doc, world) &&
           !world.SceneControl()->ProjectConfig().ModSession() &&
           std::any_of(object->scripts.begin(), object->scripts.end(), [&](const SceneScriptSlot &s) {
               return s.id == snapshot.slot && s.asset == snapshot.asset && s.enabled;
           });
}

bool numberInput(double &value, float width, std::string &status) {
    const float handle = ImGui::GetFrameHeight() * 1.4f;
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
    ImGui::SetItemTooltip("Type a number and press Enter to apply once. Escape cancels.");
    if (drag) {
        ImGui::SameLine(0, gap);
        ImGui::SetNextItemWidth(handle);
        EditorDesign::FieldFrame frame;
        if (ImGui::DragScalar("##drag", ImGuiDataType_Double, &value, .005f, nullptr, nullptr,
                              "< >", ImGuiSliderFlags_NoInput | ImGuiSliderFlags_NoRoundToFormat))
            changed = true;
        ImGui::SetItemTooltip("Drag to adjust live. Hold Alt for fine control.");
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
        ImGui::SetItemTooltip("Press Enter to apply once. Escape cancels.");
        return false;
    }
    value.text = text;
    return true;
}

void drawField(EditorPanelState &state, const PlayScriptSnapshot &snapshot, PlayScriptField &field,
               bool canCopy, std::set<std::string> &selected) {
    auto &value = field.value;
    if (!field.unavailable.empty()) {
        selected.erase(value.name);
        ImGui::TextDisabled("%s", value.name.c_str());
        ImGui::SetItemTooltip("%s", field.unavailable.c_str());
        return;
    }
    if (canCopy) {
        bool checked = selected.count(value.name) != 0;
        if (ImGui::Checkbox("##copy", &checked)) {
            if (checked)
                selected.insert(value.name);
            else
                selected.erase(value.name);
        }
        ImGui::SetItemTooltip("Include the current live value in Copy selected to scene.");
        ImGui::SameLine();
    }
    const char *path = value.live == ScriptFieldSource::Properties ? "properties." :
                       value.live == ScriptFieldSource::State ? "this.state." : "this.";
    if (field.locked) {
        ImGui::TextColored(EditorSecondaryAccent(), "LOCKED");
        ImGui::SameLine();
    }
    ImGui::TextWrapped("%s", value.name.c_str());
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
                                  field.locked ? EditorDesign::Tone::Primary : EditorDesign::Tone::Quiet,
                                  {button, ImGui::GetFrameHeight()}))
        apply(field.locked ? PlayScriptInspector::Action::Unlock : PlayScriptInspector::Action::Lock);
    ImGui::SetItemTooltip("%s", field.locked ? "Let the script write again. Stop also clears this lock."
                                             : "Hold this value temporarily, even while the script writes it.");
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

std::vector<PlayScriptSnapshot> SelectedLiveScripts(const EditorDocument &doc, EditorPanelState &state) {
    auto &selection = state.playFieldSelection;
    if (selection && (selection->entity != doc.Selected() || doc.Selection().size() != 1))
        selection.reset();
    if (state.mode != EditorMode::Play || !state.runtime || doc.Selection().size() != 1)
        return {};
    auto &world = *state.runtime;
    const auto *record = world.FindEntity(doc.Selected());
    const auto *object = world.RuntimeDefinition(doc.Selected());
    if (!object || !record || !record->authored || object->scripts.empty() || !originalScene(doc, world))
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
    if (!EditorDesign::Disclosure("Live script fields", true))
        return;
    ImGui::TextWrapped("Enter to apply once or drag < >. Lock holds until Unlock or Stop.");
    for (auto &live : scripts) {
        ImGui::PushID(std::to_string(live.token).c_str());
        EditorDesign::Surface card(EditorDesign::Tone::Secondary);
        const auto *asset = state.assets ? state.assets->Find(live.asset) : nullptr;
        const auto file = asset ? std::filesystem::u8path(asset->relativePath).filename().u8string() : live.asset;
        ImGui::TextWrapped("%s  /  slot %llu", file.c_str(), static_cast<unsigned long long>(live.slot));
        auto &checked = selection->byInstance[live.token];
        const bool canCopy = copyAllowed(doc, world, live);
        if (canCopy) {
            ImGui::BeginDisabled(checked.empty());
            if (EditorDesign::ActionButton("Copy selected to scene", EditorDesign::Tone::Secondary, {-1, 0})) {
                std::string error;
                if (CopyLiveScriptFields(doc, world, live, checked, error)) {
                    state.status = "Copied live fields to the scene. Stop to undo or save.";
                    checked.clear();
                } else
                    state.status = error;
            }
            ImGui::EndDisabled();
        }
        for (size_t i = 0; i < live.fields.size(); ++i) {
            ImGui::PushID(static_cast<int>(i));
            drawField(state, live, live.fields[i], canCopy, checked);
            ImGui::PopID();
        }
        ImGui::PopID();
    }
}
