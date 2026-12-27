#include "EditorDocumentActions.h"
#include "EditorShortcuts.h"
#include "EditorAssetActions.h"
#include "EditorCamera.h"
#include "EditorContext.h"
#include "EditorDocument.h"
#include "EditorPanels.h"
#include "GizmoMath.h"
#include "imgui.h"

void RouteEditorShortcuts(EditorContext &context, const EditorCameraGestureState &gesture) {
    const auto &io = ImGui::GetIO();
    context.panels.session.text = io.WantTextInput;
    const bool available = !io.WantTextInput && !ImGui::IsAnyItemActive() &&
                           !ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopup) &&
                           gesture.Active() == EditorCameraGesture::None;
    if (available && io.KeyCtrl && !io.KeyAlt) {
        const bool z = ImGui::IsKeyPressed(ImGuiKey_Z);
        if (z || ImGui::IsKeyPressed(ImGuiKey_Y))
            EditorDocumentActions::Request(z && !io.KeyShift ? EditorDocumentActions::undo : EditorDocumentActions::redo,
                                           context.document, context.panels, context.requests);
    }
    // Keyboard shortcuts (edit mode, no text field focused, not flying).
    if (context.panels.mode == EditorMode::Edit && available &&
        (!io.WantCaptureKeyboard || context.panels.sceneViewHovered)) {
        const bool ctrl = io.KeyCtrl;
        if (ctrl && ImGui::IsKeyPressed(ImGuiKey_S))
            EditorDocumentActions::Request(EditorDocumentActions::save, context.document, context.panels, context.requests);
        if (ctrl && ImGui::IsKeyPressed(ImGuiKey_D))
            context.requests.duplicateId = context.document.Selected();
        if (!ctrl && ImGui::IsKeyPressed(ImGuiKey_F2) && gesture.Active() == EditorCameraGesture::None)
            BeginEditorRename(context.document, context.panels);
        if (ImGui::IsKeyPressed(ImGuiKey_F5))
            context.requests.play = true;
        if (ImGui::IsKeyPressed(ImGuiKey_Delete) && context.document.Selected() != kInvalidSceneObjectId) {
            std::string error;
            if (!context.document.DeleteSelection(error,context.panels.assets))
                context.panels.status = error;
        }
        if (gesture.Active() == EditorCameraGesture::None && !ctrl) {
            if (ImGui::IsKeyPressed(ImGuiKey_F))
                EditorDocumentActions::Request(EditorDocumentActions::frame, context.document, context.panels, context.requests);
            if (ImGui::IsKeyPressed(ImGuiKey_W)) {
                context.panels.session.active = EditorToolSession::Transform;
                context.panels.gizmoMode = GizmoMode::Translate;
            }
            if (ImGui::IsKeyPressed(ImGuiKey_E)) {
                context.panels.session.active = EditorToolSession::Transform;
                context.panels.gizmoMode = GizmoMode::Rotate;
            }
            if (ImGui::IsKeyPressed(ImGuiKey_R)) {
                context.panels.session.active = EditorToolSession::Transform;
                context.panels.gizmoMode = GizmoMode::Scale;
            }
            if (ImGui::IsKeyPressed(ImGuiKey_X)) {
                context.panels.gizmoSpace =
                    context.panels.gizmoSpace == GizmoSpace::Local ? GizmoSpace::World : GizmoSpace::Local;
            }
        }
    } else if (context.panels.mode == EditorMode::Play && !io.WantTextInput &&
               !ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopupId)) {
        if (ImGui::IsKeyPressed(ImGuiKey_F5))
            context.requests.stop = true;
        // Losing Game focus releases capture through the normal input policy.
        // Leave the game's own pointer request and pause state untouched.
        if (io.KeyShift && ImGui::IsKeyPressed(ImGuiKey_F1, false))
            context.panels.focusLiveInspector = true;
    }

    if (context.panels.mode == EditorMode::Play && ImGui::IsKeyPressed(ImGuiKey_F8)) {
        context.panels.profilerInspect = !context.panels.profilerInspect;
        if (context.panels.profilerInspect)
            context.panels.showProfiler = true;
    }
}
