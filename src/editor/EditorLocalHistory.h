#pragma once
#include "EditorPanels.h"
#include "imgui.h"
#include "imgui_internal.h"

// A focused independent panel publishes a value token. The command chrome can
// keep focus while issuing a request. Only a matching live owner may consume it.
class EditorLocalHistory {
    EditorToolSession &session;
    EditorHistoryTarget target;
    bool allowed;
public:
    EditorLocalHistory(EditorPanelState &state, std::string label, std::string id,
                       uint64_t revision, bool undo, bool redo)
        : session(state.session),
          target{EditorHistoryTarget::Asset, std::move(label), std::move(id), revision, undo, redo},
          allowed(state.mode == EditorMode::Edit && session.active != EditorToolSession::Route &&
                  session.active != EditorToolSession::Body && session.active != EditorToolSession::Brush) {
        const auto *nav = ImGui::GetCurrentContext()->NavWindow;
        const bool chrome = nav && ((nav->Flags & (ImGuiWindowFlags_Popup | ImGuiWindowFlags_ChildMenu)) ||
            nav->RootWindow == ImGui::FindWindowByName("##workspaceToolbar") ||
            nav->RootWindow == ImGui::FindWindowByName("##MainMenuBar"));
        if (ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows) ||
            ((chrome || session.requested) && session.asset.label == target.label && !session.assetSeen)) {
            session.asset = target;
            session.assetSeen = true;
        }
    }
    bool Button(const char *label, bool next = false) {
        bool enabled = allowed && !session.text && (next ? target.redo : target.undo);
        ImGui::BeginDisabled(!enabled);
        const bool click = ImGui::Button(label);
        ImGui::EndDisabled();
        if (!enabled) return false;
        if (click) session.asset = target;
        return click || (session.asset.Matches(target, next) && session.Take(target, next));
    }
};
