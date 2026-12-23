#pragma once
#include "imgui.h"
#include "imgui_internal.h"

// Use the native drag threshold. Only a stationary release becomes a text edit.
inline bool TransformField(float &value, float speed, const char *format) {
    auto &io = ImGui::GetIO();
    const auto id = ImGui::GetID("");
    const bool wasTyping = ImGui::TempInputIsActive(id);
    const bool previous = io.ConfigDragClickToInputText;
    io.ConfigDragClickToInputText = true;
    const bool changed = ImGui::DragFloat("", &value, speed, 0, 0, format);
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
