#pragma once
#include "EditorDocument.h"
#include "imgui_internal.h"

// Remember only the field that owns the current document transaction. Roll back
// before panels take references into the scene (CancelEdit can replace it).
struct EditorFieldOwner {
    ImGuiID id = 0;
    SceneObjectId selection = kInvalidSceneObjectId;
};

class EditorFieldFrame {
    EditorFieldOwner &owner;
    EditorDocument &document;
    EditorFieldFrame *previous;
    inline static thread_local EditorFieldFrame *current = nullptr;
public:
    EditorFieldFrame(EditorFieldOwner &field, EditorDocument &doc)
        : owner(field), document(doc), previous(current) {
        current = this;
        if (owner.id && doc.EditInProgress() &&
            (ImGui::GetIO().AppFocusLost || doc.Selected() != owner.selection ||
             ImGui::IsKeyPressed(ImGuiKey_Escape, false))) {
            if (ImGui::GetActiveID() == owner.id)
                ImGui::ClearActiveID();
            // InputText otherwise replays the discarded buffer on deactivation.
            auto &pending = ImGui::GetCurrentContext()->InputTextDeactivatedState;
            if (pending.ID == owner.id) pending.ID = 0;
            doc.CancelEdit();
        }
        owner = {};
    }
    static void Observe(EditorDocument &doc) {
        if (current && &current->document == &doc && ImGui::IsItemActive() && doc.EditInProgress())
            current->owner = {ImGui::GetActiveID(), doc.Selected()};
    }
    ~EditorFieldFrame() { current = previous; }
};
