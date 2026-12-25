#pragma once

#include "EditorDesign.h"
#include "EditorVisuals.h"
#include "imgui.h"

// Keep drawing, applying and abandoning distinct. The road and water owners
// decide when a shape is valid and how to commit it.
namespace WorldDraft {
enum class Choice { None, Apply, Discard };

inline Choice Actions(const char *label, bool ready, bool dirty) {
    ImGui::Separator();
    const float width = ImGui::GetContentRegionAvail().x;
    const float half = (width - ImGui::GetStyle().ItemSpacing.x) * .5f;
    const bool row = half >= ImGui::CalcTextSize("Discard draft").x + 2 * ImGui::GetStyle().FramePadding.x &&
                     half >= ImGui::CalcTextSize(label).x + 2 * ImGui::GetStyle().FramePadding.x;
    ImGui::BeginDisabled(!ready);
    const bool apply = EditorDesign::HighlightButton(label, {dirty && row ? half : -1, 0});
    ImGui::EndDisabled();
    if (dirty) {
        if (row) ImGui::SameLine();
        if (ImGui::Button("Discard draft", {row ? half : -1, 0})) return Choice::Discard;
        ImGui::SetItemTooltip("Drop the draft. The applied scene stays as it is.");
    }
    return apply ? Choice::Apply : Choice::None;
}

inline void Target(const char *target, unsigned points, bool dirty) {
    ImGui::TextColored(EditorVisuals::AccentColor(), "%s   /   %u %s", dirty ? "Draft" : points ? "Applied" : "New",
                       points, points == 1 ? "point" : "points");
    if (target && *target) ImGui::TextWrapped("%s", target);
}

inline bool Draw(const char *label, bool drawing) {
    return drawing ? ImGui::Button("Pause drawing", {-1, 0}) : EditorDesign::HighlightButton(label, {-1, 0});
}
} // namespace WorldDraft
