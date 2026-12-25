#pragma once
#include "EditorVisuals.h"
#include "imgui.h"
#include <algorithm>

// The label column belongs to the whole group. Carry the X/Y/Z keyline
// down all three rows rather than repeating an axis tag inside every input.
struct TransformGrid {
    float left, label, gap, field;
    bool compact;
    const float scale = ImGui::GetIO().FontGlobalScale;
    TransformGrid() {
        left = ImGui::GetCursorPosX();
        gap = 8 * scale;
        const float width = ImGui::GetContentRegionAvail().x;
        compact = width < 218 * scale;
        label = ImGui::CalcTextSize(compact ? "Scale" : "Rotation").x + gap;
        field = std::max(1.f, (width - label - 2 * gap) / 3);
    }
    float Column(int i) const { return left + label + (field + gap) * i; }

    void Begin(const char *space) const {
        ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, {2 * scale, 4 * scale});
        ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 0);
        ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, {gap, 3 * scale});
        ImGui::PushStyleColor(ImGuiCol_FrameBg, ImVec4(0, 0, 0, 0));
        ImGui::TextDisabled("%s", space);
        ImGui::SetItemTooltip("Position in metres, rotation in degrees, scale as a multiplier.\n"
                              "Collider dimensions are separate in Physics body.");
        const ImVec4 colors[] = {{1.f, .49f, .51f, 1}, {.39f, .84f, .62f, 1}, {.46f, .70f, 1.f, 1}};
        for (int i = 0; i != 3; ++i) {
            const char axis[] = {char('X' + i), 0};
            ImGui::SameLine(Column(i) + (field - ImGui::CalcTextSize(axis).x) * .5f, 0);
            ImGui::TextColored(colors[i], "%s", axis);
        }
    }
    void Underline() const {
        const bool active = ImGui::IsItemActive() || ImGui::IsItemFocused();
        const auto lo = ImGui::GetItemRectMin(), hi = ImGui::GetItemRectMax();
        auto line = active ? EditorVisuals::AccentColor() : ImGui::GetStyleColorVec4(ImGuiCol_Text);
        if (!active) line.w *= ImGui::IsItemHovered() ? .70f : .24f;
        ImGui::GetWindowDrawList()->AddLine({lo.x, hi.y - 1}, {hi.x, hi.y - 1}, ImGui::GetColorU32(line),
                                            active ? 2.f : 1.f);
    }
    void End() const {
        ImGui::PopStyleColor();
        ImGui::PopStyleVar(3);
        ImGui::Spacing();
    }
};
