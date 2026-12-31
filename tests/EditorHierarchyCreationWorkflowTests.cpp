#include "Prefab.h"
#include "Project.h"
#include <filesystem>
#include "SceneSerialization.h"
#include "editor/EditorCreationMenu.h"
#include "editor/EditorDocument.h"
#include "editor/EditorPanels.h"
#include "imgui.h"
#include "imgui_internal.h"
#include <algorithm>
#include <glm/gtc/quaternion.hpp>
#include <cmath>
#include <cstdio>
#include <stdexcept>
#include <string>

namespace {
unsigned checks = 0, failures = 0;
bool Check(bool condition, const char *message) {
    ++checks;
    failures += !condition;
    std::printf("%s %s\n", condition ? "PASS" : "FAIL", message);
    std::fflush(stdout);
    return condition;
}

class HierarchyFrames {
  public:
    HierarchyFrames() {
        ImGui::CreateContext();
        auto &io = ImGui::GetIO();
        io.IniFilename = nullptr;
        io.LogFilename = nullptr;
        io.DisplaySize = {1280, 800};
        io.DeltaTime = 1.f / 60;
        io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
        unsigned char *pixels;
        int width, height;
        io.Fonts->GetTexDataAsRGBA32(&pixels, &width, &height);

        panels.showHierarchy = true;
        panels.cameraFocus = {3, 4, 5};
        parent = doc.GetScene().CreateObject("Rotated parent").id;
        auto *object = doc.GetScene().Find(parent);
        object->transform.position = {10, 20, 30};
        object->transform.rotation = glm::angleAxis(.6f, glm::normalize(glm::vec3(1, 2, 3)));
        object->transform.scale = {2, 3, 4};
        unrelated = doc.GetScene().CreateObject("Existing Game menu").id;
        doc.Select(unrelated);
        Frame();
        Frame();
    }
    ~HierarchyFrames() {
        ImGui::DestroyContext();
    }
    EditorRequests Frame() {
        EditorRequests requests;
        ImGui::NewFrame();
        ImGui::SetNextWindowPos({20, 20}, ImGuiCond_Always);
        ImGui::SetNextWindowSize({420, 730}, ImGuiCond_Always);
        DrawHierarchyPanel(doc, panels, requests);
        ImGui::Render();
        if (!requests.createKind.empty()) {
            ++emitted;
            lastCreation = requests;
        }
        return requests;
    }
    ImGuiWindow *List() const {
        auto *hierarchy = ImGui::FindWindowByName("Hierarchy");
        for (auto *window : ImGui::GetCurrentContext()->Windows)
            if (window->ParentWindow == hierarchy &&
                std::string(window->Name).find("/list_") != std::string::npos)
                return window;
        return nullptr;
    }
    void Move(ImVec2 point) {
        ImGui::GetIO().AddMousePosEvent(point.x, point.y);
        Frame();
        Frame();
    }
    void Click(int button) {
        ImGui::GetIO().AddMouseButtonEvent(button, true);
        Frame();
        ImGui::GetIO().AddMouseButtonEvent(button, false);
        Frame();
        Frame();
    }
    ImGuiWindow *Popup(unsigned depth = 0) const {
        const auto &stack = ImGui::GetCurrentContext()->OpenPopupStack;
        return stack.Size > int(depth) ? stack[depth].Window : nullptr;
    }
    // Real native hit testing finds the requested visible label. This does not
    // activate an ID, inject a request, or assume the height/order of menus.
    bool HoverItem(ImGuiWindow *window, const char *label) {
        const auto expected = window->GetID(label);
        const float x = window->InnerClipRect.Min.x + std::min(50.f, window->InnerClipRect.GetWidth() * .5f);
        const float stride = std::max(1.f, ImGui::GetFontSize() * .4f);
        const float first = window->InnerClipRect.Min.y + 2;
        const float last = window->InnerClipRect.Max.y - 2;
        for (float y = first; y < last; y += stride) {
            Move({x, y});
            if (ImGui::GetCurrentContext()->HoveredId == expected)
                return true;
        }
        std::printf("Missing hovered label %s in %s (%.1f .. %.1f)\n", label, window->Name, first, last);
        return false;
    }
    bool OpenChildMenu() {
        const auto *list = List();
        if (!Check(list, "actual Hierarchy owns its list window"))
            return false;
        const float rowHeight = std::max(ImGui::GetTextLineHeightWithSpacing(), 23.f);
        Move({list->WorkRect.Min.x + 40, list->DC.CursorStartPos.y + rowHeight * .5f});
        Click(ImGuiMouseButton_Right);
        auto *popup = Popup();
        if (!Check(popup, "right-clicking an actual object row opens its context menu"))
            return false;
        if (!Check(doc.Selected() == parent,
                   "row context action targets the clicked object, not the old selection"))
            return false;
        if (!Check(HoverItem(popup, "Create child"), "native pointer finds the actual Create child action"))
            return false;
        Click(ImGuiMouseButton_Left);
        for (int i = 0; i < 15; ++i)
            Frame();
        return Check(Popup(1), "Create child opens its real nested object-type menu");
    }
    void CloseMenus() {
        ImGui::GetIO().AddKeyEvent(ImGuiKey_Escape, true);
        Frame();
        ImGui::GetIO().AddKeyEvent(ImGuiKey_Escape, false);
        Frame();
        ImGui::GetIO().AddKeyEvent(ImGuiKey_Escape, true);
        Frame();
        ImGui::GetIO().AddKeyEvent(ImGuiKey_Escape, false);
        Frame();
    }
    EditorDocument doc;
    EditorPanelState panels;
    EditorRequests lastCreation;
    SceneObjectId parent = 0, unrelated = 0;
    unsigned emitted = 0;
};

void DirectTreeEditing() {
    HierarchyFrames ui;
    auto &io = ImGui::GetIO();
    auto *list = ui.List();
    if (!Check(list, "Hierarchy list present for pointer drag")) return;
    // Use a translated parent so keeping local position by accident would be visible.
    auto *root = ui.doc.GetScene().Find(ui.parent);
    root->transform.rotation = {1, 0, 0, 0};
    root->transform.scale = {1, 1, 1};
    auto &initial = ui.doc.GetScene().Find(ui.unrelated)->transform;
    initial.rotation = glm::angleAxis(.4f, glm::normalize(glm::vec3(2, 1, 3)));
    initial.scale = {1, 2, 3};
    const auto world = initial;
    std::string before;
    SaveSceneToString(ui.doc.GetScene(), before);
    const auto row = [&](unsigned index) {
        const float gap = ImGui::GetStyle().ItemSpacing.y;
        const float pitch = std::floor(std::max(ImGui::GetTextLineHeightWithSpacing(),
                                                23.f * io.FontGlobalScale) + gap);
        return ImVec2{list->DC.CursorStartPos.x + 70, list->DC.CursorStartPos.y + pitch * (index + .45f)};
    };
    const auto beginDrag = [&](ImVec2 from) {
        // Separate drags must not be a double click (Rename).
        for (int n = 0; n < 20; ++n) ui.Frame();
        ui.Move(from);
        io.AddMouseButtonEvent(ImGuiMouseButton_Left, true);
        ui.Frame();
        ui.Move({from.x + 26, from.y});
    };
    const auto release = [&](bool interrupt = false) {
        Check(ImGui::GetDragDropPayload() != nullptr, "real pointer owns a Hierarchy drag");
        if (interrupt) ui.doc.Select(0);
        io.AddMouseButtonEvent(ImGuiMouseButton_Left, false);
        ui.Frame();
        ui.Frame();
    };
    const auto drag = [&](ImVec2 from, ImVec2 to, bool interrupt = false) {
        beginDrag(from);
        ui.Move(to);
        release(interrupt);
    };
    drag(row(1), row(0), true);
    Check(!ui.doc.GetScene().Find(ui.unrelated)->parent && !ui.doc.CanUndo() &&
              ui.panels.status.find("selection changed") != std::string::npos,
          "changing the selection in mid-drag cannot move a different object");
    drag(row(1), row(0));
    auto *child = ui.doc.GetScene().Find(ui.unrelated);
    if (!Check(child && child->parent == ui.parent &&
               glm::length(child->transform.position - glm::vec3(-10, -20, -30)) < .0001f,
               "dropping on a parent retains the child's world position"))
        return;
    std::string after, actual;
    SaveSceneToString(ui.doc.GetScene(), after);
    drag(row(0), row(1));
    SaveSceneToString(ui.doc.GetScene(), actual);
    Check(after == actual && ui.panels.status.find("rejected") != std::string::npos,
          "dragging a parent onto its descendant is rejected atomically");
    ui.doc.Undo();
    SaveSceneToString(ui.doc.GetScene(), actual);
    Check(before == actual && !ui.doc.CanUndo(), "one undo restores the complete pre-drag hierarchy");
    ui.doc.Redo();
    ui.Frame();
    SaveSceneToString(ui.doc.GetScene(), actual);
    Check(after == actual, "redo restores child, parent and local transforms");
    const auto key = [&](ImGuiKey arrow) {
        io.AddKeyEvent(arrow, true);
        ui.Frame();
        io.AddKeyEvent(arrow, false);
        ui.Frame();
        ui.Frame();
    };
    for (int n = 0; n < 20; ++n) ui.Frame(); // Finish the preceding drag's double-click interval.
    ui.Move(row(0));
    ui.Click(ImGuiMouseButton_Left);
    Check(ui.doc.Selected() == ui.parent && !ui.panels.renamingId && ImGui::GetCurrentContext()->NavWindow == list,
          "clicking the parent label selects it and gives the tree keyboard focus");
    key(ImGuiKey_LeftArrow);
    Check(ui.doc.Selected() == ui.parent && ui.panels.collapsedHierarchyParents.count(ui.parent),
          "Left folds the focused branch without changing selection");
    key(ImGuiKey_RightArrow);
    Check(ui.doc.Selected() == ui.parent && !ui.panels.collapsedHierarchyParents.count(ui.parent),
          "Right unfolds the branch");
    key(ImGuiKey_RightArrow);
    Check(ui.doc.Selected() == ui.unrelated, "Right enters the first child");
    key(ImGuiKey_LeftArrow);
    Check(ui.doc.Selected() == ui.parent, "Left on a child selects its parent");
    SaveSceneToString(ui.doc.GetScene(), actual);
    Check(after == actual, "tree keyboard navigation is not an edit");

    // The title is a custom drop target. Find it through real hit testing while
    // dragging, independent of wrapped text and controls above the list.
    auto *hierarchy = list->ParentWindow;
    const auto target = hierarchy->GetID("##rootDrop");
    auto &context = *ImGui::GetCurrentContext();
    beginDrag(row(1));
    const float stride = std::max(1.f, ImGui::GetFontSize() * .4f);
    for (float y = hierarchy->InnerClipRect.Min.y; y < list->Pos.y; y += stride) {
        ui.Move({hierarchy->WorkRect.GetCenter().x, y});
        if (context.DragDropAcceptIdCurr == target) {
            ui.Move(context.DragDropTargetRect.GetCenter());
            break;
        }
    }
    Check(context.DragDropAcceptIdCurr == target, "scene title accepts the pointer drag");
    release();
    child = ui.doc.GetScene().Find(ui.unrelated);
    Check(child && !child->parent && glm::length(child->transform.position) < .0001f,
          "dropping onto the scene title returns the child to the root");
    Check(child && glm::length(child->transform.scale - world.scale) < .0001f &&
              std::abs(glm::dot(child->transform.rotation, world.rotation)) > .99999f,
          "unparenting retains world scale and rotation");
    ui.doc.Undo();
    SaveSceneToString(ui.doc.GetScene(), actual);
    Check(actual == after, "one undo restores the exact parented scene after the title drop");
}

void ActualChildShape(const char *label, const char *kind) {
    HierarchyFrames ui;
    if (!ui.OpenChildMenu())
        return;
    Check(ui.emitted == 0, "opening Create child alone never creates a game menu or other object");
    if (!Check(ui.HoverItem(ui.Popup(1), label), "native pointer reaches requested shape in the nested menu"))
        return;
    ui.Click(ImGuiMouseButton_Left);
    const auto request = ui.lastCreation;
    if (!Check(ui.emitted == 1 && request.createKind == kind && request.createParent == ui.parent,
               "actual row/submenu pointer click emits exactly the requested shape and parent"))
        return;
    std::string before;
    SaveSceneToString(ui.doc.GetScene(), before);
    const auto id = CreateObjectOfKind(ui.doc, request.createKind, request.createPosition, "", nullptr,
                                       request.createParent);
    const auto *created = ui.doc.GetScene().Find(id);
    Check(created && created->parent == ui.parent && created->transform.position == glm::vec3(0) &&
              created->transform.rotation == glm::quat(1, 0, 0, 0) &&
              created->transform.scale == glm::vec3(1),
          "created shape has the exact parent with identity parent-local placement");
    Check(created && created->name != "Existing Game menu" && !created->ui && created->render &&
              created->body,
          "shape creation produces real render/collision components, never a UI game-menu object");
    Scene flattened;
    std::string error;
    Check(FlattenHierarchy(ui.doc.GetScene(), flattened, error) && flattened.Find(id) &&
              glm::length(flattened.Find(id)->transform.position - glm::vec3(10, 20, 30)) < 1.e-6f,
          "child world placement follows the translated rotated scaled parent");
    Check(ui.doc.Selected() == id && ui.doc.Selection().size() == 1,
          "newly created child is immediately the sole selected object");
    const auto &rows = ui.doc.HierarchyRows("");
    const auto parentRow =
        std::find_if(rows.begin(), rows.end(), [&](const auto &row) { return row.id == ui.parent; });
    const bool directlyBelowParent = parentRow != rows.end() && parentRow + 1 != rows.end() &&
                                     (parentRow + 1)->id == id &&
                                     (parentRow + 1)->depth == parentRow->depth + 1;
    Check(
        directlyBelowParent,
        "actual hierarchy rows show the new child directly beneath its real parent, before unrelated Game menu");
    ui.doc.Undo();
    std::string after;
    SaveSceneToString(ui.doc.GetScene(), after);
    Check(before == after && ui.doc.GetScene().Find(ui.parent) && ui.doc.GetScene().Find(ui.unrelated),
          "one Undo restores exact authored bytes and preserves parent and unrelated Game menu");
    ui.doc.Redo();
    Check(ui.doc.GetScene().Find(id) && ui.doc.GetScene().Find(id)->parent == ui.parent,
          "Redo restores the same shape and parent relationship");
    for (int i = 0; i < 4; ++i)
        ui.Frame();
    Check(ui.emitted == 1, "dismissed nested menu cannot repeat a creation request on later frames");
}

void SearchWorldTool(const char *alias, const char *label, bool EditorPanelState::*opened) {
    Project project;
    std::string error;
    const auto root = std::filesystem::path(__FILE__).parent_path().parent_path();
    if (!Check(project.Load((root / "projects/browser_player_lab/Browser_Player_Lab.judasproj").string(), error),
               "open project before using project-backed tools"))
        return;
    HierarchyFrames ui;
    ui.panels.project = &project;
    const auto *list = ui.List();
    if (!Check(list, "world tool search uses hierarchy list"))
        return;
    ui.Move({list->WorkRect.Min.x + 30, list->InnerClipRect.Max.y - 35});
    ui.Click(ImGuiMouseButton_Right);
    if (!Check(ui.Popup(), "world tool search popup opens"))
        return;
    ui.Frame();
    ImGui::GetIO().AddInputCharactersUTF8(alias);
    ui.Frame();
    ui.Frame();
    if (!Check(ImGui::GetIO().WantTextInput && ui.HoverItem(ui.Popup(), label), alias))
        return;
    ui.Click(ImGuiMouseButton_Left);
    Check(ui.panels.*opened && ui.emitted == 0, "filtered tool opens without creating an object");
}

void NativeRootAndNegativeControls() {
    HierarchyFrames ui;
    const auto *list = ui.List();
    if (!Check(list, "root-creation fixture uses the actual list"))
        return;
    ui.Move({list->WorkRect.Min.x + 30, list->InnerClipRect.Max.y - 35});
    ui.Click(ImGuiMouseButton_Right);
    auto *popup = ui.Popup();
    if (!Check(popup, "empty list space opens root creation rather than an object context"))
        return;
    if (!Check(ui.HoverItem(popup, "Static sphere"), "native pointer finds root sphere creation"))
        return;
    ui.Click(ImGuiMouseButton_Left);
    Check(ui.emitted == 1 && ui.lastCreation.createKind == "sphere" && ui.lastCreation.createParent == 0 &&
              ui.lastCreation.createPosition == ui.panels.cameraFocus,
          "empty hierarchy creation remains a root at the scene focus");
    ui.CloseMenus();
    ui.panels.mode = EditorMode::Play;
    ui.Move({list->WorkRect.Min.x + 30, list->InnerClipRect.Max.y - 35});
    ui.Click(ImGuiMouseButton_Right);
    Check(!ui.Popup() && ui.emitted == 1, "Play cannot create objects through the empty hierarchy menu");
}
} // namespace

int main() {
    try {
        ActualChildShape("Static box", "box");
        ActualChildShape("Dynamic sphere", "dynamic-sphere");
        DirectTreeEditing();
        NativeRootAndNegativeControls();
        SearchWorldTool("heightmap", "Landscape (terrain)...", &EditorPanelState::terrainCreateRequested);
        SearchWorldTool("railway", "Road spline...", &EditorPanelState::showRoadSpline);
        SearchWorldTool("shoreline", "Water Brush...", &EditorPanelState::showLakeBrush);
    } catch (const std::exception &error) {
        Check(false, error.what());
    }
    std::printf("Hierarchy creation workflow: %u checks, %u failures\n", checks, failures);
    return failures ? 1 : 0;
}
