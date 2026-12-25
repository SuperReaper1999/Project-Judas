#pragma once

#include "imgui_internal.h"
#include <algorithm>
#include <cmath>

// The Inspector has one reading order. Name on the left, current value on
// the right. An asset, long caption or narrow pane gets a full-width row.
// Limit this layout to the owning window: a picker or modal opened from a
// property still owns its layout. No extra ImGui items wrap the input.
class InspectorRows {
  public:
    InspectorRows() : previous(owner) { owner = ImGui::GetCurrentWindow(); }
    ~InspectorRows() { owner = previous; }
    InspectorRows(const InspectorRows &) = delete;
    InspectorRows &operator=(const InspectorRows &) = delete;

    static bool Active() { return owner && owner == ImGui::GetCurrentWindowRead(); }

    static void Caption(const char *label, float minimumEm = 7.f) {
        const char *end = ImGui::FindRenderedTextEnd(label);
        if (label != end) {
            const float em = ImGui::GetFontSize();
            const float width = ImGui::GetContentRegionAvail().x;
            const float left = std::floor(std::min(width * .52f, em * 14));
            const float caption = ImGui::CalcTextSize(label, end).x;
            if (Active() && caption + em * .7f <= left && width - left >= minimumEm * em) {
                const float start = ImGui::GetCursorPosX();
                ImGui::AlignTextToFramePadding();
                ImGui::TextUnformatted(label, end);
                ImGui::SameLine(start + left, 0);
            } else {
                ImGui::PushTextWrapPos(0);
                ImGui::TextUnformatted(label, end);
                ImGui::PopTextWrapPos();
            }
        }
        ImGui::SetNextItemWidth(-1);
    }

  private:
    inline static thread_local ImGuiWindow *owner = nullptr;
    ImGuiWindow *previous;
};
