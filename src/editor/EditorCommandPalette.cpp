#include "EditorCommandPalette.h"
#include "EditorPanels.h"
#include "imgui.h"
#include "imgui_internal.h"

bool EditorCommandPalette::Begin(EditorPanelState &state, bool captured) {
    const auto &io = ImGui::GetIO();
    const bool shortcut = io.KeyCtrl && io.KeyShift && !io.KeyAlt && !io.WantTextInput &&
                          !ImGui::IsAnyItemActive() && ImGui::IsKeyPressed(ImGuiKey_P, false);
    constexpr auto name = "Find command###Judas.Commands";
    if (!captured && (state.commandPaletteRequested || shortcut) &&
        !ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopup)) {
        selected = 0;
        query[0] = 0;
        ImGui::OpenPopup(name);
    }
    state.commandPaletteRequested = false;
    if (!ImGui::IsPopupOpen(name)) return false;
    state.session.text = false; // Search has its own buffer. Commands target the prior document.
    const auto *view = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(view->GetCenter(), ImGuiCond_Appearing, {.5f, .5f});
    ImGui::SetNextWindowSize({std::min(660.f, view->Size.x * .9f), std::min(430.f, view->Size.y * .8f)});
    bool open = true;
    return ImGui::BeginPopupModal(name, &open, ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoResize);
}

std::string EditorCommandPalette::Choose(const std::vector<EditorAction> &actions) {
    std::string chosen;
    const bool cancel = ImGui::IsKeyPressed(ImGuiKey_Escape);
    if (ImGui::IsWindowAppearing())
        ImGui::SetKeyboardFocusHere();
    ImGui::SetNextItemWidth(-1);
    const bool changed = ImGui::InputTextWithHint("##query", "Search commands, tools and panels", query, sizeof(query));
    if (changed)
        selected = 0;
    std::vector<const EditorAction *> matches;
    for (const auto &action : actions)
        if (action.Matches(query))
            matches.push_back(&action);
    // Pressing Enter on the exact name must not choose a looser match
    // such as "2D box (static)" for "Static box". Keep other results stable.
    if (*query) {
        const auto exact = std::find_if(matches.begin(), matches.end(),
                                        [&](auto *a) { return ImStricmp(a->label.c_str(), query) == 0; });
        if (exact != matches.end()) std::rotate(matches.begin(), exact, exact + 1);
    }
    const int move = int(ImGui::IsKeyPressed(ImGuiKey_DownArrow)) - int(ImGui::IsKeyPressed(ImGuiKey_UpArrow));
    selected = std::clamp(selected + move, 0, std::max(0, int(matches.size()) - 1));
    const bool enter = !ImGui::IsWindowAppearing() && (ImGui::IsKeyPressed(ImGuiKey_Enter, false) ||
                                                       ImGui::IsKeyPressed(ImGuiKey_KeypadEnter, false));
    ImGui::TextDisabled("Up / Down to choose    Enter to run    Esc to cancel");
    ImGui::BeginChild("Results");
    if (matches.empty())
        ImGui::TextDisabled("No matches. Try player, road or terrain.");
    for (int i = 0; i < int(matches.size()); ++i) {
        const auto &action = *matches[i];
        ImGui::PushID(action.id.c_str());
        ImGui::BeginDisabled(!action.disabled.empty());
        const auto label = action.category + "   /   " + action.label;
        const bool clicked = ImGui::Selectable(label.c_str(), selected == i, ImGuiSelectableFlags_NoAutoClosePopups);
        if (i == selected && (move || changed))
            ImGui::SetScrollHereY();
        ImGui::EndDisabled();
        if (!cancel && action.disabled.empty() && (clicked || (enter && i == selected)))
            chosen = action.id;
        if (!action.disabled.empty() || selected == i)
            ImGui::TextWrapped("%s", action.disabled.empty() ? action.description.c_str() : action.disabled.c_str());
        ImGui::PopID();
    }
    ImGui::EndChild();
    if (cancel || !chosen.empty())
        ImGui::CloseCurrentPopup();
    ImGui::EndPopup();
    return chosen;
}
