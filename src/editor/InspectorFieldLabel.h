#pragma once
#include "imgui_internal.h"

// Cards already allocate their entire inner width to the input. Put the
// caption above it, keeping the original widget ID for navigation and undo.
// For BeginCombo retain the label scope through EndCombo (the window changes).
class InspectorFieldLabel {
    const char *inlineLabel = nullptr;
  public:
    explicit InspectorFieldLabel(const char *name, const char *caption = nullptr) {
        const float spare = ImGui::GetContentRegionAvail().x - ImGui::CalcItemWidth();
        if (!caption && spare >= ImGui::CalcTextSize(name, nullptr, true).x + ImGui::GetStyle().ItemInnerSpacing.x) {
            inlineLabel = name;
            return;
        }
        const auto id = ImGui::GetID(name);
        const auto *text = caption ? caption : name;
        ImGui::PushTextWrapPos(0);
        ImGui::TextUnformatted(text, ImGui::FindRenderedTextEnd(text));
        ImGui::PopTextWrapPos();
        ImGui::SetNextItemWidth(-1);
        ImGui::PushOverrideID(id);
    }
    InspectorFieldLabel(const InspectorFieldLabel &) = delete;
    ~InspectorFieldLabel() { if (!inlineLabel) ImGui::PopID(); }
    operator const char *() const { return inlineLabel ? inlineLabel : ""; }
};
