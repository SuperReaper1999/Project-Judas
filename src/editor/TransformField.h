#pragma once
#include <type_traits>
#include "imgui.h"
#include "imgui_internal.h"

// Use the native drag threshold. Only a stationary release becomes a text edit.
template<class T>
inline bool TransformField(T &value, float speed, const char *format, T min = {}, T max = {},
                           ImGuiSliderFlags flags = 0) {
    static_assert(std::is_same_v<T, float> || std::is_same_v<T, int>);
    auto &io = ImGui::GetIO();
    const auto id = ImGui::GetID("");
    const bool wasTyping = ImGui::TempInputIsActive(id);
    const bool previous = io.ConfigDragClickToInputText;
    io.ConfigDragClickToInputText = true;
    const bool changed = ImGui::DragScalar("", std::is_same_v<T, float> ? ImGuiDataType_Float : ImGuiDataType_S32,
                                           &value, speed, &min, &max, format, flags);
    io.ConfigDragClickToInputText = previous;
    auto *input = ImGui::GetInputTextState(id);
    if (!input || !ImGui::TempInputIsActive(id))
        return changed;
    if (ImGui::IsMouseDoubleClicked(0) && ImGui::IsItemHovered()) {
        input->SelectAll();
        input->SelectedAllMouseLock = true;
    } else if (!wasTyping && ImGui::IsMouseReleased(0) && !io.KeyCtrl) {
        // The inactive value was centred. Place the caret at its nearest digit
        // boundary instead of inheriting TempInputScalar's select-all.
        const char *text = input->TextA.Data;
        const float x = io.MousePos.x - ImGui::GetItemRectMin().x -
                        (ImGui::GetItemRectSize().x - ImGui::CalcTextSize(text).x) * .5f;
        int caret = 0;
        float left = 0;
        while (caret < input->TextLen) {
            const float right = ImGui::CalcTextSize(text, text + caret + 1).x;
            if (x < (left + right) * .5f)
                break;
            left = right;
            ++caret;
        }
        input->ReloadUserBufAndKeepSelection();
        input->ReloadSelectionStart = input->ReloadSelectionEnd = caret;
        input->SelectedAllMouseLock = false;
    }
    return changed;
}
