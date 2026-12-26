#include "editor/EditorFieldFrame.h"
#include <cstdio>
#include <string>

#include <glm/gtc/quaternion.hpp>

#include "editor/EditorWidgets.h"
#include "editor/TransformField.h"

namespace {
int checks = 0;
int failures = 0;

void Check(bool condition, const char* description) {
    ++checks;
    if (!condition) ++failures;
    std::printf("%s %s\n", condition ? "PASS" : "FAIL", description);
}

bool Exact(glm::quat actual, glm::quat expected) {
    return actual.w == expected.w && actual.x == expected.x &&
           actual.y == expected.y && actual.z == expected.z;
}

// Only Dear ImGui's core is needed: a built font atlas, a fixed window,
// and ordinary input events. No SDL window, renderer, or GL context.
class WidgetFrames {
public:
    WidgetFrames() {
        context = ImGui::CreateContext();
        auto& io = ImGui::GetIO();
        io.IniFilename = nullptr;
        io.LogFilename = nullptr;
        io.DisplaySize = ImVec2(800, 480);
        io.DeltaTime = 1.0f / 60.0f;
        unsigned char* pixels = nullptr;
        int width = 0, height = 0;
        io.Fonts->GetTexDataAsRGBA32(&pixels, &width, &height);
        doc.NewScene();
        id = doc.GetScene().CreateObject("Original").id;
        // The opposite quaternion sign represents the same orientation,
        // but Undo must restore the exact authored representation.
        Object().transform.rotation = -glm::normalize(glm::quat(glm::radians(glm::vec3(17, -23, 11))));
    }

    ~WidgetFrames() { ImGui::DestroyContext(context); }

    SceneObject& Object() { return *doc.GetScene().Find(id); }

    void Frame() {
        ImGui::NewFrame();
        EditorFieldFrame fields(owner, doc);
        ImGui::SetNextWindowPos(ImVec2(40, 40), ImGuiCond_Always);
        ImGui::SetNextWindowSize(ImVec2(340, 260), ImGuiCond_Always);
        ImGui::Begin("Widget lifecycle", nullptr,
                     ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoMove |
                     ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoSavedSettings);
        const auto availableWidth = ImGui::GetContentRegionAvail().x;
        ImGui::PushID("Rotation (deg)");
        ImGui::PushID(0);
        expectedRotationId = ImGui::GetID("");
        ImGui::PopID();
        ImGui::PopID();
        rotationChanged = DragRotation(doc, "Rotation (deg)", Object().transform.rotation);
        rotationId = ImGui::GetItemID();
        rotationFillsRow = ImGui::GetItemRectMax().x - ImGui::GetItemRectMin().x >= availableWidth - 2;
        rotationPoint = ImVec2(ImGui::GetItemRectMin().x + 40,
                              (ImGui::GetItemRectMin().y + ImGui::GetItemRectMax().y) * 0.5f);
        expectedTextId = ImGui::GetID("Runtime document name");
        textChanged = TextField(doc, "Runtime document name", Object().name);
        textId = ImGui::GetItemID();
        textFillsRow = ImGui::GetItemRectMax().x - ImGui::GetItemRectMin().x >= availableWidth - 2;
        textPoint = ImVec2(ImGui::GetItemRectMin().x + 40,
                          (ImGui::GetItemRectMin().y + ImGui::GetItemRectMax().y) * 0.5f);
        ImGui::PushID("Axis");
        auto x = Object().transform.position.x;
        const bool changed = TransformField(x, .05f, "%.4g");
        if (changed || ImGui::IsItemActivated())
            doc.BeginEdit();
        if (changed)
            Object().transform.position.x = x;
        TrackEdit(doc);
        axisPoint = ImGui::GetItemRectMin();
        axisPoint.x += ImGui::GetItemRectSize().x / 2;
        axisPoint.y += ImGui::GetItemRectSize().y / 2;
        const auto axis = ImGui::GetID("");
        auto *input = ImGui::GetInputTextState(axis);
        typing = input && ImGui::TempInputIsActive(axis);
        selected = typing && input->HasSelection();
        ImGui::PopID();
        DragScalar(doc, "Component offset", Object().transform.position.y, .01f);
        scalarPoint = ImGui::GetItemRectMin();
        scalarPoint.x += ImGui::GetItemRectSize().x / 2;
        scalarPoint.y += ImGui::GetItemRectSize().y / 2;
        ImGui::Button("Finish edit");
        finishPoint = ImVec2((ImGui::GetItemRectMin().x + ImGui::GetItemRectMax().x) * 0.5f,
                            (ImGui::GetItemRectMin().y + ImGui::GetItemRectMax().y) * 0.5f);
        ImGui::End();
        ImGui::Render();
    }

    void Move(ImVec2 position) {
        ImGui::GetIO().AddMousePosEvent(position.x, position.y);
        Frame();
    }

    void Mouse(bool down) {
        ImGui::GetIO().AddMouseButtonEvent(ImGuiMouseButton_Left, down);
        Frame();
    }

    void Key(ImGuiKey key, bool down) {
        ImGui::GetIO().AddKeyEvent(key, down);
        Frame();
    }

    void Type(const char* text) {
        ImGui::GetIO().AddInputCharactersUTF8(text);
        Frame();
    }

    EditorFieldOwner owner;
    EditorDocument doc;
    ImVec2 axisPoint, scalarPoint;
    bool typing = false, selected = false;
    ImVec2 rotationPoint, textPoint, finishPoint;
    bool rotationChanged = false;
    bool textChanged = false;
    bool rotationFillsRow = false;
    bool textFillsRow = false;
    ImGuiID rotationId = 0, expectedRotationId = 0;
    ImGuiID textId = 0, expectedTextId = 0;

private:
    ImGuiContext* context = nullptr;
    SceneObjectId id = kInvalidSceneObjectId;
};

void AxisCaret() {
    WidgetFrames ui;
    ui.Object().transform.position.x = 1234;
    ui.Frame();
    ui.Move(ui.axisPoint);
    ui.Mouse(true);
    ui.Mouse(false);
    ui.Type("5");
    Check(ui.Object().transform.position.x == 12534, "middle click position inserts between digits");
}

void AxisInput() {
    WidgetFrames ui;
    ui.Object().transform.position.x = 1234;
    ui.Frame();
    ui.Move(ui.axisPoint);
    ui.Mouse(true);
    ui.Mouse(false);
    ui.Frame();
    Check(ui.typing && !ui.selected, "single click places a caret");
    ui.Mouse(true);
    ui.Mouse(false);
    Check(ui.typing && ui.selected, "double click selects the whole number");
    ui.Type("56");
    ui.Key(ImGuiKey_Enter, true);
    ui.Key(ImGuiKey_Enter, false);
    Check(ui.Object().transform.position.x == 56 && ui.doc.CanUndo(), "typing replaces the number");
    ui.doc.Undo();
    Check(ui.Object().transform.position.x == 1234 && !ui.doc.CanUndo(), "one Undo restores typed axis");
    for (int i = 0; i < 25; ++i) ui.Frame();
    ui.Mouse(true);
    ui.Move({ui.axisPoint.x + 40, ui.axisPoint.y});
    ui.Mouse(false);
    Check(!ui.typing && ui.Object().transform.position.x > 1234, "drag changes axis without typing");
    ui.doc.Undo();
    Check(ui.Object().transform.position.x == 1234 && !ui.doc.CanUndo(), "one Undo restores dragged axis");
}

void TypedComponent(bool cancel) {
    WidgetFrames ui;
    ui.Object().transform.position.y = -0.37f;
    ui.Frame();
    ui.Move(ui.scalarPoint);
    ui.Mouse(true);
    ui.Mouse(false);
    ui.Frame();
    ui.Key(ImGuiMod_Ctrl, true);
    ui.Key(ImGuiKey_A, true);
    ui.Key(ImGuiKey_A, false);
    ui.Key(ImGuiMod_Ctrl, false);
    ui.Type("1");
    ui.Type("2");
    Check(ui.Object().transform.position.y == 12 && ui.doc.EditInProgress() && !ui.doc.CanUndo(),
          "single click then typing in a component retains the pre-edit snapshot");
    const auto finish = cancel ? ImGuiKey_Escape : ImGuiKey_Enter;
    ui.Key(finish, true);
    ui.Key(finish, false);
    if (cancel) {
        Check(ui.Object().transform.position.y == -0.37f && !ui.doc.EditInProgress() && !ui.doc.CanUndo(),
              "Escape cancels typed component value without adding history");
        return;
    }
    Check(ui.Object().transform.position.y == 12 && !ui.doc.EditInProgress() && ui.doc.CanUndo(),
          "Enter commits a typed component value");
    ui.doc.Undo();
    Check(ui.Object().transform.position.y == -0.37f && !ui.doc.CanUndo() && ui.doc.CanRedo(),
          "one Undo recovers original component value");
    ui.doc.Redo();
    Check(ui.Object().transform.position.y == 12, "Redo recovers all typed digits");
}

void CancelGesture(bool lostFocus) {
    WidgetFrames ui;
    ui.Frame();
    const auto original = ui.Object().transform.rotation;
    ui.Move(ui.rotationPoint);
    ui.Mouse(true);
    ui.Move({ui.rotationPoint.x + 45, ui.rotationPoint.y});
    Check(!Exact(ui.Object().transform.rotation, original), "cancel test actually rotated");
    if (lostFocus) {
        ImGui::GetIO().AddFocusEvent(false);
        ui.Frame();
    } else
        ui.Key(ImGuiKey_Escape, true);
    ui.Mouse(false);
    Check(Exact(ui.Object().transform.rotation, original) && !ui.doc.CanUndo() &&
          !ui.doc.EditInProgress(), "cancel restores signed quaternion without history");
}

void RotationUndo() {
    WidgetFrames ui;
    ui.Frame();
    ui.Frame();
    const auto original = ui.Object().transform.rotation;
    const auto generation = ui.doc.Generation();
    const auto start = ui.rotationPoint;
    ui.Move(start);
    ui.Mouse(true);
    Check(ui.rotationId == ui.expectedRotationId,
          "stacked rotation control preserves the original first-component widget ID");
    Check(ui.rotationFillsRow,
          "rotation components use the available width of a 340-pixel inspector");
    Check(ui.doc.EditInProgress() && !ui.doc.CanUndo(),
          "rotation press starts one pending edit without committing history");
    ui.Move(ImVec2(start.x + 35, start.y));
    Check(ui.rotationChanged && !Exact(ui.Object().transform.rotation, original),
          "real pointer drag changes the authored quaternion");
    Check(ui.doc.EditInProgress() && ui.doc.Generation() == generation &&
              Exact(ui.doc.EditBaseline().Find(ui.Object().id)->transform.rotation, original),
          "first changed drag frame keeps the complete original quaternion as baseline");
    ui.Move(ImVec2(start.x + 70, start.y));
    const auto changed = ui.Object().transform.rotation;
    ui.Mouse(false);
    ui.Frame();
    Check(!ui.doc.EditInProgress() && ui.doc.CanUndo() &&
              ui.doc.Generation() == generation + 1 && ui.doc.ValidationError().empty(),
          "rotation release commits exactly one valid scene edit");
    ui.doc.Undo();
    Check(Exact(ui.Object().transform.rotation, original) && !ui.doc.CanUndo(),
          "one Undo restores the exact quaternion from before the first drag change");
    ui.doc.Redo();
    Check(Exact(ui.Object().transform.rotation, changed),
          "rotation Redo restores the final drag result");
}

void LongTextCancel() {
    WidgetFrames ui;
    const std::string name = std::string(600, 'A') + " door";
    ui.Object().name = name;
    ui.Frame();
    ui.Move(ui.textPoint);
    ui.Mouse(true);
    ui.Mouse(false);
    ui.Key(ImGuiKey_End, true);
    ui.Key(ImGuiKey_End, false);
    ui.Type("s");
    Check(ui.Object().name == name + "s", "long label retains the entire suffix");
    ui.Key(ImGuiKey_Escape, true);
    ui.Frame();
    Check(ui.Object().name == name && !ui.doc.CanUndo() && !ui.doc.EditInProgress(),
          "Escape cancels text without history");
}

void TextUndo() {
    WidgetFrames ui;
    ui.Frame();
    ui.Frame();
    const auto original = ui.Object().name;
    const auto generation = ui.doc.Generation();
    ui.Move(ui.textPoint);
    ui.Mouse(true);
    ui.Mouse(false);
    Check(ui.textId == ui.expectedTextId,
          "stacked TextField preserves the original labelled input ID");
    Check(ui.textFillsRow,
          "TextField uses the available width of a 340-pixel inspector");
    ui.Key(ImGuiKey_End, true);
    ui.Key(ImGuiKey_End, false);
    ui.Type(" Room");
    Check(ui.textChanged && ui.Object().name == "Original Room",
          "real text input changes multiple characters in the shared TextField");
    ui.Type(" 42");
    Check(ui.textChanged && ui.Object().name == "Original Room 42" &&
              ui.doc.EditInProgress() && !ui.doc.CanUndo() &&
              ui.doc.Generation() == generation,
          "successive text input frames remain one pending edit");
    ui.Move(ui.finishPoint);
    ui.Mouse(true);
    ui.Mouse(false);
    ui.Frame();
    Check(!ui.doc.EditInProgress() && ui.doc.CanUndo() &&
              ui.doc.Generation() == generation + 1 && ui.doc.ValidationError().empty(),
          "leaving TextField commits all characters as one valid scene edit");
    ui.doc.Undo();
    Check(ui.Object().name == original && !ui.doc.CanUndo(),
          "one Undo restores the name before the entire typing gesture");
    ui.doc.Redo();
    Check(ui.Object().name == "Original Room 42",
          "text Redo restores the complete multi-character edit");
}
}

int main() {
    AxisCaret();
    AxisInput();
    TypedComponent(false);
    TypedComponent(true);
    CancelGesture(false);
    CancelGesture(true);
    RotationUndo();
    LongTextCancel();
    TextUndo();
    std::printf("Editor widget lifecycle: %d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}
