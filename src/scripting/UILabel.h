#pragma once
#include "../RuntimeUI.h"
#include "../TextEditing.h"
#include "../TextLayout.h"

// Both script backends share validation, localization override and caret placement.
inline bool SetScriptLabel(RuntimeUI &ui, uint32_t handle, const std::string &id,
                           const UIElement &element, const std::string &text) {
    std::string error;
    const bool editable = element.kind == UIKind::TextInput;
    if (text.size() > 16384 || !ValidTextUTF8(text, error) ||
        (editable && (text.size() > element.maxBytes ||
                      text.find_first_of("\r\n\0", 0, 3) != std::string::npos))) return false;
    if (element.text != text || !element.textKey.empty()) {
        auto *changed = ui.Element(handle, id);
        changed->text = text;
        changed->textKey.clear();
    }
    if (editable) {
        const auto n = TextGraphemes(text).size() - 1;
        ui.SelectText(handle, id, {n, n});
    }
    return true;
}
