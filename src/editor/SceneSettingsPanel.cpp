#include "DiffuseBakePanel.h"
#include "ComponentEditors.h"
#include "EditorPanelWidgets.h"
#include "EditorPanels.h"
#include "EditorWidgets.h"
#include "EditorWorkspace.h"
#include "Project.h"
#include "RuntimeWorld.h"
#include "imgui.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <glm/gtc/quaternion.hpp>
#include <set>
#include <sstream>

using namespace EditorPanelWidgets;
#include "RenderPreview.h"

void DrawSceneSettingsPanel(EditorDocument &doc, EditorPanelState &state) {
    if (!state.showSceneSettings)
        return;
    const auto display = ImGui::GetIO().DisplaySize;
    ImGui::SetNextWindowSize({std::min(430.0f, display.x - 40), std::min(540.0f, display.y - 110)},
                             ImGuiCond_FirstUseEver);
    if (!BeginEditorPanel("Scene settings", &state.showSceneSettings, state)) {
        ImGui::End();
        return;
    }
    if (state.mode == EditorMode::Play)
        DrawRuntimeAppearance(doc, state);
    if (state.mode == EditorMode::Play)
        ImGui::BeginDisabled();
    SceneSettings &s = doc.GetScene().Settings();
    if (state.project)
        DrawCategoryMask(doc, "Main/editor camera render mask", s.mainCameraRenderMask,
                         state.project->Settings().classification.render);
    TextField(doc, "Name##scene", s.name);
    double origin[3] = {s.worldOrigin.x, s.worldOrigin.y, s.worldOrigin.z};
    if (ImGui::InputScalarN("World origin (m)", ImGuiDataType_Double, origin, 3, nullptr, nullptr, "%.6g")) {
        s.worldOrigin = glm::dvec3(origin[0], origin[1], origin[2]);
    }
    TrackEdit(doc);
    DragVec3(doc, "Sun direction", s.sunDirection, 0.01f);
    ImGui::TextDisabled("World direction toward the sun; independent of gravity and world up.");
    Checkbox(doc, "Sun enabled", s.sunEnabled);
    DragScalar(doc, "Sun intensity", s.sunIntensity, .05f, 0, 10000);
    ColorEdit(doc, "Sun color", s.sunColor);
    ColorEdit(doc, "Ambient", s.ambientColor);
    if (ImGui::CollapsingHeader("Rectangular light (PBR)")) {
        ImGui::TextWrapped("One-sided direct illumination only. No shadows or indirect light.");
        if (ImGui::Button(s.rectAreaLight ? "Remove rectangular light" : "Add rectangular light")) {
            doc.BeginEdit();
            if (s.rectAreaLight) {
                s.rectAreaLight.reset();
            } else {
                auto& light = s.rectAreaLight.emplace();
                light.centre = {0, 3, 0};
                light.direction = {0, -1, 0};
            }
            doc.CommitEdit();
        }
        if (s.rectAreaLight) {
            auto& light = *s.rectAreaLight;
            ImGui::TextWrapped("Direction faces the receiver. Use a nonparallel width axis to set roll.");
            DragVec3(doc, "Panel centre (m)", light.centre);
            DragVec3(doc, "Panel direction", light.direction, .01f);
            DragVec3(doc, "Panel width axis", light.widthAxis, .01f);
            DragVec2(doc, "Width / height (m)", light.size, .02f, .001f, 100000.f);
            DragVec3(doc, "Radiance (linear RGB)", light.radiance, .01f);
        }
    }
    Checkbox(doc, "Linear HDR world rendering", s.linearRendering);
    DrawDiffuseBakePanel(doc,state);
    DragScalar(doc, "Manual exposure", s.exposure, .01f, .001f, 10000);
    std::vector<std::string> names, ids;
    if (state.assets)
        for (const auto &[id, a] : state.assets->Records())
            if (a.type == AssetType::Environment) {
                names.push_back(a.relativePath);
                ids.push_back(id);
            }
    LabelledCombo(doc, "Environment lighting", s.environmentAsset, names, ids, true);
    DragScalar(doc, "Environment intensity", s.environmentIntensity, .01f, 0, 10000);
    Checkbox(doc, "Environment background", s.environmentBackground);
    if (ImGui::CollapsingHeader("Local reflections (PBR)")) {
        ImGui::TextWrapped("Overlap two boxes by their edge blend distance to crossfade. Empty slots leave scene lighting unchanged.");
        if (names.empty())
            ImGui::TextWrapped("Bake a room panorama into a .judasenv asset first.");
        auto editRoom = [&](const char* label, SceneRoomProbe& room) {
            LabelledCombo(doc, label, room.roomProbeAsset, names, ids, true);
            if (room.roomProbeAsset.empty()) return;
            ImGui::TextWrapped("World axes. Place the centre at the panorama capture point.");
            DragVec3(doc, "Room centre (m)", room.roomCentre, .05f);
            DragScalar(doc, "Half width X (m)", room.roomHalfSize.x, .05f, .01f, 10000);
            DragScalar(doc, "Half height Y (m)", room.roomHalfSize.y, .05f, .01f, 10000);
            DragScalar(doc, "Half depth Z (m)", room.roomHalfSize.z, .05f, .01f, 10000);
            DragScalar(doc, "Edge blend (m)", room.roomBlend, .01f, 0, 10000);
            DragScalar(doc, "Reflection intensity", room.roomIntensity, .01f, 0, 10000);
            ImGui::TextWrapped("Place a box face across the doorway. Blend fades inside every face. Zero gives a hard edge.");
            if (room.roomBlend >= std::min({room.roomHalfSize.x,room.roomHalfSize.y,room.roomHalfSize.z}))
                ImGui::TextWrapped("Blend reaches the centre. Reduce it for a full-strength interior.");
        };
        editRoom("Room probe", s);
        ImGui::PushID("second-room");
        editRoom("Second room probe", s.secondRoom);
        ImGui::PopID();
    }
    ColorEdit(doc, "Background colour (linear in HDR)", s.backgroundColor);
    auto angles = glm::degrees(glm::eulerAngles(s.environmentRotation));
    if (ImGui::DragFloat3("Environment rotation degrees", &angles.x, .5f)) {
        doc.BeginEdit();
        s.environmentRotation = glm::quat(glm::radians(angles));
        doc.CommitEdit();
    }
    ImGui::TextDisabled(
        "Background is independent of lighting. Colour factors are linear; UI ignores world exposure.");
    if (!state.project || state.project->Settings().advancedFluidDynamics) {
    } else
        ImGui::TextDisabled("Advanced fluid controls disabled in Project Settings > Experimental.");
    static const char *const kPolicyNames[] = {"none (everything Full)", "distance"};
    Combo(doc, "Fidelity policy", s.fidelityPolicy, kPolicyNames, 2);
    if (s.fidelityPolicy == SceneFidelityPolicy::Distance) {
        DragScalar(doc, "Full radius (m)", s.fidelityFullRadius, 0.5f, 0.0f, 1.0e7f);
        DragScalar(doc, "Coarse radius (m)", s.fidelityCoarseRadius, 0.5f, 0.0f, 1.0e7f);
        ImGui::TextDisabled("Applies to bodies marked 'Managed'.");
    }
    if (state.mode == EditorMode::Play)
        ImGui::EndDisabled();
    ImGui::End();
}
