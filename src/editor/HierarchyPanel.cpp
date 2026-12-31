#include "ComponentEditors.h"
#include "EditorPanelWidgets.h"
#include "EditorPanels.h"
#include "EditorWidgets.h"
#include "EditorWorkspace.h"
#include "EditorVisuals.h"
#include "Project.h"
#include "RuntimeWorld.h"
#include "imgui.h"
#include "imgui_internal.h"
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
#include "EditorAssetActions.h"
#include "EditorCreationMenu.h"
#include "PerformanceProfiler.h"

namespace {
CategoryMask MatchingHierarchyTags(const EditorPanelState &state) {
    CategoryMask result = 0;
    if (state.project && !state.hierarchySearch.empty())
        for (const auto &[id, name] : state.project->Settings().classification.tags.names)
            if (name.find(state.hierarchySearch) != std::string::npos)
                result |= CategoryBit(id);
    return result;
}
EditorVisuals::Icon HierarchyIcon(const SceneObject &object) {
    using Icon = EditorVisuals::Icon;
    if (object.characterMotor )
        return Icon::Person;
    if (object.renderCamera)
        return Icon::Camera;
    if (object.light)
        return Icon::Light;
    if (object.planet || object.gravity || object.celestial)
        return Icon::Globe;
    if (object.ui)
        return Icon::UI;
    if (object.audioEmitter || object.audioListener)
        return Icon::Audio;
    if (object.render && object.render->shape == SceneShape::Sprite)
        return Icon::Image;
    if (!object.scripts.empty() && !object.render)
        return Icon::Script;
    if (!object.render && !object.body)
        return Icon::Folder;
    return Icon::Cube;
}

constexpr const char *objectPayload = "JUDAS_SCENE_OBJECTS";

bool DragObjects(EditorDocument &doc, const SceneObject &object) {
    const bool starting = !ImGui::GetDragDropPayload();
    if (!ImGui::BeginDragDropSource(ImGuiDragDropFlags_PayloadAutoExpire)) return false;
    const bool select = starting && !doc.IsSelected(object.id);
    if (select) doc.Select(object.id);
    // Freeze the participants at drag start. A later selection or Undo may
    // invalidate the operation, but must never silently change its subjects.
    std::vector<std::uint64_t> ids{doc.Generation()};
    ids.insert(ids.end(), doc.Selection().begin(), doc.Selection().end());
    ImGui::SetDragDropPayload(objectPayload, ids.data(), ids.size() * sizeof(ids.front()), ImGuiCond_Once);
    if (doc.Selection().size() == 1) ImGui::TextUnformatted(object.name.c_str());
    else ImGui::Text("%zu selected objects", doc.Selection().size());
    ImGui::TextDisabled("Drop on a parent or the scene title");
    ImGui::EndDragDropSource();
    return select;
}

bool AcceptParentDrop(EditorDocument &doc, EditorPanelState &state, SceneObjectId parent,
                      const ImRect &area, ImGuiID id) {
    if (!ImGui::BeginDragDropTargetCustom(area, id)) return false;
    const auto *drop = ImGui::AcceptDragDropPayload(objectPayload);
    // ImGui clears the delivered payload inside EndDragDropTarget.
    const auto &ids = doc.Selection();
    const auto generation = doc.Generation();
    const bool delivered = drop != nullptr;
    const bool current = delivered && !ids.empty() && !doc.EditInProgress() &&
        size_t(drop->DataSize) == (ids.size() + 1) * sizeof(generation) &&
        !std::memcmp(drop->Data, &generation, sizeof(generation)) &&
        !std::memcmp(static_cast<const char *>(drop->Data) + sizeof(generation),
                     ids.data(), ids.size() * sizeof(ids.front()));
    ImGui::EndDragDropTarget();
    if (!delivered) return false;
    if (!current) {
        state.status = "The selection changed. Drag the objects again.";
        return false;
    }
    if (doc.IsSelected(parent)) {
        state.status = "Drop on a different object to change the parent.";
        return false;
    }
    const auto roots = doc.SelectionRoots();
    return std::any_of(roots.begin(), roots.end(), [&](auto id) {
        const auto *object = doc.GetScene().Find(id);
        return object && object->parent != parent;
    }); // Apply through Set parent after drawing, avoiding a redundant transform round trip.
}
} // namespace

void ResetEditorHierarchyView(EditorPanelState &state) {
    state.hierarchyObservedSelection = kInvalidSceneObjectId;
    state.revealHierarchyObject = kInvalidSceneObjectId;
    state.collapsedHierarchyParents.clear();
    state.collapsedSearchParents.clear();
    state.hierarchyKeyboardTarget = kInvalidSceneObjectId;
    state.hierarchySearch.clear();
}

void DrawHierarchyPanel(EditorDocument &doc, EditorPanelState &state, EditorRequests &requests) {
    if (!state.showHierarchy)
        return;
    JUDAS_PROFILE_SCOPE("Editor hierarchy");
    if (state.hierarchyObservedSelection != doc.Selected()) {
        state.hierarchyObservedSelection = doc.Selected();
        state.revealHierarchyObject = doc.Selected();
    }
    const auto reveal = state.revealHierarchyObject;
    if (reveal && doc.GetScene().Find(reveal)) {
        // Reveal the tab without taking keyboard focus away from Scene or a
        // property field. A selection made in Scene can also reopen the panel.
        if (auto *window = ImGui::FindWindowByName("Hierarchy"))
            if (window->DockNode && window->DockNode->TabBar) {
                window->DockNode->SelectedTabId = window->TabId;
                window->DockNode->TabBar->SelectedTabId = window->TabId;
                window->DockNode->TabBar->VisibleTabId = window->TabId;
                // NextSelectedTabId is deliberately not used: docking treats
                // it as a navigation-focus request, which would steal Scene's keys.
            }
        std::set<SceneObjectId> visited;
        for (auto *object = doc.GetScene().Find(reveal); object && visited.insert(object->id).second;
             object = doc.GetScene().Find(object->parent)) {
            state.collapsedHierarchyParents.erase(object->parent);
            state.collapsedSearchParents.erase(object->parent);
        }
        const auto &filtered = doc.HierarchyRows(state.hierarchySearch, MatchingHierarchyTags(state));
        if (std::none_of(filtered.begin(), filtered.end(),
                         [reveal](const auto &row) { return row.id == reveal; }))
            state.hierarchySearch.clear();
    }
    if (!BeginEditorPanel("Hierarchy", &state.showHierarchy, state,
                          reveal ? ImGuiWindowFlags_NoFocusOnAppearing : 0)) {
        ImGui::End();
        return;
    }
    const bool editing = state.mode == EditorMode::Edit;
    Scene &scene = doc.GetScene();
    HandleHierarchyRenameShortcut(doc, state);
    const auto inspectSelection = [&] {
        state.hierarchyObservedSelection = doc.Selected();
        // Returning to selection never discards an open tool's draft.
        if (state.showRoadSpline || state.showLakeBrush) {
            state.showRoadSpline = state.showLakeBrush = state.session.reviewPlay = false;
            state.session.active = EditorToolSession::Select;
        }
    };
    const float scale = ImGui::GetIO().FontGlobalScale;
    char search[256];
    CopyToBuffer(state.hierarchySearch, search, sizeof(search));
    if (EditorDesign::Search("##hierarchySearch", "Find object", search, sizeof(search))) {
        state.hierarchySearch = search;
        state.collapsedSearchParents.clear();
    }
    ImGui::Spacing();
    ImGui::PushFont(EditorVisuals::HeadingFont());
    const auto &name = scene.Settings().name;
    ImGui::PushTextWrapPos(0);
    const auto titleAt = ImGui::GetCursorScreenPos();
    const auto titleWidth = ImGui::GetContentRegionAvail().x;
    ImGui::TextUnformatted(name.empty() ? "Scene" : name.c_str());
    const ImRect titleArea(titleAt, {titleAt.x + titleWidth, ImGui::GetItemRectMax().y});
    ImGui::PopTextWrapPos();
    ImGui::PopFont();
    ImGui::SetItemTooltip("%zu objects. Drop an object here to move it to the scene root.", scene.Objects().size());
    ImGui::Separator();
    if (editing && ImGui::SmallButton("Scene settings")) {
        state.showSceneSettings = true;
        ImGui::SetWindowFocus("Scene settings");
    }
    SceneObjectId toDelete = kInvalidSceneObjectId;
    SceneObjectId reparentTo = kInvalidSceneObjectId;
    bool reparent = editing && AcceptParentDrop(doc, state, 0, titleArea, ImGui::GetID("##rootDrop"));
    SceneObjectId navigate = kInvalidSceneObjectId;
    int move = 0;
    SceneObjectId moveId = kInvalidSceneObjectId;
    const float footerHeight = std::max(ImGui::GetFrameHeight(), 32.f * scale) +
                               ImGui::GetStyle().ItemSpacing.y;
    ImGui::BeginChild("list", ImVec2(0.0f, -footerHeight));
    const auto matchingTags = MatchingHierarchyTags(state);
    const auto &matchedRows = doc.HierarchyRows(state.hierarchySearch, matchingTags);
    auto &collapsed = state.hierarchySearch.empty() ? state.collapsedHierarchyParents : state.collapsedSearchParents;
    std::vector<EditorHierarchyRow> foldedRows;
    const auto &rows = [&]() -> const std::vector<EditorHierarchyRow> & {
        if (collapsed.empty())
            return matchedRows;
        foldedRows.reserve(matchedRows.size());
        unsigned foldedDepth = ~0u;
        for (const auto &row : matchedRows) {
            if (row.depth > foldedDepth)
                continue;
            foldedDepth = ~0u;
            foldedRows.push_back(row);
            if (row.visibleChildren && collapsed.count(row.id))
                foldedDepth = row.depth;
        }
        return foldedRows;
    }();
    // An aligned disclosure column prevents a leaf from appearing level
    // with its parent. Flat scenes can use the whole rail for names.
    const bool tree = std::any_of(matchedRows.begin(), matchedRows.end(),
                                 [](const auto &row) { return row.visibleChildren; });
    const float arrowSize = tree ? 20.f * scale : 0.f;
    const auto focusTarget = state.hierarchyKeyboardTarget;
    state.hierarchyKeyboardTarget = kInvalidSceneObjectId;
    const auto revealRow =
        std::find_if(rows.begin(), rows.end(), [reveal](const auto &row) { return row.id == reveal; });
    // ImGui snaps item positions to pixels. A fractional row pitch would
    // round differently above the viewport and change the scroll extent.
    const float spacing = ImGui::GetStyle().ItemSpacing.y;
    const float rowPitch =
        std::floor(std::max(ImGui::GetTextLineHeightWithSpacing(), 23.f * scale) + spacing);
    const float rowHeight = rowPitch - spacing;
    std::size_t submitted = 0;
    const auto drawRow = [&](std::size_t index) {
        const auto &row = rows[index];
        ++submitted;
        const SceneObject &o = scene.Objects()[row.sceneIndex];
        ImGui::PushID(static_cast<int>(o.id));
        const bool selected = doc.IsSelected(o.id);
        if (editing && state.renamingId == o.id) {
            char buffer[256];
            CopyToBuffer(state.renameBuffer, buffer, sizeof(buffer));
            ImGui::SetKeyboardFocusHere();
            if (ImGui::InputText("##rename", buffer, sizeof(buffer),
                                 ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_AutoSelectAll)) {
                if (SceneObject *target = scene.Find(o.id)) {
                    doc.BeginEdit();
                    target->name = buffer;
                    doc.CommitEdit();
                }
                state.renamingId = kInvalidSceneObjectId;
            } else {
                state.renameBuffer = buffer;
                if (ImGui::IsItemDeactivated() || ImGui::IsKeyPressed(ImGuiKey_Escape))
                    state.renamingId = kInvalidSceneObjectId;
            }
            ImGui::PopID();
            return;
        }
        std::string label = o.name.empty() ? "(unnamed)" : o.name;
        if (state.runtime) {
            if (const EntityRecord *e = state.runtime->FindEntity(o.id)) {
                label += e->lifecycle == EntityLifecycle::Destroyed
                             ? "  [destroyed]"
                             : std::string("  [") + FidelityName(e->fidelity) + "]";
            }
        }
        // Problem indicator: a mesh render whose asset does not resolve.
        bool broken = false;
        if (o.render && o.render->shape == SceneShape::Mesh) {
            const AssetRecord *record = state.assets && !o.render->meshAsset.empty()
                                            ? state.assets->Find(o.render->meshAsset)
                                            : nullptr;
            broken = !record || record->missing;
        }
        if (broken)
            label += "  (!)";
        label += "##" + std::to_string(o.id);
        const float indentation = std::min(float(row.depth) * 19.f * scale,
            std::max(0.f, ImGui::GetContentRegionAvail().x - 113.f * scale));
        if (indentation > 0)
            ImGui::Indent(indentation);
        const auto textColor = ImGui::GetColorU32(broken ? ImVec4(1.0f, 0.55f, 0.3f, 1.0f)
                                                         : ImGui::GetStyleColorVec4(ImGuiCol_Text));
        const bool hasChildren = row.visibleChildren != 0;
        const auto start = ImGui::GetCursorScreenPos();
        const auto pointer = ImGui::GetIO().MousePos;
        const bool overDisclosure = hasChildren && pointer.x >= start.x && pointer.x < start.x + arrowSize &&
                                    pointer.y >= start.y && pointer.y < start.y + rowHeight;
        ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, {4 * scale, ImGui::GetStyle().FramePadding.y});
        const bool activated = EditorDesign::Row(label.c_str(), selected, {0, rowHeight}, true,
                                                  arrowSize + 18.f * scale);
        ImGui::PopStyleVar();
        const auto rowId = ImGui::GetItemID();
        const auto &navigation = *ImGui::GetCurrentContext();
        const bool navigationActivated = navigation.NavActivateId == rowId ||
                                         navigation.NavActivatePressedId == rowId;
        // Pointer presses on the disclosure arrow fold without selecting.
        // A resting pointer must not suppress keyboard/gamepad activation.
        if (activated && (!overDisclosure || navigationActivated)) {
            if (ImGui::GetIO().KeyShift)
                doc.SelectRange(o.id, rows, ImGui::GetIO().KeyCtrl);
            else
                doc.Select(o.id, ImGui::GetIO().KeyCtrl);
            inspectSelection();
            if (editing && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
                state.renamingId = o.id;
                state.renameBuffer = o.name;
            }
        }
        const auto rowMinimum = ImGui::GetItemRectMin(), rowMaximum = ImGui::GetItemRectMax();
        auto *draw = ImGui::GetWindowDrawList();
        const float glyph = 14.f * scale;
        const float rowTop = rowMinimum.y + (rowMaximum.y - rowMinimum.y - glyph) * .5f;
        const bool folded = hasChildren && collapsed.count(o.id) != 0;
        if (focusTarget == o.id && ImGui::IsWindowFocused()) {
            ImGui::SetFocusID(rowId, ImGui::GetCurrentWindow());
            ImGui::SetNavCursorVisible(true);
        }
        if (ImGui::IsItemFocused() && ImGui::IsWindowFocused() && !ImGui::IsAnyItemActive() &&
            !ImGui::GetIO().KeyCtrl && !ImGui::GetIO().KeyAlt && !ImGui::GetIO().KeyShift) {
            if (ImGui::IsKeyPressed(ImGuiKey_LeftArrow, false)) {
                ImGui::NavMoveRequestCancel();
                if (hasChildren && !folded) collapsed.insert(o.id);
                else navigate = o.parent;
            } else if (ImGui::IsKeyPressed(ImGuiKey_RightArrow, false)) {
                ImGui::NavMoveRequestCancel();
                if (folded) collapsed.erase(o.id);
                else if (hasChildren && index + 1 < rows.size()) navigate = rows[index + 1].id;
            }
        }
        if (hasChildren) {
            const ImVec2 center{rowMinimum.x + arrowSize * .5f, rowMinimum.y + rowHeight * .5f};
            const float r = 4.5f * scale;
            if (folded)
                draw->AddTriangleFilled({center.x - r * .5f, center.y - r},
                                        {center.x - r * .5f, center.y + r}, {center.x + r, center.y},
                                        textColor);
            else
                draw->AddTriangleFilled({center.x - r, center.y - r * .5f},
                                        {center.x + r, center.y - r * .5f}, {center.x, center.y + r},
                                        textColor);
            if (ImGui::IsItemHovered() && ImGui::IsMouseClicked(ImGuiMouseButton_Left) &&
                ImGui::GetIO().MousePos.x < rowMinimum.x + arrowSize) {
                if (folded)
                    collapsed.erase(o.id);
                else
                    collapsed.insert(o.id);
            }
        }
        EditorVisuals::DrawIcon(draw, HierarchyIcon(o), {rowMinimum.x + arrowSize + 5.f * scale, rowTop},
                                glyph,
                                selected ? ImGui::GetColorU32(EditorVisuals::AccentColor()) : textColor);
        if (o.id == reveal) {
            ImGui::SetScrollFromPosY(rowMinimum.y - ImGui::GetWindowPos().y + rowHeight * .5f, .5f);
            state.revealHierarchyObject = kInvalidSceneObjectId;
        }
        if (row.depth) {
            const float branchX = rowMinimum.x - 9.f * scale;
            const float middle = (rowMinimum.y + rowMaximum.y) * .5f;
            const auto line = ImGui::GetColorU32(selected ? ImGuiCol_Text : ImGuiCol_TextDisabled, .55f);
            const bool nextSibling = index + 1 < rows.size() && rows[index + 1].depth == row.depth;
            draw->AddLine({branchX, rowMinimum.y - spacing}, {branchX, nextSibling ? rowMaximum.y : middle}, line);
            draw->AddLine({branchX, middle}, {rowMinimum.x + (hasChildren ? 1.f : arrowSize), middle}, line);
        }
        if (editing) {
            const bool dragFromArrow = hasChildren && ImGui::GetIO().MouseClickedPos[0].x < start.x + arrowSize;
            if (!dragFromArrow && !doc.EditInProgress() && DragObjects(doc, o))
                inspectSelection(); // Do not recenter the list under a drag that selected its source.
            if (AcceptParentDrop(doc, state, o.id, {rowMinimum, rowMaximum}, rowId)) {
                reparentTo = o.id;
                reparent = true;
            }
        }
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal) && !ImGui::GetDragDropPayload()) {
            const std::string indicators = ComponentIndicators(o);
            ImGui::BeginTooltip();
            ImGui::TextUnformatted(o.name.empty() ? "(unnamed)" : o.name.c_str());
            if (hasChildren)
                ImGui::Text("%s %zu %s", folded ? "Show" : "Hide", row.visibleChildren,
                            row.visibleChildren == 1 ? "child" : "children");
            ImGui::TextDisabled("ID %llu  /  %s", static_cast<unsigned long long>(o.id),
                                indicators.empty() ? "empty object" : indicators.c_str());
            if (!o.authoringFolder.empty())
                ImGui::Text("Folder: %s", o.authoringFolder.c_str());
            if (const auto *parent = scene.Find(o.parent))
                ImGui::Text("Parent: %s", parent->name.c_str());
            if (broken)
                ImGui::TextColored({1, .55f, .3f, 1}, "Mesh asset is missing or unknown");
            ImGui::TextDisabled("Ctrl: add selection   Shift: select range");
            ImGui::EndTooltip();
        }
        if (editing && ImGui::BeginPopupContextItem()) {
            if (!selected) {
                doc.Select(o.id);
                // This is an internal hierarchy selection, just like a left
                // click. Keep the row beside its open context menu rather
                // than treating it as an external Scene reveal next frame.
                inspectSelection();
            }
            if (ImGui::BeginMenu("Create child")) {
                DrawEditorCreationItems(state, requests, o.id);
                ImGui::EndMenu();
            }
            ImGui::Separator();
            if (ImGui::MenuItem("Focus", "F"))
                requests.focusSelection = true;
            ImGui::Separator();
            if (ImGui::MenuItem("Rename", "F2", false, doc.Selection().size() == 1))
                BeginEditorRename(doc, state);
            if (ImGui::MenuItem("Duplicate"))
                requests.duplicateId = o.id;
            if (ImGui::BeginMenu("Set parent")) {
                if (ImGui::MenuItem("Scene root")) {
                    reparentTo = 0;
                    reparent = true;
                }
                ImGui::Separator();
                static ImGuiTextFilter parentFilter;
                if (ImGui::IsWindowAppearing())
                    parentFilter.Clear();
                parentFilter.Draw("Find parent");
                for (const auto &candidate : scene.Objects()) {
                    if (doc.IsSelected(candidate.id) || !parentFilter.PassFilter(candidate.name.c_str()))
                        continue;
                    ImGui::PushID(static_cast<int>(candidate.id));
                    if (ImGui::MenuItem(candidate.name.c_str())) {
                        reparentTo = candidate.id;
                        reparent = true;
                    }
                    ImGui::PopID();
                }
                ImGui::EndMenu();
            }
            if (ImGui::MenuItem("Move up")) {
                move = -1;
                moveId = o.id;
            }
            if (ImGui::MenuItem("Move down")) {
                move = 1;
                moveId = o.id;
            }
            if (ImGui::MenuItem("Delete"))
                toDelete = o.id;
            ImGui::EndPopup();
        }
        if (indentation > 0)
            ImGui::Unindent(indentation);
        ImGui::PopID();
    };
    // Inline rename has a different row height. Keep popup owners submitted
    // even if the list scrolls while their context menu is open.
    if (state.renamingId != kInvalidSceneObjectId ||
        ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel)) {
        for (std::size_t i = 0; i < rows.size(); ++i)
            drawRow(i);
    } else {
        ImGuiListClipper clipper;
        clipper.Begin(static_cast<int>(rows.size()), rowPitch);
        if (revealRow != rows.end())
            clipper.IncludeItemByIndex(static_cast<int>(revealRow - rows.begin()));
        while (clipper.Step())
            for (int i = clipper.DisplayStart; i < clipper.DisplayEnd; ++i)
                drawRow(i);
    }
    JUDAS_PROFILE_COUNTER("Hierarchy matched rows", double(rows.size()), ProfileCounterMode::Latest);
    JUDAS_PROFILE_COUNTER("Hierarchy submitted rows", double(submitted), ProfileCounterMode::Latest);
    DrawHierarchyCreationPopup(state, requests);
    ImGui::EndChild();
    if (navigate && scene.Find(navigate)) {
        doc.Select(navigate);
        inspectSelection();
        state.revealHierarchyObject = state.hierarchyKeyboardTarget = navigate;
    }
    const bool single = editing && doc.Selection().size() == 1 && doc.SelectedObject();
    const float actionsWidth = 78.f * scale;
    const float childWidth = ImGui::GetContentRegionAvail().x - ImGui::GetStyle().ItemSpacing.x - actionsWidth;
    const bool showChildAction = single && childWidth >= ImGui::CalcTextSize("Add child").x + 12 * scale;
    if (showChildAction) {
        const auto *parent = doc.SelectedObject();
        ImGui::PushID(static_cast<int>(parent->id));
        if (EditorDesign::ActionButton("Add child", EditorDesign::Tone::Secondary, {childWidth, 0}))
            ImGui::OpenPopup("##newChild");
        ImGui::SetItemTooltip("Create an object under %s", parent->name.c_str());
        ImGui::SetNextWindowSizeConstraints({0, 0}, {FLT_MAX, ImGui::GetTextLineHeightWithSpacing() * 17});
        if (ImGui::BeginPopup("##newChild")) {
            ImGui::TextDisabled("New child of %s", parent->name.c_str());
            DrawEditorCreationItems(state, requests, parent->id);
            ImGui::EndPopup();
        }
        ImGui::PopID();
    } else ImGui::TextDisabled("%zu objects", scene.Objects().size());
    ImGui::SameLine(std::max(ImGui::GetCursorPosX(), ImGui::GetWindowContentRegionMax().x - actionsWidth));
    if (editing) {
        ImGui::BeginDisabled(doc.Selected() == kInvalidSceneObjectId);
        if (EditorDesign::ActionButton("Actions", EditorDesign::Tone::Quiet, {78.f * scale, 0}))
            ImGui::OpenPopup("##selectionActions");
        ToolbarHint("Duplicate, group or delete the selection");
        if (ImGui::BeginPopup("##selectionActions")) {
            if (single && !showChildAction && ImGui::BeginMenu("Create child")) {
                DrawEditorCreationItems(state, requests, doc.Selected());
                ImGui::EndMenu();
            }
            if (ImGui::MenuItem("Focus selection", "F"))
                requests.focusSelection = true;
            if (ImGui::MenuItem("Duplicate selection", "Ctrl+D")) {
                std::string error;
                if (!doc.DuplicateSelection(error))
                    state.status = error;
            }
            if (ImGui::MenuItem("Group in folder")) {
                std::string error;
                if (!doc.GroupSelection(error))
                    state.status = error;
            }
            if (ImGui::MenuItem("Delete selection", "Delete"))
                toDelete = doc.Selected();
            ImGui::EndPopup();
        }
        ImGui::EndDisabled();
    }
    DrawHierarchyCreationPopup(state, requests);
    if (reparent) {
        std::string error;
        if (doc.ReparentSelection(reparentTo, error)) {
            state.status = "Parent changed. World placement preserved.";
            state.revealHierarchyObject = doc.Selected();
        } else state.status = "Parent change rejected: " + error;
    }
    if (toDelete != kInvalidSceneObjectId) {
        std::string error;
        if (!doc.DeleteSelection(error,state.assets))
            state.status = "Deletion rejected: " + error;
        else
            state.status = "Deleted selected hierarchies";
    }
    if (move != 0) {
        doc.BeginEdit();
        scene.MoveObject(moveId, move);
        doc.CommitEdit();
    }
    ImGui::End();
}
