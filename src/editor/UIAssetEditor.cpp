#include "EditorLocalHistory.h"
#include "InspectorFieldLabel.h"
#include "UIAssetEditor.h"
#include "AssetBrowserPanel.h"
#include "ComponentEditors.h"
#include "EditorPanelWidgets.h"
#include "EditorPanels.h"
#include "EditorWidgets.h"
#include "EditorWorkspace.h"
#include "Project.h"
#include "RuntimeWorld.h"
#include "imgui.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <glm/gtc/quaternion.hpp>
#include <set>
#include <sstream>

using namespace EditorPanelWidgets;
#include "AuthoringDocument.h"
#include "NamedAuthoring.h"
#include "RuntimeUI.h"

// Per-editor authoring draft: no function-static document shared between sessions.
struct EditorUIAssetState {
    std::string root, request, active;
    int canvasFrame = -1;
    glm::ivec2 lastResolution{};
    int grid = 8;
    bool guide = false;
    AuthoringDocument document;
    UIDocument source;
    std::string error;
    int selected = 0;
    bool loaded = false, pending = false;
    std::vector<char> text = std::vector<char>(4 * 1024 * 1024 + 1);
    uint64_t textGeneration = ~uint64_t(0);
    bool sourceDirty = false;
    bool Dirty() const { return loaded && (document.Dirty() || pending || sourceDirty); }
    std::set<std::string> selection;
    UIElement clipboard;
    bool hasClipboard = false;
};

namespace {
EditorUIAssetState &Session(EditorPanelState &state) {
    const auto root = state.assets ? state.assets->AssetsDir() : std::string{};
    if (!state.uiAuthoring || state.uiAuthoring->root != root) {
        state.uiAuthoring = std::make_shared<EditorUIAssetState>();
        state.uiAuthoring->root = root;
        state.uiCanvasPreview = true;
        state.uiPreviewToken = 0;
        state.uiCanvasSelected.clear();
        state.uiCanvasPick = {-1, -1};
        state.uiPreviewLayout.clear();
    }
    return *state.uiAuthoring;
}

void CreateLayout(EditorPanelState &state, bool menu) {
    namespace fs = std::filesystem;
    auto &db = *state.assets;
    auto directory = fs::path(db.AssetsDir()) / "ui";
    std::error_code ec;
    if (fs::is_symlink(directory, ec) || (!fs::create_directories(directory, ec) && ec)) {
        state.status = "Cannot create the project UI folder";
        return;
    }
    UIDocument layout;
    auto add = [&](const char *id, UIKind kind, glm::vec2 anchor, glm::vec2 offset,
                   glm::vec2 size, const char *label) {
        auto &item = layout.elements.emplace_back();
        item.id = id;
        item.kind = kind;
        if (kind != UIKind::Canvas) item.parent = "canvas";
        item.anchorMin = item.anchorMax = item.align = anchor;
        item.offset = offset;
        item.size = size;
        item.text = label;
        item.textAlign = {.5f,.5f};
        item.accessibleLabel = label;
        if (kind != UIKind::Canvas) item.background = {.05f,.1f,.16f,.95f};
    };
    add("canvas", UIKind::Canvas, {}, {}, {}, "");
    if (menu) {
        add("title", UIKind::Text, {.5f,.5f}, {0,-64}, {320,52}, "Hints and volume");
        add("hints", UIKind::Toggle, {.5f,.5f}, {}, {320,52}, "Show hints");
        add("volume", UIKind::Slider, {.5f,.5f}, {0,64}, {320,52}, "Volume");
        layout.elements.back().value = .65f;
        layout.elements.back().color = {.12f,.77f,.75f,1};
        layout.elements.back().text.clear(); // Slider fill and text share a tint.
        layout.elements.back().accessibleLabel = "Volume";
    } else {
        add("objective", UIKind::Text, {0,0}, {24,24}, {320,52}, "Reach the checkpoint");
        add("score", UIKind::Text, {1,0}, {-24,24}, {160,52}, "Score 0");
    }
    const std::string stem = menu ? "menu" : "hud";
    for (unsigned i = 1; i <= 1000; ++i) {
        auto path = directory / (stem + (i == 1 ? "" : std::to_string(i)) + ".judasui");
        auto available = [&](const fs::path &candidate) {
            return fs::symlink_status(candidate, ec).type() == fs::file_type::not_found;
        };
        if (!available(path) || !available(path.string() + kAssetMetaExtension)) continue;
        std::string error;
        AssetRecord created;
        if (!SaveUIDocument(path.string(), layout, error)) {
            state.status = error;
            return;
        }
        if (!db.Track(path.string(), created, error)) {
            fs::remove(path, ec);
            state.status = error;
            return;
        }
        OpenUIDocument(state, created.id);
        state.status = "Created " + created.relativePath + ". Assign it to a Runtime UI component for Play.";
        return;
    }
    state.status = "Choose a different name in Asset Browser.";
}
} // namespace

bool OpenUIDocument(EditorPanelState &state, const std::string &id) {
    const auto *asset = state.assets ? state.assets->Find(id) : nullptr;
    if (state.mode != EditorMode::Edit || !asset || asset->missing || asset->type != AssetType::UI)
        return false;
    auto &ui = Session(state);
    ui.request = id;
    state.showUIDocument = true;
    state.focusCommandWindow = "UI document";
    return true;
}

bool HasUIDocumentEdits(const EditorPanelState &state) {
    return state.uiAuthoring && state.uiAuthoring->Dirty();
}

void ReviewAssetDraft(EditorPanelState &state, const std::string &materialId) {
    if (materialId.empty()) {
        state.uiAuthoring->request.clear();
        state.showUIDocument = true;
        state.focusCommandWindow = "UI document";
    } else {
        state.browserSelection = materialId;
        state.showAssetBrowser = state.selectAssetDetails = true;
        state.revealModelStructure = false;
        state.focusCommandWindow = "Asset Browser";
    }
}

// Resolve one draft at a time. Never replay a stale Play/export/quit request.
// Discard remains possible even if the underlying asset disappeared on disk.
bool GuardAssetDrafts(EditorPanelState &state, bool leaving) {
    constexpr auto title = "Unsaved asset draft";
    if (!leaving && !ImGui::IsPopupOpen(title)) return true;
    const bool ui = HasUIDocumentEdits(state);
    std::string id;
    if (ui) id = state.uiAuthoring->active;
    else if (state.assetBrowser)
        for (const auto &[key, draft] : state.assetBrowser->drafts)
            if (draft.Dirty()) {
                id = key;
                break;
            }
    if (id.empty()) return true;
    if (leaving) ImGui::OpenPopup(title);
    state.status = "Save or discard the asset draft, then retry the action.";
    if (ImGui::BeginPopupModal(title, nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + 28 * ImGui::GetFontSize());
        ImGui::TextWrapped("The %s draft has unsaved edits. Saving the scene does not save this asset.",
                           ui ? "UI document" : "shared material");
        ImGui::TextUnformatted(id.c_str());
        ImGui::TextUnformatted("Resolve this draft and retry your action.");
        ImGui::PopTextWrapPos();
        if (ImGui::Button("Review draft")) {
            ReviewAssetDraft(state, ui ? std::string{} : id);
            ImGui::CloseCurrentPopup();
        }
        ImGui::SetItemDefaultFocus();
        ImGui::SameLine();
        if (ImGui::Button("Cancel") || ImGui::IsKeyPressed(ImGuiKey_Escape))
            ImGui::CloseCurrentPopup();
        ImGui::SameLine();
        if (ImGui::Button("Discard draft")) {
            if (ui) {
                state.uiAuthoring.reset();
                state.uiPreviewLayout.clear();
                state.uiPreviewToken = 0;
                state.uiCanvasSelected.clear();
                state.uiCanvasPick = {-1, -1};
            } else state.assetBrowser->drafts.erase(id);
            state.status = "Draft discarded. Retry your action.";
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }
    return false;
}

bool UIWorkspacePreviewVisible(const EditorPanelState &state) {
    return state.showUIDocument && state.uiAuthoring && state.uiAuthoring->loaded &&
           state.uiAuthoring->canvasFrame == ImGui::GetFrameCount();
}

void DrawUIDocumentPanel(EditorDocument &doc, EditorPanelState &state) {
    const auto size = ImGui::GetMainViewport()->WorkSize;
    ImGui::SetNextWindowSize({std::min(1140.f, size.x*.92f), std::min(730.f, size.y*.86f)}, ImGuiCond_FirstUseEver);
    if (!BeginEditorPanel("UI document", &state.showUIDocument, state)) {
        ImGui::End();
        return;
    }
    if (!state.assets || !state.project || !state.project->IsLoaded() || state.mode != EditorMode::Edit) {
        ImGui::TextWrapped("Open a project in Edit mode to author a menu or HUD.");
        ImGui::End();
        return;
    }
    auto &ui = Session(state);
    if (ui.request.empty() && ui.active.empty()) OpenUIDocument(state, state.browserSelection);
    auto *current = state.assets->Find(ui.active);
    ImGui::SetNextItemWidth(std::clamp(ImGui::GetContentRegionAvail().x*.45f, 120.f, 420.f));
    if (ImGui::BeginCombo("##document", current ? current->relativePath.c_str() : "Choose a UI document")) {
        std::string picked;
        if (DrawTypedAssetRows(state, AssetType::UI, ui.active, picked)) OpenUIDocument(state, picked);
        ImGui::EndCombo();
    }
    if (current && current->type == AssetType::UI && !current->missing && ui.loaded) {
        const auto &objects = doc.GetScene().Objects();
        const bool bound = std::any_of(objects.begin(), objects.end(), [&](const auto &o) {
            return o.ui && o.ui->asset == current->id;
        });
        if (ImGui::GetContentRegionAvail().x > 200) ImGui::SameLine();
        ImGui::BeginDisabled(bound || ui.document.Dirty() || ui.pending || ui.sourceDirty);
        if (ImGui::Button(bound ? "In scene" : "Add to scene")) {
            const std::string name = "ui_" + current->id;
            doc.BeginEdit();
            auto &object = doc.GetScene().CreateObject(std::filesystem::path(current->path).stem().string());
            object.ui = SceneUIComponent{current->id, name, true};
            doc.Select(object.id);
            doc.CommitEdit(false);
            state.status = doc.ValidationError().empty() ? "Added Runtime UI. Save the scene before exporting."
                                                          : doc.ValidationError();
        }
        ImGui::EndDisabled();
    }
    const bool dirty = ui.Dirty();
    ImGui::SameLine();
    ImGui::BeginDisabled(dirty);
    if (ImGui::Button("New menu")) CreateLayout(state, true);
    ImGui::SameLine();
    if (ImGui::Button("New HUD")) CreateLayout(state, false);
    ImGui::EndDisabled();
    if (dirty) {
        ImGui::SameLine();
        ImGui::TextColored({1,.72f,.34f,1}, "Unsaved UI");
    }
    if (ui.request == ui.active) ui.request.clear();
    if (!ui.request.empty() && dirty) {
        ImGui::TextWrapped("Save the current draft below before switching, or choose an action.");
        if (ImGui::Button("Keep editing")) ui.request.clear();
        ImGui::SameLine();
        if (ImGui::Button("Discard and switch")) ui.loaded = false;
    }
    if (!ui.request.empty() && (!dirty || !ui.loaded)) {
        ui.active = ui.request;
        ui.request.clear();
        ui.loaded = false;
        ui.document = {};
        state.uiCanvasSelected.clear();
        state.uiCanvasPick = {-1,-1};
        state.uiPreviewLayout.clear();
        state.uiPreviewToken = 0;
    }
    current = state.assets->Find(ui.active);
    if (!current || current->missing || current->type != AssetType::UI) {
        ImGui::TextWrapped("Choose a registered UI document or create one above. Add Runtime UI to an object and bind the document before Play.");
    } else if (current->readOnly) {
        ImGui::TextWrapped("This document is read-only. Choose a writable project asset.");
    } else {
        ImGui::PushID(current->id.c_str());
        DrawUIAssetDocument(*current, state);
        ImGui::PopID();
    }
    ImGui::End();
}

void DrawUIAssetDocument(const AssetRecord &record, EditorPanelState &state) {
    if (!state.uiAuthoring)
        state.uiAuthoring = std::make_shared<EditorUIAssetState>();
    auto &ui = *state.uiAuthoring;
    auto &document = ui.document;
    auto &source = ui.source;
    auto &error = ui.error;
    auto &selected = ui.selected;
    auto &loaded = ui.loaded;
    auto &pending = ui.pending;
    auto &text = ui.text;
    auto &textGeneration = ui.textGeneration;
    auto &sourceDirty = ui.sourceDirty;
    auto &selection = ui.selection;
    auto &clipboard = ui.clipboard;
    auto &hasClipboard = ui.hasClipboard;
    auto reloadTyped = [&] {
        sourceDirty = false;
        loaded = ParseUIDocument(document.Source(), source, error);
        selected = 0;
        pending = false;
        selection.clear();
        state.uiPreviewDocument = source;
        ++state.uiPreviewRevision;
        textGeneration = ~uint64_t(0);
    };
    if (!loaded || document.Path() != record.path) {
        if (loaded && (document.Dirty() || pending || sourceDirty)) {
            ImGui::TextWrapped("Unsaved UI %s. Save or discard before opening another document.",
                               document.Path().c_str());
            if (ImGui::Button("Discard previous UI changes")) {
                loaded = false;
                pending = false;
            }
            return;
        }
        loaded = document.Load("ui", record.path, error);
        if (loaded)
            reloadTyped();
    }
    if (!loaded) {
        ImGui::TextWrapped("UI: %s", error.c_str());
        return;
    }
    auto flush = [&] {
        if (!pending)
            return true;
        std::string named;
        if (!LegacyToNamed(SerializeUIDocument(source), "ui", named, error) ||
            !document.Replace(named, error))
            return false;
        pending = false;
        return true;
    };
    const float width = ImGui::GetContentRegionAvail().x;
    const float em = ImGui::GetFontSize();
    const bool wide = width >= em * 64;
    if (!ImGui::BeginTable(wide ? "UI authoring columns" : "UI compact", wide ? 3 : 2,
                           ImGuiTableFlags_Resizable | ImGuiTableFlags_BordersInnerV))
        return;
    if (wide) ImGui::TableSetupColumn("Elements", ImGuiTableColumnFlags_WidthFixed, em * 14);
    ImGui::TableSetupColumn("Properties", ImGuiTableColumnFlags_WidthFixed, std::min(width*.46f, em*23));
    ImGui::TableSetupColumn("Canvas", ImGuiTableColumnFlags_WidthStretch);
    ImGui::TableNextColumn();
    ImGui::BeginChild("UI structure", {0, 0}, true);
    ImGui::TextWrapped("%s", sourceDirty ? "Source draft · apply or discard" :
                      pending || document.Dirty() ? "UI edits · save UI source" : "UI source saved");
    if (document.ExternalChanged())
        ImGui::TextColored({1, .6f, .2f, 1},
                           "External edit detected; saving is blocked until reviewed reload.");
    if (ImGui::Button("Save UI source")) {
        if (sourceDirty)
            state.status = "Apply or discard the named source draft before saving";
        else if (flush() && document.Save(error))
            state.status = "Saved named UI source; restart Play to reload";
        else
            state.status = error;
    }
    if (ImGui::Button("Reload source")) {
        if (pending || sourceDirty || document.Dirty()) ImGui::OpenPopup("Discard UI edits?");
        else if (document.Load("ui", record.path, error)) reloadTyped();
    }
    if (ImGui::BeginPopup("Discard UI edits?")) {
        if (ImGui::Button("Discard and reload")) {
            if (document.Load("ui", record.path, error)) reloadTyped();
            ImGui::CloseCurrentPopup();
        }
        if (ImGui::Button("Cancel")) ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
    }
    EditorLocalHistory localHistory(state, "UI", record.path, document.Generation(), !sourceDirty && (pending || document.CanUndo()), !sourceDirty && !pending && document.CanRedo());
    if (localHistory.Button("Undo UI")) {
        if (sourceDirty)
            state.status = "Apply or explicitly discard the named source draft before visual undo";
        else if (flush() && document.Undo())
            reloadTyped();
    }
    ImGui::SameLine();
    if (localHistory.Button("Redo UI", true)) {
        if (sourceDirty)
            state.status = "Apply or explicitly discard the named source draft before visual redo";
        else if (flush() && document.Redo())
            reloadTyped();
    }
    if (selected < 0 || selected >= int(source.elements.size()))
        selected = 0;
    if (!state.uiCanvasSelected.empty()) {
        selection.clear();
        for (size_t i = 0; i < source.elements.size(); ++i)
            if (source.elements[i].id == state.uiCanvasSelected)
                selected = int(i);
        state.uiCanvasSelected.clear();
    }
    auto before = SerializeUIDocument(source);
    ImGui::BeginDisabled(sourceDirty);
    ImGui::Checkbox("Document visible", &source.visible);
    ImGui::Checkbox("Document enabled", &source.enabled);
    ImGui::Checkbox("Modal (pause gameplay)", &source.modal);
    ImGui::SetItemTooltip("Modal takes keyboard focus and pauses simulation. Provide a close action in your script. Non-modal controls need an uncaptured pointer.");
    ImGui::TextUnformatted("Hierarchy");
    ImGui::BeginChild("UI hierarchy", {0, wide ? std::max(110.f, ImGui::GetContentRegionAvail().y - em*6) : 120.f}, true,
                      ImGuiWindowFlags_HorizontalScrollbar);
    for (size_t i = 0; i < source.elements.size(); ++i) {
        ImGui::PushID(int(i));
        auto &e = source.elements[i];
        if (ImGui::Selectable((e.parent.empty() ? e.id : e.parent + " / " + e.id).c_str(),
                              selected == int(i) || selection.count(e.id))) {
            selected = int(i);
            if (!ImGui::GetIO().KeyCtrl)
                selection.clear();
            if (selection.count(e.id))
                selection.erase(e.id);
            else
                selection.insert(e.id);
        }
        ImGui::PopID();
    }
    ImGui::EndChild();
    if (ImGui::Button("Add child panel")) {
        UIElement e;
        e.id = "element_" + std::to_string(source.elements.size() + 1);
        while (std::any_of(source.elements.begin(), source.elements.end(),
                           [&](const auto &x) { return x.id == e.id; }))
            e.id += "_";
        e.parent = source.elements[selected].id;
        source.elements.push_back(e);
        selected = int(source.elements.size()) - 1;
    }
    if (selected && ImGui::Button("Duplicate subtree")) {
        auto root = source.elements[selected].id;
        std::set<std::string> members{root};
        std::map<std::string, std::string> ids;
        bool more = true;
        while (more) {
            more = false;
            for (auto &e : source.elements)
                if (members.count(e.parent))
                    more |= members.insert(e.id).second;
        }
        for (auto &key : members) {
            auto copy = key + "_copy";
            while (std::any_of(source.elements.begin(), source.elements.end(),
                               [&](const auto &e) { return e.id == copy; }))
                copy += "_";
            ids[key] = copy;
        }
        std::vector<UIElement> copies;
        for (auto e : source.elements)
            if (members.count(e.id)) {
                auto id = e.id;
                e.id = ids.at(id);
                if (ids.count(e.parent))
                    e.parent = ids.at(e.parent);
                if (id == root)
                    e.offset += glm::vec2(12);
                copies.push_back(e);
            }
        source.elements.insert(source.elements.end(), copies.begin(), copies.end());
    }
    ImGui::EndDisabled();
    if (wide) {
        ImGui::EndChild();
        ImGui::TableNextColumn();
        ImGui::BeginChild("UI properties and source", {0, 0}, true);
    }
    ImGui::BeginDisabled(sourceDirty);
    ImGui::TextUnformatted("Properties");
    ImGui::PushItemWidth(-ImGui::GetFontSize()*9);
    auto &e = source.elements[selected];
    auto str = [](const char *label, std::string &s) {
        char b[16385];
        std::snprintf(b, sizeof(b), "%s", s.c_str());
        if (ImGui::InputText(label, b, sizeof(b)))
            s = b;
    };
    ImGui::TextWrapped("Element · %s", e.id.c_str());
    const bool hasLabel = e.kind == UIKind::Text || e.kind == UIKind::Button || e.kind == UIKind::Toggle;
    if (hasLabel) {
        ImGui::PushItemWidth(-1);
        ImGui::TextWrapped("Text");
        str("##label", e.text);
        if (!e.textKey.empty()) ImGui::TextWrapped("Localized by %s", e.textKey.c_str());
        ImGui::PopItemWidth();
    }
    if (selected) {
        ImGui::TextWrapped("Placement resets the offset.");
        ImGui::SetNextItemWidth(-1);
        if (InspectorFieldLabel caption("Anchor preset"); ImGui::BeginCombo(caption, "Place and align...")) {
            const char *places[] = {"Top left", "Top centre", "Top right", "Centre left", "Centre",
                                    "Centre right", "Bottom left", "Bottom centre", "Bottom right"};
            for (int i = 0; i < 9; ++i)
                if (ImGui::Selectable(places[i])) {
                    e.anchorMin = e.anchorMax = e.align = glm::vec2((i%3)*.5f, (i/3)*.5f);
                    e.offset = {};
                }
            ImGui::EndCombo();
        }
        ImGui::SetItemTooltip("Sets anchors and pivot, then clears offset. Parent flow still applies.");
        if (ImGui::BeginCombo("Parent", e.parent.c_str())) {
            for (int i = 0; i < selected; ++i) {
                const auto &parent = source.elements[i];
                if (ImGui::Selectable(parent.id.c_str(), e.parent == parent.id)) e.parent = parent.id;
            }
            ImGui::EndCombo();
        }
    }
    int kind = int(e.kind) - 1;
    if (selected && ImGui::Combo("Element type", &kind,
                                 "Panel\0Text\0Image\0Button\0Slider\0Toggle\0Text "
                                 "input\0Scroll container\0Virtual list\0"))
        e.kind = UIKind(kind + 1);
    int flow = int(e.flow);
    if (ImGui::Combo("Child layout", &flow, "Free\0Horizontal\0Vertical\0"))
        e.flow = UIFlow(flow);
    for (auto &parent : source.elements)
        if (parent.id == e.parent && parent.flow != UIFlow::Free)
            ImGui::TextWrapped("%s owns this element's %s placement; offsets and margins still contribute.",
                               parent.id.c_str(),
                               parent.flow == UIFlow::Horizontal ? "horizontal" : "vertical");
    if (auto it = state.uiPreviewLayout.find(e.id); it != state.uiPreviewLayout.end())
        ImGui::TextDisabled("Effective rectangle %.1f %.1f / %.1f %.1f px", it->second.rect.position.x,
                            it->second.rect.position.y, it->second.rect.size.x, it->second.rect.size.y);
    ImGui::Checkbox("Visible", &e.visible);
    ImGui::SameLine();
    ImGui::Checkbox("Enabled", &e.enabled);
    ImGui::Checkbox("Clip children", &e.clip);
    if (selected) {
        ImGui::SliderInt("Grid (px)", &ui.grid, 1, 64);
        if (ImGui::Button("Snap offset to grid"))
            e.offset = glm::round(e.offset / float(ui.grid)) * float(ui.grid);
    } else ImGui::InputFloat2("Reference pixels", &source.reference.x);
    ImGui::BeginDisabled(!selected);
    ImGui::InputFloat2(InspectorFieldLabel("Anchor min"), &e.anchorMin.x);
    ImGui::InputFloat2(InspectorFieldLabel("Anchor max"), &e.anchorMax.x);
    ImGui::InputFloat2(InspectorFieldLabel("Offset (reference px)"), &e.offset.x);
    ImGui::InputFloat2(InspectorFieldLabel("Fixed size"), &e.size.x);
    ImGui::InputFloat2(InspectorFieldLabel("Relative size"), &e.relativeSize.x);
    ImGui::InputFloat2(InspectorFieldLabel("Pivot alignment"), &e.align.x);
    ImGui::InputFloat4(InspectorFieldLabel("Margins L T R B"), &e.margin.x);
    ImGui::EndDisabled();
    ImGui::InputFloat4(InspectorFieldLabel("Padding L T R B"), &e.padding.x);
    ImGui::InputFloat("Spacing", &e.spacing);
    ImGui::ColorEdit4("Background", &e.background.x);
    ImGui::ColorEdit4("Tint", &e.color.x);
    if (!hasLabel) str("Text", e.text);
    str("Localization key", e.textKey);
    int direction = int(e.direction);
    if (ImGui::Combo("Text direction", &direction, "Auto\0LTR\0RTL\0"))
        e.direction = TextDirection(direction);
    int alignment = e.textLogicalAlign + 1;
    if (ImGui::Combo("Text alignment", &alignment, "Legacy\0Left\0Right\0Center\0Start\0End\0"))
        e.textLogicalAlign = alignment - 1;
    ImGui::Checkbox("Mirror horizontal children for RTL", &e.mirrorRow);
    auto assetPick = [&](const char *label, AssetType type, std::string &id) {
        if (!state.assets)
            return;
        if (ImGui::BeginCombo(label, id.empty() ? "(default / none)" : id.c_str())) {
            if (ImGui::Selectable("(default / none)", id.empty()))
                id.clear();
            for (auto &[key, asset] : state.assets->Records())
                if (asset.type == type && !asset.missing &&
                    ImGui::Selectable(asset.relativePath.c_str(), id == key))
                    id = key;
            ImGui::EndCombo();
        }
    };
    assetPick("Font", AssetType::Font, e.font);
    assetPick("Image", AssetType::Texture, e.texture);
    ImGui::InputFloat("Font size", &e.fontSize);
    ImGui::InputFloat2("Text alignment legacy", &e.textAlign.x);
    ImGui::Checkbox("Wrap", &e.wrap);
    ImGui::Checkbox("Fit image", &e.fit);
    if (ImGui::Button("Copy style")) {
        clipboard = e;
        hasClipboard = true;
    }
    ImGui::SameLine();
    if (hasClipboard && ImGui::Button("Paste style to selected")) {
        if (selection.empty())
            selection.insert(e.id);
        for (auto &target : source.elements)
            if (selection.count(target.id)) {
                target.background = clipboard.background;
                target.color = clipboard.color;
                target.font = clipboard.font;
                target.fontSize = clipboard.fontSize;
                target.textLogicalAlign = clipboard.textLogicalAlign;
            }
    }
    str("Accessible label", e.accessibleLabel);
    str("Accessible description", e.description);
    ImGui::ColorEdit4("Focus indicator", &e.focusColor.x);
    if (ImGui::CollapsingHeader("Drag and drop")) {
        str("Drag category", e.dragType);
        str("Accept category", e.dropType);
        ImGui::TextWrapped("Matching nonempty categories permit transfer requests. JudasJS owns item "
                           "validation and mutation. Pointer drag or focus + Activate; Back cancels.");
    }
    if (e.kind == UIKind::Image)
        ImGui::TextWrapped("3D preview: bind an authored render-camera entity with "
                           "element.setPreviewCamera(camera). Disable its camera when the menu closes.");
    if (e.kind == UIKind::TextInput) {
        str("Placeholder", e.placeholder);
        ImGui::Checkbox("Read only", &e.readOnly);
        int maxBytes = int(e.maxBytes);
        if (ImGui::InputInt("Maximum UTF-8 bytes", &maxBytes))
            e.maxBytes = unsigned(std::clamp(maxBytes, 1, 16384));
        ImGui::TextWrapped("Single-line UTF-8; runtime selection uses extended grapheme indices. IME "
                           "composition is transient.");
    }
    if (e.kind == UIKind::List || e.kind == UIKind::Scroll) {
        ImGui::InputFloat("Row / scroll step", &e.rowHeight);
        ImGui::TextWrapped("Children of a Scroll container clip automatically. Virtual List rows come "
                           "from JS setItems; only visible rows are shaped/drawn.");
    }
    ImGui::InputFloat("Value", &e.value);
    ImGui::InputFloat("Minimum", &e.minimum);
    ImGui::InputFloat("Maximum", &e.maximum);
    if (selected && ImGui::Button("Delete element subtree")) {
        std::set<std::string> remove{e.id};
        bool more = true;
        while (more) {
            more = false;
            for (const auto &x : source.elements)
                if (remove.count(x.parent))
                    more |= remove.insert(x.id).second;
        }
        source.elements.erase(std::remove_if(source.elements.begin(), source.elements.end(),
                                             [&](const auto &x) { return remove.count(x.id); }),
                              source.elements.end());
        selected = 0;
    }
    ImGui::PopItemWidth();
    ImGui::EndDisabled();
    auto after = SerializeUIDocument(source);
    if (after != before)
        pending = true;
    if (!ImGui::IsAnyItemActive())
        flush();
    if (!source.Validate(error)) {
        ImGui::TextWrapped("Last-good source retained: %s", error.c_str());
        if (ImGui::Button("Discard invalid visual draft"))
            reloadTyped();
    } else if (state.uiPreviewRevision == 0 || after != before) {
        state.uiPreviewDocument = source;
        ++state.uiPreviewRevision;
    }
    if (ImGui::CollapsingHeader("Named UI source")) {
        if (textGeneration != document.Generation() && !sourceDirty) {
            CopyToBuffer(document.Source(), text.data(), text.size());
            textGeneration = document.Generation();
        }
        if (ImGui::InputTextMultiline("##ui-source", text.data(), text.size(), {0, 250}))
            sourceDirty = true;
        if (ImGui::Button("Discard named draft")) {
            sourceDirty = false;
            textGeneration = ~uint64_t(0);
        }
        if (ImGui::Button("Validate / apply UI source")) {
            if (flush() && document.Replace(text.data(), error))
                reloadTyped();
            else
                state.status = error;
        }
    }
    ImGui::EndChild();
    ImGui::TableNextColumn();
    ui.canvasFrame = ImGui::GetFrameCount();
    ImGui::TextUnformatted("Canvas");
    if (ImGui::Button("Desktop")) state.uiPreviewResolution = {1280,720};
    ImGui::SameLine();
    if (ImGui::Button("Phone")) state.uiPreviewResolution = {390,844};
    ImGui::SameLine();
    if (ImGui::Button("Rotate")) std::swap(state.uiPreviewResolution.x, state.uiPreviewResolution.y);
    ImGui::Checkbox("5% guide", &ui.guide);
    ImGui::SetItemTooltip("Preview only. This guide does not read device insets or change layout.");
    ImGui::SameLine();
    ImGui::Checkbox("Runtime canvas preview", &state.uiCanvasPreview);
    ImGui::InputInt2("Preview resolution", &state.uiPreviewResolution.x);
    state.uiPreviewResolution =
        glm::clamp(state.uiPreviewResolution, glm::ivec2(160, 90), glm::ivec2(2560, 1440));
    if (state.project) {
        auto &c = state.project->Settings().localization;
        if (state.previewLocale.empty())
            state.previewLocale = c.defaultLocale;
        if (ImGui::BeginCombo("Preview locale", state.previewLocale.c_str())) {
            for (auto &[tag, entry] : c.locales) {
                (void)entry;
                if (ImGui::Selectable(tag.c_str(), tag == state.previewLocale))
                    state.previewLocale = tag;
            }
            ImGui::EndCombo();
        }
    }
    const auto resolution = state.uiPreviewResolution;
    if (state.uiCanvasPreview && state.uiPreviewToken && ui.lastResolution == resolution &&
        ImGui::GetContentRegionAvail().x > 0) {
        const float scale = std::min(ImGui::GetContentRegionAvail().x / resolution.x,
                                     std::max(64.f, ImGui::GetContentRegionAvail().y - em) / resolution.y);
        const float width = resolution.x * scale, height = resolution.y * scale;
        ImGui::SetCursorPosX(ImGui::GetCursorPosX() + (ImGui::GetContentRegionAvail().x-width)*.5f);
        auto origin = ImGui::GetCursorScreenPos();
        ImGui::Image(ImTextureID(state.uiPreviewToken), {width, height}, {0, 1}, {1, 0});
        auto outline = [&](glm::vec2 lo, glm::vec2 hi, ImU32 colour) {
            ImGui::GetWindowDrawList()->AddRect({origin.x + lo.x*scale, origin.y + lo.y*scale},
                {origin.x + hi.x*scale, origin.y + hi.y*scale}, colour, 0, 0, 2);
        };
        ImGui::PushClipRect(origin, {origin.x + width, origin.y + height}, true);
        if (ui.guide) outline(glm::vec2(resolution)*.05f, glm::vec2(resolution)*.95f, IM_COL32(255,208,83,180));
        if (selected >= 0 && selected < int(source.elements.size())) {
            auto it = state.uiPreviewLayout.find(source.elements[selected].id);
            if (it != state.uiPreviewLayout.end() && it->second.visible) {
                const auto &box = it->second.rect;
                outline(box.position, box.position + box.size, IM_COL32(74,229,224,255));
            }
        }
        ImGui::PopClipRect();
        if (ImGui::IsItemHovered() && ImGui::IsMouseClicked(0)) {
            auto mouse = ImGui::GetMousePos();
            state.uiCanvasPick = {(mouse.x - origin.x) / width * state.uiPreviewResolution.x,
                                  (mouse.y - origin.y) / height * state.uiPreviewResolution.y};
        }
    }
    ui.lastResolution = state.uiCanvasPreview ? resolution : glm::ivec2{};
    ImGui::EndTable();
}
