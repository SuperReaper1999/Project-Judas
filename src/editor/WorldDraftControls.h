#pragma once

#include "EditorDesign.h"
#include "EditorVisuals.h"
#include "InspectorFieldLabel.h"
#include "TransformField.h"
#include "Scene.h"
#include "imgui.h"

// Keep drawing, applying and abandoning distinct. The road and water owners
// decide when a shape is valid and how to commit it.
namespace WorldDraft {
enum class Choice { None, Apply, Discard };

inline bool FitsPair(const char *label) {
    const float half = (ImGui::GetContentRegionAvail().x - ImGui::GetStyle().ItemSpacing.x) * .5f;
    return half >= std::max(ImGui::CalcTextSize("Discard draft").x, ImGui::CalcTextSize(label).x) +
                   2 * ImGui::GetStyle().FramePadding.x;
}

// Keep decisions reachable while a long spline or its settings scroll.
inline float FooterHeight(const char *label, bool dirty, bool extra) {
    const int rows = 1 + int(dirty && !FitsPair(label)) + int(extra);
    return rows * ImGui::GetFrameHeightWithSpacing() + 2 * ImGui::GetStyle().ItemSpacing.y + 2;
}

inline Choice Actions(const char *label, unsigned count, unsigned required, bool dirty) {
    const bool ready = count >= required;
    ImGui::Separator();
    const float half = (ImGui::GetContentRegionAvail().x - ImGui::GetStyle().ItemSpacing.x) * .5f;
    const bool row = FitsPair(label);
    ImGui::BeginDisabled(!ready);
    const bool apply = EditorDesign::HighlightButton(label, {dirty && row ? half : -1, 0});
    ImGui::EndDisabled();
    if (!ready && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
        ImGui::SetTooltip("Place %u more %s in Scene to apply.", required - count, required - count == 1 ? "point" : "points");
    if (dirty) {
        if (row) ImGui::SameLine();
        if (ImGui::Button("Discard draft", {row ? half : -1, 0})) return Choice::Discard;
        ImGui::SetItemTooltip("Drop the draft. The applied scene stays as it is.");
    }
    return apply ? Choice::Apply : Choice::None;
}

// Draft history is owned by the viewport. Keep the normal numeric gestures
// here without opening a second, scene-owned edit on the same drag.
inline void Distance(const char *label, float &value, float step, float minimum = 0, float maximum = 0,
                     ImGuiSliderFlags flags = 0) {
    InspectorRows::Caption(label);
    ImGui::PushOverrideID(ImGui::GetID(label));
    EditorDesign::FieldFrame frame;
    TransformField(value, step, "%.4g", minimum, maximum, flags);
    ImGui::PopID();
}

inline void Target(const char *target, unsigned points, bool dirty) {
    ImGui::TextColored(EditorVisuals::AccentColor(), "%s   /   %u %s", dirty ? "Draft" : points ? "Applied" : "New",
                       points, points == 1 ? "point" : "points");
    if (target && *target) ImGui::TextWrapped("%s", target);
}

inline bool Draw(const char *label, bool drawing) {
    return drawing ? ImGui::Button("Pause drawing", {-1, 0}) : EditorDesign::HighlightButton(label, {-1, 0});
}

// A single landscape is already named above the drawing controls. Offer
// these choices only when they resolve an ambiguity or a missing target.
inline bool LandscapeTargets(const Scene &scene, unsigned long long &primary, unsigned long long *second,
                             bool (*eligible)(const SceneObject &) = nullptr) {
    const auto *target = scene.Find(primary);
    bool other = false;
    for (const auto &o : scene.Objects())
        if (o.landscape && !o.landscape->planet && o.id != primary) {
            other = true;
            break;
        }
    if (!other && (!second || !*second) && (!primary || (target && target->landscape))) return false;
    bool changed = false;
    auto choose = [&](const char *label, unsigned long long &id, bool extra) {
        const auto *current = scene.Find(id);
        const char *empty = extra ? "This tile only" : "Choose landscape";
        const auto *preview = current ? current->name.c_str() : id ? "Missing tile" : empty;
        InspectorFieldLabel field(label, nullptr, 20.f);
        // Leave room for the arrow. A long landscape name is also shown
        // in full above and in the picker, with the tile position on hover.
        const float room = ImGui::CalcItemWidth() - ImGui::GetFrameHeight() - 2 * ImGui::GetStyle().FramePadding.x;
        std::string shortened;
        if (ImGui::CalcTextSize(preview).x > room) {
            const char *end = preview;
            ImGui::GetFont()->CalcTextSizeA(ImGui::GetFontSize(),
                std::max(1.f, room - ImGui::CalcTextSize("...").x), 0, preview, nullptr, &end);
            shortened.assign(preview, end);
            shortened += "...";
        }
        const float available = ImGui::GetWindowViewport()->WorkSize.x;
        ImGui::SetNextWindowSizeConstraints({std::min(available, 26 * ImGui::GetFontSize()), 0},
                                            {available, ImGui::GetTextLineHeightWithSpacing() * 12});
        if (ImGui::BeginCombo(field, shortened.empty() ? preview : shortened.c_str())) {
            if (extra && ImGui::Selectable(empty, !id) && id) {
                id = 0;
                changed = true;
            }
            for (const auto &o : scene.Objects()) {
                if (!o.landscape || o.landscape->planet || (extra && (o.id == primary || (eligible && !eligible(o)))))
                    continue;
                ImGui::PushID(std::to_string(o.id).c_str());
                const auto pos = o.transform.position;
                if (ImGui::Selectable(o.name.c_str(), id == o.id) && id != o.id) {
                    id = o.id;
                    if (!extra && second) *second = 0;
                    changed = true;
                }
                ImGui::SetItemTooltip("%s\nX %.2f m   Z %.2f m", o.name.c_str(), pos.x, pos.z);
                ImGui::PopID();
            }
            ImGui::EndCombo();
        }
        ImGui::SetItemTooltip("%s", preview);
    };
    ImGui::PushItemWidth(ImGui::GetContentRegionAvail().x * .6f);
    choose("Landscape", primary, false);
    if (primary && second) choose("Second tile", *second, true);
    ImGui::PopItemWidth();
    return changed;
}
} // namespace WorldDraft
