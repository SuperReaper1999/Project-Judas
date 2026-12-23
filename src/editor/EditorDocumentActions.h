#pragma once
#include "EditorAction.h"
#include "EditorDocument.h"
#include "EditorPanels.h"

namespace EditorDocumentActions {
struct Command {
    const char *id, *label, *keys, *aliases;
    bool EditorRequests::*request;
};
inline constexpr Command save{"scene.save", "Save scene", "Ctrl+S", "write", &EditorRequests::save};
inline constexpr Command undo{"scene.undo", "Undo", "Ctrl+Z", "revert", &EditorRequests::undo};
inline constexpr Command redo{"scene.redo", "Redo", "Ctrl+Y", "repeat", &EditorRequests::redo};
inline constexpr Command frame{"scene.frame", "Focus selection", "F", "frame zoom", &EditorRequests::focusSelection};
inline constexpr Command all[] = {save, undo, redo, frame};

inline const char *Blocker(const Command &cmd, const EditorDocument &doc, const EditorPanelState &state) {
    if (state.mode != EditorMode::Edit) return "Stop Play to edit the scene.";
    if (cmd.request == undo.request && !doc.CanUndo()) return "Nothing to undo.";
    if (cmd.request == redo.request && !doc.CanRedo()) return "Nothing to redo.";
    if (cmd.request == frame.request && doc.Selected() == kInvalidSceneObjectId) return "Select an object first.";
    return nullptr;
}
inline bool Request(const Command &cmd, const EditorDocument &doc, const EditorPanelState &state, EditorRequests &requests) {
    if (Blocker(cmd, doc, state)) return false;
    requests.*cmd.request = true;
    return true;
}
} // namespace EditorDocumentActions
