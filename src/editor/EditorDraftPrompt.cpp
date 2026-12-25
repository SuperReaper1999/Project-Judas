#include "EditorProjectWorkflow.h"
#include "AnimationTimeline.h"
#include "AssetBrowserPanel.h"
#include "EditorContext.h"
#include "EditorSceneViewport.h"
#include "ModTools.h"
#include "Project.h"
#include "ScriptTools.h"
#include "SpriteSheetEditor.h"
#include "TerrainV2Editor.h"
#include "UIAssetEditor.h"
#include "UtilityAIEditor.h"
#include "imgui.h"
#include "imgui_internal.h"
#include <algorithm>

bool HasNamedSourceEdits();

namespace {
struct Draft {
    std::string label, help;
    std::function<void()> review;
};

const char *Title(EditorProjectWorkflow::Intent intent) {
    using I = EditorProjectWorkflow::Intent;
    switch (intent) {
    case I::Close: return "Before closing";
    case I::Play: return "Before Play";
    case I::Save: return "Before saving the scene";
    case I::Export: return "Before exporting";
    case I::Run: return "Before running the project";
    default: return "Before switching documents";
    }
}
} // namespace

// No draft is erased here. Confirming discard permits this quit only. The normal
// scene/project prompt still runs and cancelling it preserves the drafts too.
bool EditorProjectWorkflow::ConfirmDrafts(EditorContext &c, EditorProjectServices &services,
                                         EditorRequests &r, bool approvedQuit) {
    auto &ui = c.panels;
    auto &session = ui.session;
    if (approvedQuit && discardOnQuit) {
        discardOnQuit = false;
        return true;
    }
    if (!documentActionPending) discardOnQuit = false;
    if (r.quit && documentActionPending) r.quit = false; // Don't replace an open Save As or scene prompt.
    if (r.quit) draftIntent = Intent::Close;
    else if (draftIntent == Intent::None) {
        if (r.play) draftIntent = Intent::Play;
        else if (r.runProject) draftIntent = Intent::Run;
        else if (r.exportProject || r.exportBrowser) draftIntent = Intent::Export;
        else if (r.newScene || r.open || r.newProject || r.openProject || !r.openSceneRelative.empty())
            draftIntent = Intent::Replace;
        else if (r.save || r.saveAs) draftIntent = Intent::Save;
    }
    if (draftIntent == Intent::None) return GuardAssetDrafts(ui, false);

    const bool quitting = draftIntent == Intent::Close;
    const bool playing = draftIntent == Intent::Play;
    std::vector<Draft> drafts;
    const auto panel = [&](std::string label, const char *help, bool &visible, const char *title) {
        drafts.push_back({std::move(label), help, [&, title] {
            visible = true;
            ui.focusCommandWindow = title;
        }});
    };
    const auto world = [&](bool road) {
        const auto &route = services.viewport.road;
        const bool missing = road && route.object && !c.document.GetScene().Find(route.object);
        drafts.push_back({(road ? std::string("road") : session.waterLabel) + " draft",
            missing ? "The road was removed. Review the points to create a new road or discard them."
                    : "Apply the shape in the Inspector to include it in your scene, or discard the draft.",
            [&, road, playing] {
                ui.showInspector = true;
                ui.showRoadSpline = road;
                ui.showLakeBrush = !road;
                ui.focusCommandWindow = "Inspector";
                session.reviewPlay = playing;
            }});
    };
    if (session.roadDirty) world(true);
    if (session.waterDirty) world(false);
    // A scene save does not replace independent source documents.
    if (draftIntent != Intent::Save) {
        const auto *mods = services.mods;
        if (mods && mods->loaded && (mods->draft.Dirty() || mods->draft.Source() != mods->manifestText.data()))
            panel("mod manifest", "Save or cancel the manifest in Local mods.", ui.showMods, "Local mods / game kits");
        if (services.animation && services.animation->draft.Dirty())
            panel("animation markers", "Save or discard the markers in the timeline.", ui.showAnimationTimeline, "Animation timeline");
        if (HasNamedSourceEdits())
            panel("source edits", "Apply the scene text or save the staged file in World building.", ui.showWorldBuilding, "World building");
        if (services.utilityAI && services.utilityAI->Dirty())
            panel("AI actions", "Save or discard your changes to the AI definition.", ui.showUtilityAI, "AI actions and decisions");
        if (services.spriteSheets && services.spriteSheets->Dirty())
            panel("sprite sheet", "Save or discard your frame edits.", ui.showSpriteSheetEditor, "Sprite sheets and frame animation");
        if (services.terrain && (quitting ? services.terrain->Unsaved() : services.terrain->Pending())) {
            drafts.push_back({"landscape", "Save and update the terrain or discard your changes.", [&] {
                for (const auto &object : c.document.GetScene().Objects()) {
                    if (object.landscape && object.render && object.render->meshAsset == services.terrain->MeshId()) {
                        c.document.Select(object.id);
                        ui.showInspector = true;
                        ui.showRoadSpline = ui.showLakeBrush = false;
                        ui.inspectorTask.clear();
                        ui.focusCommandWindow = "Inspector";
                        return;
                    }
                }
                ui.showTerrain = true;
                ui.focusCommandWindow = "Terrain - sculpt / paint";
            }});
        }
    }
    if (quitting) {
        const auto *scripts = services.scripts;
        if (scripts && scripts->editing && !scripts->edit.empty() && scripts->loadedBytes != scripts->edit.data())
            panel("script", "Save your source changes in JudasJS developer tools.", ui.showScriptTools, "JudasJS developer tools");
        if (HasUIDocumentEdits(ui))
            drafts.push_back({"UI document", "Save the interface separately from the scene.", [&] { ReviewAssetDraft(ui); }});
        if (ui.assetBrowser) {
            unsigned count = 0;
            std::string first;
            for (const auto &[id, material] : ui.assetBrowser->drafts) {
                if (!material.Dirty()) continue;
                if (count == 0) first = id;
                ++count;
            }
            if (count)
                drafts.push_back({count == 1 ? "shared material" : std::to_string(count) + " shared materials",
                                  "Save each material in Asset Details.", [&, first] { ReviewAssetDraft(ui, first); }});
        }
    }

    const bool publishing = quitting && services.terrain && services.terrain->Publishing();
    const auto title = Title(draftIntent);
    // Automation may check the guard outside an ImGui frame.
    if (!ImGui::GetCurrentContext()->WithinFrameScope) {
        draftIntent = Intent::None;
        return drafts.empty() && !publishing;
    }
    if (!ImGui::IsPopupOpen(title)) {
        if (drafts.empty() && !publishing) {
            const bool checkAssets = !quitting && draftIntent != Intent::Save;
            draftIntent = Intent::None;
            return GuardAssetDrafts(ui, checkAssets);
        }
        services.viewport.CancelCameraNavigation(c);
        if (session.roadDirty || session.waterDirty) session.active = EditorToolSession::Select;
        session.reviewPlay = false;
        ImGui::OpenPopup(title);
    }
    ui.status = "Review or discard pending changes.";
    ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Appearing, {.5f, .5f});
    if (!ImGui::BeginPopupModal(title, nullptr, ImGuiWindowFlags_AlwaysAutoResize)) return false;

    const bool other = c.document.IsDirty() || c.project.IsDirty();
    const float width = std::min(31.f * ImGui::GetFontSize(), ImGui::GetMainViewport()->WorkSize.x * .84f);
    ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + width);
    if (publishing)
        ImGui::TextWrapped("The landscape is being saved. Wait for the update to finish or cancel closing.");
    else if (drafts.empty())
        ImGui::TextWrapped("The update has finished.");
    else if (quitting)
        ImGui::TextWrapped("You have unsaved edits. Choose what to review or discard them to close the editor.");
    else
        ImGui::TextWrapped("Resolve these changes first, then try again.");
    ImGui::PopTextWrapPos();
    const bool scroll = drafts.size() > 2;
    if (scroll)
        ImGui::BeginChild("Pending edits", {width, ImGui::GetMainViewport()->WorkSize.y * .40f});
    ImGui::PushTextWrapPos(scroll ? 0.f : ImGui::GetCursorPosX() + width);
    for (auto &draft : drafts) {
        ImGui::Spacing();
        if (ImGui::Button(("Review " + draft.label).c_str())) {
            if (ui.mode == EditorMode::Play) services.stopPlay();
            draft.review();
            ui.status = draft.help;
            draftIntent = Intent::None;
            ImGui::CloseCurrentPopup();
        }
        ImGui::TextWrapped("%s", draft.help.c_str());
    }
    ImGui::PopTextWrapPos();
    if (scroll) ImGui::EndChild();
    ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + width);
    ImGui::Spacing();
    ImGui::Separator();
    if (quitting && other)
        ImGui::TextWrapped("Next, choose whether to save your scene or project. Nothing is discarded until you close.");
    ImGui::PopTextWrapPos();
    bool proceed = false;
    if (ImGui::Button("Cancel") || ImGui::IsKeyPressed(ImGuiKey_Escape)) {
        ui.status = "Cancelled. Your edits are still here.";
        draftIntent = Intent::None;
        ImGui::CloseCurrentPopup();
    }
    ImGui::SetItemDefaultFocus();
    if (quitting && !publishing && draftIntent != Intent::None) {
        const char *choice = drafts.empty() ? "Continue closing" :
                             other ? "Discard drafts and continue" : "Discard drafts and close";
        if (ImGui::GetItemRectSize().x + ImGui::CalcTextSize(choice).x +
            ImGui::GetStyle().ItemSpacing.x + 2 * ImGui::GetStyle().FramePadding.x < width)
            ImGui::SameLine();
        if (ImGui::Button(choice)) {
            discardOnQuit = other;
            r = {};
            r.quit = true;
            proceed = true;
            draftIntent = Intent::None;
            ImGui::CloseCurrentPopup();
        }
    }
    ImGui::EndPopup();
    return proceed;
}
