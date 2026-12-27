#include "InspectorFieldLabel.h"
#include "InspectorTransform.h"
#include "EditorDesign.h"
#include <charconv>
#include <cmath>
#include "UIAssetEditor.h"
#include "InspectorTasks.h"
#include "EditorCreationMenu.h"
#include "EditorPanels.h"
#include "EnginePaths.h"
#include "imgui.h"
#include <cstdio>
#include <cstring>


const char *InspectorClipboardKey(const char *component) {
    static constexpr struct { const char *name, *prefix; } supported[] = {
        {"Render", "render"}, {"Body", "body"}, {"Animation", "animation"},
        {"Visual socket", "socket"}, {"Character motor", "motor"}, {"Audio emitter", "audio"},
        {"Particle emitter", "particle"}, {"Joint", "joint"}, {"Ragdoll", "ragdoll"}, {"Scripts", "scripts"}
    };
    for (const auto &item : supported)
        if (std::strcmp(component, item.name) == 0)
            return item.prefix;
    return nullptr;
}

namespace {
using Field = EditorDocument::LocalField;
constexpr const char *labels[] = {"Position", "Rotation", "Scale"};

void StartValue(EditorPanelState::AxisDraft &draft) {
    draft.error.clear();
    if (draft.delta || draft.mixed) draft.input[0] = 0;
    else std::snprintf(draft.input, sizeof draft.input, "%.9g", double(draft.value));
}

void EditAxis(EditorDocument &doc, EditorPanelState::AxisDraft &draft, ImVec2 anchor) {
    const float em = ImGui::GetFontSize();
    // Anchor the popup to the field even when the cursor was left in the Hierarchy.
    const auto *view = ImGui::GetWindowViewport();
    const float popupWidth = std::min(view->WorkSize.x, 21.f * em);
    const float x = std::clamp(anchor.x - .5f * popupWidth, view->WorkPos.x,
                               view->WorkPos.x + std::max(0.f, view->WorkSize.x - popupWidth));
    const float y = std::clamp(anchor.y, view->WorkPos.y,
                               view->WorkPos.y + std::max(0.f, view->WorkSize.y - 17.f * em));
    ImGui::SetNextWindowPos({x, y}, ImGuiCond_Appearing);
    ImGui::SetNextWindowSize({popupWidth, 0});
    if (!ImGui::BeginPopup("Edit local axis")) return;
    if (draft.targets != doc.Selection() || draft.generation != doc.Generation()) {
        ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
        return;
    }
    const char *unit = draft.field == Field::Position ? " (m)" : draft.field == Field::RotationDegrees ? " (degrees)" : "";
    ImGui::PushFont(EditorVisuals::HeadingFont());
    ImGui::Text("%s %c%s", labels[int(draft.field)], 'X' + draft.axis, unit);
    ImGui::PopFont();
    ImGui::TextDisabled("%zu objects  /  Local axes", draft.targets.size());
    const float width = (ImGui::GetContentRegionAvail().x - ImGui::GetStyle().ItemSpacing.x) * .5f;
    bool focus = ImGui::IsWindowAppearing();
    for (bool offset : {false, true}) {
        if (offset) ImGui::SameLine();
        const char *action = offset ? "Offset each" : "Set all";
        const bool selected = offset == draft.delta;
        if (EditorDesign::ActionButton(action, selected ? EditorDesign::Tone::Primary : EditorDesign::Tone::Secondary,
                                       {width, 0}) && !selected) {
            draft.delta = offset;
            StartValue(draft);
            focus = true;
        }
    }
    ImGui::TextWrapped("%s", draft.delta ? "Add to each current value. Use a minus sign to subtract."
                                         : "Use this value for every selected object.");
    if (focus) ImGui::SetKeyboardFocusHere();
    ImGui::SetNextItemWidth(-1);
    const bool enter = ImGui::InputTextWithHint("##axisValue", draft.delta ? "Amount" : "New value",
        draft.input, sizeof draft.input, ImGuiInputTextFlags_AutoSelectAll | ImGuiInputTextFlags_EnterReturnsTrue);
    if (ImGui::IsItemEdited()) draft.error.clear();
    if (ImGui::IsKeyPressed(ImGuiKey_Escape, false)) {
        ImGui::CloseCurrentPopup();
    } else {
        if (EditorDesign::HighlightButton("Apply axis", {width, 0}) || enter) {
            const char *end = draft.input + std::strlen(draft.input);
            const char *first = draft.input;
            while (first < end && *first == ' ') ++first;
            while (end > first && end[-1] == ' ') --end;
            if (first < end && *first == '+' && first + 1 < end && first[1] != '-') ++first;
            float value{};
            const auto parse = std::from_chars(first, end, value);
            if (parse.ec != std::errc{} || parse.ptr != end || !std::isfinite(value))
                draft.error = "Enter a number before applying.";
            else if (doc.SetSelectionAxis(draft.field, draft.axis, value, draft.delta, draft.error))
                ImGui::CloseCurrentPopup();
        }
        ImGui::SameLine();
        if (ImGui::Button("Cancel", {width, 0})) ImGui::CloseCurrentPopup();
        if (!draft.error.empty()) ImGui::TextWrapped("%s", draft.error.c_str());
    }
    ImGui::EndPopup();
}
} // namespace

void DrawSelectionFields(EditorDocument &doc, EditorPanelState &state) {
    if (state.mode != EditorMode::Edit || doc.Selection().size() < 2) return;
    const auto *first = doc.SelectedObject();
    if (!first) return;
    auto &draft = state.axisDraft;
    bool visible = first->renderVisible, mixedVisibility = false;
    bool fixed = false;
    glm::vec3 low[3], high[3];
    for (int i = 0; i < 3; ++i)
        low[i] = high[i] = EditorDocument::LocalValues(first->transform, Field(i));
    for (auto id : doc.Selection()) {
        const auto *object = doc.GetScene().Find(id);
        if (!object) return;
        mixedVisibility |= visible != object->renderVisible;
        fixed |= object->landscape && object->landscape->planet;
        for (int i = 0; i < 3; ++i) {
            const auto v = EditorDocument::LocalValues(object->transform, Field(i));
            low[i] = glm::min(low[i], v);
            high[i] = glm::max(high[i], v);
        }
    }
    ImGui::PushFont(EditorVisuals::HeadingFont());
    ImGui::Text("%zu objects selected", doc.Selection().size());
    ImGui::PopFont();
    ImVec2 anchor{};
    const TransformGrid grid;
    grid.Begin("Local");
    ImGui::PushStyleColor(ImGuiCol_Button, {0,0,0,0});
    ImGui::BeginDisabled(fixed);
    for (int i = 0; i < 3; ++i) {
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted(!grid.compact || i == 2 ? labels[i] : i == 0 ? "Pos" : "Rot");
        for (unsigned axis = 0; axis < 3; ++axis) {
            ImGui::SameLine(grid.Column(axis), 0);
            const bool mixed = low[i][axis] != high[i][axis];
            char label[64];
            if (mixed) std::snprintf(label, sizeof label, "Mixed###axis%d%u", i, axis);
            else std::snprintf(label, sizeof label, "%.4g###axis%d%u", low[i][axis] == 0 ? 0. : double(low[i][axis]), i, axis);
            if (mixed) ImGui::PushStyleColor(ImGuiCol_Text, EditorVisuals::AccentColor());
            if (ImGui::Button(label, {grid.field, 0})) {
                draft = {};
                draft.targets = doc.Selection();
                draft.generation = doc.Generation();
                draft.field = Field(i);
                draft.axis = axis;
                draft.value = low[i][axis];
                draft.mixed = mixed;
                StartValue(draft);
                ImGui::OpenPopup("Edit local axis");
            }
            if (draft.field == Field(i) && draft.axis == axis)
                anchor = {(ImGui::GetItemRectMin().x + ImGui::GetItemRectMax().x) * .5f,
                          ImGui::GetItemRectMax().y + 4.f};
            if (mixed) ImGui::PopStyleColor();
            grid.Underline();
            if (mixed) ImGui::SetItemTooltip("%s %c ranges from %.6g to %.6g.\nSet all or offset each value.",
                                            labels[i], 'X'+axis, double(low[i][axis]), double(high[i][axis]));
            else ImGui::SetItemTooltip("%s %c   %.7g\nSet all or offset each value.", labels[i], 'X'+axis,
                                       double(low[i][axis]));
        }
    }
    ImGui::EndDisabled();
    ImGui::PopStyleColor();
    grid.End();
    ImGui::TextWrapped("%s", fixed ? "Deselect the fixed planet patch to edit transforms."
                                  : "Select a value to set or offset it for each object.");
    EditAxis(doc, draft, anchor);
    ImGui::Separator();
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted("Visibility");
    const auto available = ImGui::GetContentRegionAvail().x;
    if (mixedVisibility && available >= 12.f * ImGui::GetFontSize()) {
        ImGui::SameLine();
        ImGui::TextDisabled("Mixed");
    }
    const float width = (available - ImGui::GetStyle().ItemSpacing.x) * .5f;
    auto &group = state.selectionEdit;
    for (bool show : {true, false}) {
        if (!show) ImGui::SameLine();
        const bool selected = !mixedVisibility && visible == show;
        if (EditorDesign::ActionButton(show ? "Show all" : "Hide all",
                                       selected ? EditorDesign::Tone::Primary : EditorDesign::Tone::Secondary,
                                       {width, 0}) && !selected) {
            group.error.clear();
            if (!doc.BatchProperties({{"render-visible", show ? "true" : "false"}}, group.error))
                state.status = group.error;
        }
        ImGui::SetItemTooltip("Sets each object's visibility. A disabled appearance stays disabled.");
    }
    if (!doc.ClipboardComponent().empty()) {
        ImGui::TextWrapped("Copied component   %s", doc.ClipboardComponent().c_str());
        if (ImGui::Button("Paste to selection", {-1, 0})) {
            group.error.clear();
            if (!doc.PasteComponent(group.error)) state.status = group.error;
        }
    }
}

bool InspectBoundUI(const SceneObject &o, EditorPanelState &state) {
    if (state.mode != EditorMode::Edit || !o.ui || !state.assets)
        return false;
    const auto *record = state.assets->Find(o.ui->asset);
    if (!record || record->missing || record->type != AssetType::UI)
        return false;
    const auto old = state.browserSelection;
    state.browserSelection = record->id;
    if (!OpenAssetTools(state, true)) {
        state.browserSelection = old;
        return false;
    }
    return OpenUIDocument(state, record->id);
}

void DrawInspectorTasks(const SceneObject &o, EditorPanelState &state, EditorRequests &requests, bool geographic) {
    if (state.mode != EditorMode::Edit)
        return;
    const auto &task = state.inspectorTask;
    if (o.ui && (task.empty() || task == "Runtime UI")) {
        const auto *asset = state.assets ? state.assets->Find(o.ui->asset) : nullptr;
        const bool valid = asset && !asset->missing && asset->type == AssetType::UI;
        ImGui::BeginDisabled(!valid);
        if (ImGui::Button("Edit UI document") && !InspectBoundUI(o, state))
            state.status = "Open the project and check the UI document binding.";
        ImGui::EndDisabled();
        ImGui::TextWrapped("%s", valid ? asset->relativePath.c_str() : "Assign a valid UI document below.");
    }
    const auto *mesh = o.render && state.assets ? state.assets->Find(o.render->meshAsset) : nullptr;
    const bool road = mesh && mesh->type == AssetType::Mesh &&
                      mesh->relativePath == "Assets/Roads/" + mesh->id + "/road.judasmesh";
    const bool water = o.basicWater || o.fluidVolume;
    if ((road || (o.landscape && !state.landscapeControls) || water) &&
        (task.empty() || task == "Render" || task == "Landscape" || task == "Basic water" || task == "Fluid volume")) {
        ImGui::BeginDisabled(!state.project);
        const float width = o.landscape ? (ImGui::GetContentRegionAvail().x - ImGui::GetStyle().ItemSpacing.x) * .5f : -1;
        if (road || o.landscape) {
            if (ImGui::Button(road ? "Edit road" : "Road", {width, 0}) &&
                RequestEditorCreation(state, requests, "open.road") && geographic && !state.session.roadDirty)
                state.session.active = EditorToolSession::Route;
            ImGui::SetItemTooltip("Draw or edit a road. Grading the landscape is optional.");
        }
        if (o.landscape) ImGui::SameLine();
        if (water || o.landscape) {
            if (ImGui::Button(water ? "Edit water" : "Water", {width, 0}) &&
                RequestEditorCreation(state, requests, "open.water") && geographic && !state.session.waterDirty)
                state.session.active = EditorToolSession::Body;
            ImGui::SetItemTooltip("Draw a pond, river or coast. Applying updates the bed and water together.");
        }
        ImGui::EndDisabled();
    }
}

void DrawGravityHelp(const SceneObject &o, const EditorPanelState &state, EditorRequests &requests) {
    const auto &task = state.inspectorTask;
    if ((o.gravity || o.gravitySelection || o.celestial || o.characterMotor || o.body) &&
        (task.empty() || task == "Character motor" || task == "Body" || task.find("Gravity") == 0 || task == "Celestial")) {
        if (ImGui::TreeNode("How gravity works")) {
            ImGui::TextWrapped("Create a Gravity region for floors (Uniform, local -Y) or small planets (Radial, constant pull). "
                               "Inside overlapping bounds the earlier region wins. Outside all regions the spatial result is zero.");
            ImGui::TextWrapped("Add component > Gravity selection overrides one owner with world acceleration or a chosen field. "
                               "Remove it to resume spatial gravity. Camera and support are independent. "
                               "For mutual attraction add Celestial to both dynamic bodies.");
            if (ImGui::SmallButton("Open gravity guide"))
                requests.openExternalPath = ResolveEngineDataPath("docs/GRAVITY_SELECTION.md");
            ImGui::TreePop();
        }
    }
}
