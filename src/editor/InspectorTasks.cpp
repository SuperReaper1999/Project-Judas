#include "InspectorFieldLabel.h"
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

void DrawSelectionFields(EditorDocument &doc, EditorPanelState &state) {
    if (state.mode != EditorMode::Edit || doc.Selection().size() < 2)
        return;
    using Field = EditorDocument::LocalField;
    const auto *first = doc.SelectedObject();
    if (!first)
        return;
    auto &draft = state.axisDraft;
    const char *labels[] = {"Position", "Rotation (degrees)", "Scale"};
    bool visible = first->renderVisible, mixedVisibility = false;
    glm::vec3 values[3];
    glm::bvec3 mixed[3]{glm::bvec3(false), glm::bvec3(false), glm::bvec3(false)};
    for (int i = 0; i < 3; ++i)
        values[i] = EditorDocument::LocalValues(first->transform, Field(i));
    for (const auto id : doc.Selection()) {
        const auto *object = doc.GetScene().Find(id);
        if (!object)
            return;
        mixedVisibility |= visible != object->renderVisible;
        for (int i = 0; i < 3; ++i) {
            const auto v = EditorDocument::LocalValues(object->transform, Field(i));
            for (int axis = 0; axis < 3; ++axis)
                mixed[i][axis] = mixed[i][axis] || v[axis] != values[i][axis];
        }
    }
    ImGui::TextWrapped("Each object's local axes, including selected children. Click an axis to edit.");
    for (int i = 0; i < 3; ++i) {
        ImGui::TextUnformatted(labels[i]);
        const float width = (ImGui::GetContentRegionAvail().x - 2 * ImGui::GetStyle().ItemSpacing.x) / 3;
        for (unsigned axis = 0; axis < 3; ++axis) {
            if (axis) ImGui::SameLine();
            char label[64];
            if (mixed[i][axis])
                std::snprintf(label, sizeof(label), "%c mixed###axis%d%u", 'X' + axis, i, axis);
            else
                std::snprintf(label, sizeof(label), "%c %.5g###axis%d%u", 'X' + axis, values[i][axis], i, axis);
            if (ImGui::Button(label, {width, 0})) {
                draft = {doc.Selection(), doc.Generation(), Field(i), axis,
                         mixed[i][axis] ? 0.f : values[i][axis], false};
                ImGui::OpenPopup("Edit local axis");
            }
        }
    }
    if (ImGui::BeginPopup("Edit local axis")) {
        if (draft.targets != doc.Selection() || draft.generation != doc.Generation()) {
            ImGui::CloseCurrentPopup();
        } else {
            ImGui::Text("%s / %c", labels[int(draft.field)], 'X' + draft.axis);
            if (ImGui::RadioButton("Set", !draft.delta)) draft.delta = false;
            ImGui::SameLine();
            if (ImGui::RadioButton("Add delta", draft.delta)) {
                if (!draft.delta) draft.value = 0;
                draft.delta = true;
            }
            if (ImGui::IsWindowAppearing()) ImGui::SetKeyboardFocusHere();
            ImGui::InputFloat(InspectorFieldLabel("Value"), &draft.value, 0, 0, "%.6g");
            if (ImGui::Button("Apply axis")) {
                std::string error;
                if (doc.SetSelectionAxis(draft.field, draft.axis, draft.value, draft.delta, error))
                    ImGui::CloseCurrentPopup();
                else
                    state.status = error;
            }
            ImGui::SameLine();
            if (ImGui::Button("Cancel")) ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }
    ImGui::Text("Visibility: %s", mixedVisibility ? "mixed" : visible ? "visible" : "hidden");
    const bool show = ImGui::SmallButton("Show all");
    ImGui::SameLine();
    if (ImGui::SmallButton("Hide all") || show) {
        std::string error;
        if (!doc.BatchProperties({{"render-visible", show ? "true" : "false"}}, error))
            state.status = error;
    }
    if (!doc.ClipboardComponent().empty()) {
        ImGui::Text("Copied: %s", doc.ClipboardComponent().c_str());
        if (ImGui::Button("Paste to selection")) {
            std::string error;
            if (!doc.PasteComponent(error)) state.status = error;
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

void DrawInspectorTasks(const SceneObject &o, EditorPanelState &state, EditorRequests &requests) {
    if (state.mode != EditorMode::Edit)
        return;
    const auto &task = state.inspectorTask;
    if (o.ui && (task.empty() || task == "Runtime UI")) {
        const auto *asset = state.assets ? state.assets->Find(o.ui->asset) : nullptr;
        const bool valid = asset && asset->type == AssetType::UI;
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
    if ((road || o.landscape || water) &&
        (task.empty() || task == "Render" || task == "Landscape" || task == "Basic water" || task == "Fluid volume")) {
        ImGui::BeginDisabled(!state.project);
        const float width = o.landscape ? (ImGui::GetContentRegionAvail().x - ImGui::GetStyle().ItemSpacing.x) * .5f : -1;
        if (road || o.landscape) {
            if (ImGui::Button(road ? "Edit road" : "Road", {width, 0}))
                RequestEditorCreation(state, requests, "open.road");
            ImGui::SetItemTooltip("Draw or edit a road. Grading the landscape is optional.");
        }
        if (o.landscape) ImGui::SameLine();
        if (water || o.landscape) {
            if (ImGui::Button(water ? "Edit water" : "Water", {width, 0}))
                RequestEditorCreation(state, requests, "open.water");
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
