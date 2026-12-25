#include "SceneSerialization.h"
#include "AssetDatabase.h"
#include "Project.h"
#include "ResourceManager.h"
#include "editor/ComponentEditors.h"
#include "editor/AssetBrowserModel.h"
#include "editor/InspectorTasks.h"
#include "editor/EditorDocument.h"
#include "editor/EditorPanels.h"
#include "editor/EditorScriptWorkflow.h"
#include "imgui.h"
#include "imgui_internal.h"
#include <cmath>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <string>
#include <glm/gtc/quaternion.hpp>

namespace {
unsigned checks = 0, failures = 0;
bool Check(bool condition, const char *message) {
    ++checks;
    failures += !condition;
    std::printf("%s %s\n", condition ? "PASS" : "FAIL", message);
    std::fflush(stdout);
    return condition;
}

bool Exact(glm::quat actual, glm::quat expected) {
    return actual.w == expected.w && actual.x == expected.x && actual.y == expected.y &&
           actual.z == expected.z;
}

// The actual inspector, with its cards, compact fields, component child and
// pinned component menu. Only the native UI backends are absent: input reaches
// the real widgets through ImGui's ordinary keyboard events and nav activation.
class InspectorFrames {
  public:
    InspectorFrames() {
        context = ImGui::CreateContext();
        auto &io = ImGui::GetIO();
        io.IniFilename = nullptr;
        io.LogFilename = nullptr;
        io.DisplaySize = {1000, 900};
        io.DeltaTime = 1.f / 60;
        io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
        unsigned char *pixels = nullptr;
        int width = 0, height = 0;
        io.Fonts->GetTexDataAsRGBA32(&pixels, &width, &height);

        state.showInspector = true;
        doc.NewScene();
        id = doc.GetScene().CreateObject("Inspector workflow fixture").id;
        Object().transform.position = {1.25f, -2.5f, 3.75f};
        // This sign is physically equivalent, but is authored information that
        // an unchanged frame or Undo must preserve exactly.
        Object().transform.rotation = -glm::normalize(glm::quat(glm::radians(glm::vec3(17, -23, 11))));
        doc.Select(id);
        Frame();
        Frame();
    }
    ~InspectorFrames() {
        ImGui::DestroyContext(context);
    }
    InspectorFrames(const InspectorFrames &) = delete;
    InspectorFrames &operator=(const InspectorFrames &) = delete;

    SceneObject &Object() {
        return *doc.GetScene().Find(id);
    }
    ImGuiWindow *Window() const {
        return ImGui::FindWindowByName("Inspector");
    }

    void Frame() {
        ImGui::NewFrame();
        ImGui::SetNextWindowPos({40, 40}, ImGuiCond_Always);
        ImGui::SetNextWindowSize({width, 800}, ImGuiCond_Always);
        DrawInspectorPanel(doc, state, &requests);
        ImGui::Render();
    }
    ImGuiID Axis(const char *label, int axis) const {
        // CompactAxes preserves the original label / empty vector / axis /
        // empty scalar IDs. Hashing an empty string preserves its seed.
        return ImHashData(&axis, sizeof(axis), Window()->GetID(label));
    }
    void Activate(ImGuiID widget, bool text = true) {
        ImGui::ActivateItemByID(widget);
        if (text)
            ImGui::GetCurrentContext()->NavNextActivateFlags = ImGuiActivateFlags_PreferInput;
        Frame();
    }
    void Key(ImGuiKey key, bool pressed) {
        ImGui::GetIO().AddKeyEvent(key, pressed);
        Frame();
    }
    void ReplaceText(const char *text) {
        auto &io = ImGui::GetIO();
        io.AddKeyEvent(ImGuiMod_Ctrl, true);
        io.AddKeyEvent(ImGuiKey_A, true);
        Frame();
        io.AddKeyEvent(ImGuiKey_A, false);
        io.AddKeyEvent(ImGuiMod_Ctrl, false);
        Frame();
        io.AddInputCharactersUTF8(text);
        Frame();
    }
    void Confirm() {
        Key(ImGuiKey_Enter, true);
        Key(ImGuiKey_Enter, false);
        Frame();
    }
    ImGuiWindow *Properties() const {
        for (auto *window : ImGui::GetCurrentContext()->Windows)
            if (window->ParentWindow == Window() &&
                std::strstr(window->Name, "Inspector component properties"))
                return window;
        return nullptr;
    }
    bool FocusNative(ImGuiID id, ImRect &rectangle, ImGuiWindow *owner = nullptr) {
        if (!owner)
            owner = Window();
        ImGuiID previousId = 0;
        ImGuiWindow *previousWindow = nullptr;
        for (int i = 0; i < 64; ++i) {
            const auto *g = ImGui::GetCurrentContext();
            if (g->NavId == id && g->NavWindow == owner && g->NavCursorVisible) {
                rectangle =
                    ImGui::WindowRectRelToAbs(g->NavWindow, g->NavWindow->NavRectRel[ImGuiNavLayer_Main]);
                return true;
            }
            const bool forwardTabStalled = g->NavId == previousId && g->NavWindow == previousWindow;
            previousId = g->NavId;
            previousWindow = g->NavWindow;
            const auto *child = Properties();
            if (child && owner == child && g->NavWindow == Window() && g->NavId == child->ChildId) {
                // Normal ImGui navigation enters a child scope with Enter;
                // Tab alone stays within the current focus scope.
                Key(ImGuiKey_Enter, true);
                Key(ImGuiKey_Enter, false);
            } else if (child && owner == Window() && g->NavWindow == child) {
                Key(ImGuiKey_Escape, true);
                Key(ImGuiKey_Escape, false);
            } else if (forwardTabStalled && g->NavWindow == owner) {
                // A direct fixture mode change can restore a child's previous,
                // now-disabled authored control. Normal Shift+Tab recovers from
                // that native remembered focus without resetting navigation.
                Key(ImGuiMod_Shift, true);
                Key(ImGuiKey_Tab, true);
                Key(ImGuiKey_Tab, false);
                Key(ImGuiMod_Shift, false);
            } else {
                Key(ImGuiKey_Tab, true);
                Key(ImGuiKey_Tab, false);
            }
        }
        return false;
    }
    void Click(ImVec2 at, int button = ImGuiMouseButton_Left) {
        ImGui::GetIO().AddMousePosEvent(at.x - 1, at.y);
        Frame();
        ImGui::GetIO().AddMousePosEvent(at.x, at.y);
        Frame();
        ImGui::GetIO().AddMouseButtonEvent(button, true);
        Frame();
        ImGui::GetIO().AddMouseButtonEvent(button, false);
        Frame();
    }
    std::string Bytes() const {
        std::string result;
        if (!SaveSceneToString(doc.GetScene(), result))
            throw std::runtime_error("Inspector fixture scene did not serialize");
        return result;
    }

    EditorDocument doc;
    EditorPanelState state;
    EditorRequests requests;
    float width = 380;

  private:
    ImGuiContext *context = nullptr;
    SceneObjectId id = kInvalidSceneObjectId;
};

void IdleFrames() {
    InspectorFrames ui;
    const auto before = ui.Bytes();
    const auto rotation = ui.Object().transform.rotation;
    const auto generation = ui.doc.Generation();
    for (int i = 0; i < 8; ++i)
        ui.Frame();
    Check(ui.Bytes() == before && Exact(ui.Object().transform.rotation, rotation),
          "actual inspector idle frames preserve exact scene bytes and negative quaternion sign");
    Check(ui.doc.Generation() == generation && !ui.doc.EditInProgress() && !ui.doc.CanUndo(),
          "drawing compact transform fields creates no pending edit or undo history");
}

void PositionAxis(int axis, const char *text, float expected) {
    InspectorFrames ui;
    const auto before = ui.Bytes();
    const auto position = ui.Object().transform.position;
    const auto rotation = ui.Object().transform.rotation;
    const auto generation = ui.doc.Generation();
    const auto widget = ui.Axis("Position", axis);
    ui.Activate(widget);
    if (!Check(ImGui::TempInputIsActive(widget), "actual compact position scalar enters keyboard input mode"))
        return;
    Check(ui.doc.EditInProgress() && !ui.doc.CanUndo(),
          "position keyboard activation opens one document transaction");
    ui.ReplaceText(text);
    bool correct = std::abs(ui.Object().transform.position[axis] - expected) < 1.e-6f;
    for (int other = 0; other < 3; ++other)
        if (other != axis)
            correct = correct && ui.Object().transform.position[other] == position[other];
    Check(correct && Exact(ui.Object().transform.rotation, rotation),
          "typed position updates only the intended XYZ scalar in the actual scene");
    ui.Confirm();
    Check(!ui.doc.EditInProgress() && ui.doc.CanUndo() && ui.doc.Generation() == generation + 1 &&
              ui.doc.ValidationError().empty(),
          "confirming position commits exactly one valid document edit");
    ui.doc.Undo();
    Check(ui.Bytes() == before && !ui.doc.CanUndo(),
          "one Undo restores exact scene bytes before the compact position edit");
}

void RotationUndo() {
    InspectorFrames ui;
    const auto before = ui.Bytes();
    const auto rotation = ui.Object().transform.rotation;
    const auto generation = ui.doc.Generation();
    const auto widget = ui.Axis("Rotation (deg)", 1);
    ui.Activate(widget);
    if (!Check(ImGui::TempInputIsActive(widget), "actual compact rotation scalar enters keyboard input mode"))
        return;
    Check(ui.doc.EditInProgress() &&
              Exact(ui.doc.EditBaseline().Find(ui.Object().id)->transform.rotation, rotation),
          "rotation transaction snapshots the exact negative-sign authored quaternion");
    ui.ReplaceText("-42");
    const auto expected = glm::normalize(glm::quat(glm::radians(glm::vec3(17, -42, 11))));
    Check(!Exact(ui.Object().transform.rotation, rotation) &&
              std::abs(glm::dot(ui.Object().transform.rotation, expected)) > .99999f,
          "keyboard editing rotation changes actual orientation to the requested angle");
    ui.Confirm();
    Check(!ui.doc.EditInProgress() && ui.doc.CanUndo() && ui.doc.Generation() == generation + 1 &&
              ui.doc.ValidationError().empty(),
          "confirming rotation commits exactly one valid document edit");
    ui.doc.Undo();
    Check(Exact(ui.Object().transform.rotation, rotation) && ui.Bytes() == before && !ui.doc.CanUndo(),
          "one Undo restores the complete original quaternion including its negative sign");
}

void NameUndo() {
    InspectorFrames ui;
    const auto before = ui.Bytes();
    const auto generation = ui.doc.Generation();
    const auto widget = ui.Window()->GetID("Name");
    ui.Activate(widget);
    if (!Check(ImGui::GetActiveID() == widget,
               "compact primary Name field preserves its original labelled input ID"))
        return;
    Check(ui.doc.EditInProgress() && !ui.doc.CanUndo(),
          "activating the actual Name field starts one document transaction");
    ui.ReplaceText("Renamed through the actual inspector");
    Check(ui.Object().name == "Renamed through the actual inspector",
          "ordinary text input updates the selected object's real name");
    ui.Confirm();
    Check(!ui.doc.EditInProgress() && ui.doc.CanUndo() && ui.doc.Generation() == generation + 1 &&
              ui.doc.ValidationError().empty(),
          "confirming Name commits exactly one valid document edit");
    ui.doc.Undo();
    Check(ui.Bytes() == before && !ui.doc.CanUndo(),
          "one Undo restores exact authored bytes before the primary Name edit");
}

// Unlike ActivateItemByID, native Tab cannot target a disabled control. The
// direct internal activation API deliberately bypasses nav eligibility, so it
// is useful for targeting editable fields but is not a realistic read-only test.
bool NativeKeyboardAttempts(InspectorFrames &ui, const std::string &before) {
    ImGui::SetWindowFocus("Inspector");
    ui.Frame();
    for (int attempt = 0; attempt < 12; ++attempt) {
        ui.Key(ImGuiKey_Tab, true);
        ui.Key(ImGuiKey_Tab, false);
        ui.ReplaceText("999");
        ui.Confirm();
        if (ui.Bytes() != before)
            return true;
    }
    return false;
}

void ReadOnlyPlay() {
    {
        InspectorFrames editable;
        const auto before = editable.Bytes();
        Check(NativeKeyboardAttempts(editable, before),
              "same native Tab/select-all/type/confirm sequence edits enabled inspector controls");
    }
    InspectorFrames ui;
    const auto before = ui.Bytes();
    const auto generation = ui.doc.Generation();
    ui.state.mode = EditorMode::Play;
    ui.Frame();
    const auto widget = ui.Axis("Position", 0);
    const bool changed = NativeKeyboardAttempts(ui, before);
    Check(!ImGui::TempInputIsActive(widget), "Play's disabled authored position rejects activation");
    Check(!changed && ui.Bytes() == before && ui.doc.Generation() == generation && !ui.doc.EditInProgress() &&
              !ui.doc.CanUndo(),
          "keyboard input cannot modify authored scene or history through the Play inspector");
}

void AddComponent() {
    InspectorFrames ui;
    const auto before = ui.Bytes();
    ui.Activate(ui.Window()->GetID("##add"), false);
    ui.Frame(); // Let the actual combo popup complete its auto-size frame.
    auto &popups = ImGui::GetCurrentContext()->OpenPopupStack;
    if (!Check(!popups.empty() && popups.back().Window && popups.back().Window->Active,
               "pinned Add component control opens its actual component menu"))
        return;
    const auto item = popups.back().Window->GetID("Audio listener###Audio listener");
    ui.Activate(item, false);
    Check(ui.Object().audioListener.has_value() && ui.doc.CanUndo() && ui.doc.ValidationError().empty(),
          "choosing Audio listener in the actual component menu adds it to the scene");
    ui.doc.Undo();
    Check(ui.Bytes() == before && !ui.doc.CanUndo(),
          "one Undo removes the added component and restores exact authored scene");
}

void ScriptPropertyLayoutAndUndo() {
    namespace fs = std::filesystem;
    const auto root = fs::temp_directory_path() /
                      ("judas-inspector-properties-" +
                       std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    struct Cleanup {
        fs::path path;
        ~Cleanup() {
            std::error_code ignored;
            fs::remove_all(path, ignored);
        }
    } cleanup{root};
    Project project;
    AssetDatabase assets;
    std::string error;
    if (!Check(Project::CreateNew(root.string(), "Inspector properties", project, error),
               "script property fixture creates a real project"))
        return;
    assets.Scan(project.RootDir(), project.AssetsDir());
    InspectorFrames ui;
    AssetRecord record;
    const char *source =
        "export const properties={maximumWalkingAccelerationMetresPerSecondSquared:{type:'number',default:3}};\n"
        "export default class InspectorProperties {}\n";
    if (!Check(CreateAndAttachEditorScript(ui.doc, ui.Object().id, project, assets, "InspectorProperties.js",
                                           record, error, source),
               "script property fixture uses real create/register/attach authoring"))
        return;
    ui.width = 293;
    ui.state.project = &project;
    ui.state.assets = &assets;
    ImGui::GetStyle().Colors[ImGuiCol_TextDisabled] = {.91f, .19f, .73f, 1};
    ui.Frame();
    ui.Frame();
    ImGuiWindow *properties = nullptr;
    for (auto *window : ImGui::GetCurrentContext()->Windows)
        if (window->ParentWindow == ui.Window() &&
            std::strstr(window->Name, "Inspector component properties"))
            properties = window;
    if (!Check(properties != nullptr, "actual inspector owns the script-property child panel"))
        return;
    const char *name = "maximumWalkingAccelerationMetresPerSecondSquared";
    const int slot = 0;
    const auto slotId = ImHashData(&slot, sizeof(slot), properties->ID);
    const auto widget = ImHashStr(name, 0, slotId);
    const auto before = ui.Bytes();
    const auto generation = ui.doc.Generation();
    const auto settings = ImHashStr("Script settings", 0, slotId);
    Check(!properties->StateStorage.GetBool(settings),
          "script settings are initially folded instead of overwhelming ordinary object editing");
    ui.Activate(settings, false);
    ui.Frame();
    Check(properties->StateStorage.GetBool(settings) && ui.Bytes() == before,
          "opening actual script settings reveals controls without editing authored content");
    ui.Activate(widget);
    if (!Check(ImGui::GetActiveID() == widget,
               "stacked script property preserves its original named native widget ID"))
        return;
    const auto field = ImGui::WindowRectRelToAbs(properties, properties->NavRectRel[ImGuiNavLayer_Main]);
    // A long caption needs the entire row underneath, including space
    // recovered by removing the old card margins. Test both edges.
    const float inset = 3.f * ImGui::GetIO().FontGlobalScale;
    const float cardContentRight = properties->WorkRect.Max.x - inset;
    const float available = properties->WorkRect.GetWidth() - 2 * inset;
    Check(field.GetWidth() >= available - 2 && field.Min.x >= properties->ClipRect.Min.x - 1 &&
              field.Max.x <= cardContentRight + 1 &&
              field.Max.x <= properties->ClipRect.Max.x + 1,
          "script value uses the readable available width inside a 293-pixel Inspector");
    const auto textColor = ImGui::GetColorU32(ImGuiCol_Text);
    const char *visibleLabel = "Maximum Walking Acceleration Metres Per Second Squared";
    const float labelHeight = ImGui::CalcTextSize(visibleLabel, nullptr, false, available).y;
    unsigned labelVertices = 0;
    bool labelInside = true;
    for (const auto &vertex : properties->DrawList->VtxBuffer)
        if (vertex.col == textColor &&
            vertex.pos.y >= field.Min.y - labelHeight - ImGui::GetStyle().ItemSpacing.y - 2 &&
            vertex.pos.y < field.Min.y) {
            ++labelVertices;
            labelInside = labelInside && vertex.pos.x >= properties->ClipRect.Min.x &&
                          vertex.pos.x <= properties->ClipRect.Max.x;
        }
    Check(labelHeight > ImGui::GetFontSize() && labelVertices >= std::strlen(name) * 4 && labelInside,
          "long script-property label wraps above its value with every glyph inside the panel");
    ui.ReplaceText("7.5");
    ui.Confirm();
    Check(ui.Object().scripts[0].properties.find("7.5") != std::string::npos &&
              ui.doc.Generation() == generation + 1 && ui.doc.ValidationError().empty(),
          "actual script-property text entry updates serialized properties in one existing edit");
    ui.doc.Undo();
    Check(ui.Bytes() == before, "one Undo restores exact scene bytes before the script-property edit");
}
void FindByIntent() {
    InspectorFrames ui;
    ui.Object().light.emplace();
    ui.Frame();
    const auto before = ui.Bytes();
    auto &stack = ImGui::GetCurrentContext()->OpenPopupStack;
    auto search = [&](const char *words) {
        ui.Activate(ui.Window()->GetID("##jumpCard"), false);
        ui.Frame();
        ui.Frame();
        ui.ReplaceText(words);
        ui.Confirm();
        ui.Frame();
    };
    search("make it collide");
    if (!Check(!stack.empty() && stack.back().Window && !ui.Object().body && ui.Bytes() == before && !ui.doc.CanUndo(),
               "typing and pressing Enter cannot attach a missing collider"))
        return;
    ui.Activate(stack.back().Window->GetID("Add Physics body###Body"), false);
    ui.Frame();
    Check(ui.Object().body && ui.Object().light && ui.doc.CanUndo(), "explicitly choose a matching Add action");
    const auto attached = ui.Bytes();
    search("collision shape");
    Check(ui.state.inspectorTask == "Body" && stack.empty() && ui.Bytes() == attached,
          "a collision query now opens the existing body without adding another");
    ui.doc.Undo();
    ui.Frame();
    Check(ui.state.inspectorTask.empty() && ui.Bytes() == before && !ui.doc.CanUndo(),
          "undo of a suggested attachment restores the exact object and closes stale settings");
    search("change brightness");
    Check(ui.state.inspectorTask == "Light" && ui.Bytes() == before, "ordinary lighting terms reach the light");
}

void FocusedSpecialists() {
    for (bool audio : {true, false}) {
        InspectorFrames ui;
        if (audio) ui.Object().audioEmitter.emplace();
        else {
            auto &render = ui.Object().render.emplace();
            render.shape = SceneShape::Mesh;
            render.meshAsset = "test-rig";
            ui.Object().animation.emplace();
        }
        ui.Frame();
        const auto before = ui.Bytes();
        ui.Activate(ui.Window()->GetID("##jumpCard"), false);
        ui.Frame();
        auto &stack = ImGui::GetCurrentContext()->OpenPopupStack;
        if (!Check(!stack.empty() && stack.back().Window, "open task selector")) return;
        const char *kind = audio ? "Audio emitter" : "Animation";
        const auto id = stack.back().Window->GetID(kind);
        ui.Activate(ImHashStr(audio ? "Sound and playback" : "Clip and playback", 0, id), false);
        ui.Frame();
        Check(ui.state.inspectorTask == kind && ui.Bytes() == before && !ui.doc.CanUndo(),
              "specialist focus only changes navigation");
        ui.Activate(ui.Properties()->GetID(audio ? "Enabled" : "Animation enabled"), false);
        ui.Frame();
        const auto after = ui.Bytes();
        Check(after != before && ui.doc.CanUndo(), "playback toggle creates one scene transaction");
        ui.doc.Undo();
        Check(ui.Bytes() == before && !ui.doc.CanUndo(), "specialist undo restores exact scene");
        ui.doc.Redo();
        Check(ui.Bytes() == after, "specialist redo");
        ui.Activate(ui.Window()->GetID("All properties"), false);
        Check(ui.state.inspectorTask.empty(), "return to all component cards");
        ui.Frame();
        ui.Activate(ui.Window()->GetID("##jumpCard"), false);
        ui.Frame();
        ui.Frame();
        ui.ReplaceText("not-a-component");
        ui.Confirm();
        Check(ui.state.inspectorTask.empty() && !stack.empty() && ui.Bytes() == after,
              "no matching property leaves the picker and selection intact");
        if (stack.empty() || !stack.back().Window) return;
        ui.Activate(stack.back().Window->GetID("##filterCards"));
        ui.ReplaceText(audio ? "sound" : "clip");
        ui.Confirm();
        ui.Frame();
        Check(ui.state.inspectorTask == kind && ui.Bytes() == after, "Enter opens matching component by purpose");
        ui.Key(ImGuiKey_Escape, true);
        ui.Key(ImGuiKey_Escape, false);
        Check(ui.state.inspectorTask.empty() && ui.Bytes() == after, "Escape leaves focused properties untouched");
    }
}

void MaterialGesture() {
    InspectorFrames ui;
    ui.Object().render.emplace();
    ui.state.revealComponent = "Render";
    ui.Frame();
    auto *properties = ui.Properties();
    ui.Activate(properties->GetID("Whole renderable material"), false);
    ui.Frame();
    const auto before = ui.Bytes();
    const auto slider = properties->GetID("Roughness");
    ui.Activate(slider);
    if (!Check(ImGui::GetActiveID() == slider, "focus instance roughness")) return;
    ui.ReplaceText("0.2");
    ImGui::GetIO().AddInputCharactersUTF8("5");
    ui.Frame();
    ui.Confirm();
    const auto &roughness = ui.Object().render->instanceOverrides.roughness;
    Check(roughness && std::abs(*roughness-.25f)<.0001f && ui.doc.CanUndo() && !ui.doc.EditInProgress(),
          "multi-frame instance roughness is committed");
    ui.doc.Undo();
    Check(ui.Bytes()==before && !ui.doc.CanUndo(), "one undo removes the override without changing the source");
}

void SelectionTasks() {
    InspectorFrames ui;
    auto &doc = ui.doc;
    const auto root = doc.Selected();
    for (int i = 1; i < 20; ++i) {
        auto &o = doc.GetScene().CreateObject("Mixed " + std::to_string(i));
        o.transform.position = {float(i), float(i * 3), float(i * 5)};
        if (i == 1) o.parent = root;
        if (i % 2) o.light.emplace();
        doc.Select(o.id, true);
    }
    ui.Frame();
    const auto before = ui.Bytes();
    const auto original = doc.GetScene();
    const auto axis = ui.Window()->GetID("###axis01");
    ui.Activate(axis, false);
    ui.Frame();
    auto popup = []() -> ImGuiWindow * {
        auto &stack = ImGui::GetCurrentContext()->OpenPopupStack;
        return stack.empty() ? nullptr : stack.back().Window;
    };
    if (!Check(popup() && ui.state.axisDraft.targets.size() == 20, "mixed Y opens a twenty-object draft"))
        return;
    ui.ReplaceText("7.25");
    ui.Activate(popup()->GetID("Apply axis"), false);
    ui.Frame();
    bool exact = doc.CanUndo();
    for (auto id : doc.Selection()) {
        auto t = original.Find(id)->transform;
        t.position.y = 7.25f;
        const auto &a = doc.GetScene().Find(id)->transform;
        exact &= a.position == t.position && a.rotation == t.rotation && a.scale == t.scale;
    }
    Check(exact, "only local Y changes on mixed types including child and parent");
    const auto after = ui.Bytes();
    doc.Undo();
    Check(ui.Bytes() == before && !doc.CanUndo(), "one undo restores every authored byte");
    doc.Redo();
    Check(ui.Bytes() == after, "one redo restores the mixed transaction");
    ui.Activate(axis, false);
    ui.Frame();
    if (popup()) ui.Activate(popup()->GetID("Cancel"), false);
    Check(ui.Bytes() == after && !popup(), "cancel leaves selection untouched");
    // A blank entry must not silently flatten the whole selection to zero.
    ui.Activate(axis, false);
    ui.Frame();
    ui.ReplaceText(" ");
    ui.Confirm();
    Check(popup() && !ui.state.axisDraft.error.empty() && ui.Bytes()==after,
          "blank axis is rejected and the editor stays open");
    if (popup()) ui.Activate(popup()->GetID("Cancel"), false);
    const auto scaleX = ui.Window()->GetID("###axis20");
    ui.Activate(scaleX, false);
    ui.Frame();
    ui.ReplaceText("-1");
    ui.Confirm();
    Check(popup() && ui.state.axisDraft.error.find("positive") != std::string::npos && ui.Bytes()==after,
          "invalid group scale shows the reason and changes nothing");
    if (popup()) ui.Activate(popup()->GetID("Cancel"), false);
    ui.state.selectionEdit.property = "position";
    ui.state.selectionEdit.translation.y = 50;
    ui.Activate(axis, false);
    doc.Select(root, true);
    ui.Frame();
    ui.Frame();
    Check(!popup() && ui.Bytes() == after, "selection changes invalidate an open draft");
    Check(ui.state.selectionEdit.property.empty() && ui.state.selectionEdit.translation.y == 0 &&
              ui.state.selectionEdit.targets == doc.Selection(),
          "selection change clears staged hierarchy deltas and raw batch inputs");
    std::string error;
    using Field = EditorDocument::LocalField;
    Check(!doc.SetSelectionAxis(Field::Scale, 0, -2, true, error) &&
              !doc.SetSelectionAxis(Field::Position, 3, 0, false, error) && ui.Bytes() == after,
          "invalid scale and missing axis reject the whole edit");
    Check(doc.SetSelectionAxis(Field::Position, 1, -2, true, error) &&
              doc.SelectedObject()->transform.position.y == 5.25f, "delta adds to each field");
    doc.Undo();
    doc.SelectedObject()->landscape.emplace();
    doc.SelectedObject()->landscape->planet = 123;
    Check(!doc.SetSelectionAxis(Field::Position, 1, 12, false, error) &&
              error.find("fixed") != std::string::npos, "anchored patch blocks the entire edit");
    doc.SelectedObject()->landscape.reset();
    ui.state.mode = EditorMode::Play;
    ui.Activate(axis, false);
    Check(!popup() && ui.Bytes() == after, "Play cannot open the authored batch editor");
    ui.state.mode = EditorMode::Edit;
    doc.Select(root);
    ui.Object().particleEmitter.emplace();
    doc.CopyComponent("particle");
    const auto captured = ui.Bytes();
    for (const auto &item : doc.GetScene().Objects())
        if (item.id != root) doc.Select(item.id, true);
    Check(doc.PasteComponent(error) && doc.SelectedObject()->particleEmitter.has_value(),
          "particle paste includes the emitter header on previously empty objects");
    doc.Undo();
    Check(ui.Bytes() == captured, "one Undo restores all paste targets");
    unsigned keys = 0;
    for (const auto &component : ComponentEditorRegistry())
        keys += InspectorClipboardKey(component.name) != nullptr;
    Check(keys == 10 && !InspectorClipboardKey("Runtime UI"), "only ten supported clipboard cards");
}

void ModelInspectionShortcut() {
    namespace fs = std::filesystem;
    const auto root = fs::temp_directory_path() /
                      ("judas-inspector-model-" +
                       std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    struct Cleanup {
        fs::path path;
        ~Cleanup() {
            std::error_code ignored;
            fs::remove_all(path, ignored);
        }
    } cleanup{root};
    Project project;
    AssetDatabase assets;
    std::string error;
    if (!Check(Project::CreateNew(root.string(), "Model shortcut", project, error),
               "model inspection fixture creates a real project"))
        return;
    const auto mesh = fs::path(project.AssetsDir()) / "model.obj";
    std::ofstream(mesh) << "v 0 0 0\nv 1 0 0\nv 0 1 0\nf 1 2 3\n";
    assets.Scan(project.RootDir(), project.AssetsDir());
    AssetRecord record;
    if (!Check(assets.Track(mesh.string(), record, error),
               "model inspection fixture tracks a real source mesh"))
        return;
    {
        InspectorFrames ui;
        PhysicalMaterial parsed;
        const auto legacy = SerializePhysicalMaterial({});
        Check(legacy.find("JudasPhysicalMaterial 1") == 0 &&
              ParsePhysicalMaterial(legacy, parsed, error) && parsed.surface.empty(),
              "unnamed physical materials retain version 1");
        std::string wood, gravel, ignored;
        if (!Check(CreateInspectorSurface(project, assets, "wood", wood, error) &&
                   CreateInspectorSurface(project, assets, "gravel", gravel, error),
                   "create two reusable surface profiles")) return;
        Check(!CreateInspectorSurface(project, assets, "../unsafe", ignored, error) &&
              !CreateInspectorSurface(project, assets, std::string(49, 'x'), ignored, error) &&
              !CreateInspectorSurface(project, assets, "wood", ignored, error) &&
              LoadPhysicalMaterial(assets.Find(wood)->path, parsed, error) && parsed.surface == "wood" &&
              !ParsePhysicalMaterial(SerializePhysicalMaterial(parsed)+"surface gravel\n", parsed, error),
              "unsafe names, overwrite and duplicate surface rejected");
        auto &body = ui.Object().body.emplace();
        body.physicalMaterial = wood;
        body.friction = .82f;
        const auto before = ui.Bytes();
        Check(!AssignInspectorSurface(ui.doc, assets, record.id, error) && ui.Bytes() == before &&
              !ui.doc.CanUndo(), "mesh cannot be assigned as surface");
        Check(AssignInspectorSurface(ui.doc, assets, gravel, error) && body.physicalMaterialOverride &&
              body.friction == .6f, "preserve effective shared factors instead of stale inline values");
        const auto after = ui.Bytes();
        ui.doc.Undo();
        Check(ui.Bytes() == before, "surface undo restores shared binding");
        ui.doc.Redo();
        Check(ui.Bytes() == after && AssignInspectorSurface(ui.doc, assets, "", error) &&
              !ui.Object().body->physicalMaterialOverride && ui.Object().body->physicalMaterial.empty() &&
              ui.Object().body->friction == .6f, "redo then clear keeps effective factors");
        ui.doc.Undo();
        Check(ui.Bytes() == after, "undo a binding-only change");
    }
    {
        InspectorFrames binding;
        auto &render = binding.Object().render.emplace();
        render.shape = SceneShape::Mesh;
        render.meshAsset = record.id;
        const auto file = fs::path(project.AssetsDir()) / "paint.judasmat";
        AssetRecord paint, variation;
        if (!Check(SaveMaterial(file.string(), MaterialDefinition{}, error) &&
                   assets.Track(file.string(), paint, error) &&
                   EditorCopySharedMaterial(assets, paint.id, variation, error), "make unique material")) return;
        render.sourceMaterials["Body"].asset = paint.id;
        render.partMaterials["Door"].asset = paint.id;
        auto &second = binding.doc.GetScene().CreateObject("Same mesh");
        second.render = binding.Object().render;
        const auto before = binding.Bytes();
        CommitInspectorAsset(binding.doc, binding.Object().render->partMaterials["Door"].asset, variation.id);
        const auto after = binding.Bytes();
        Check(before != after && binding.Object().render->sourceMaterials.at("Body").asset == paint.id &&
              second.render->partMaterials.at("Door").asset == paint.id, "unique exact part leaves shared key and sibling alone");
        binding.doc.Undo();
        Check(binding.Bytes() == before && assets.Find(variation.id), "one Undo restores binding and retains project asset");
        binding.doc.Redo();
        Check(binding.Bytes() == after, "Redo reuses the same variation ID");
    }
    InspectorFrames ui;
    ui.state.project = &project;
    ui.state.assets = &assets;
    ui.Object().landscape.emplace();
    ui.Frame();
    ui.Activate(ui.Properties()->GetID("Road"), false);
    Check(ui.state.showRoadSpline && !ui.state.showLakeBrush && !ui.doc.IsDirty(),
          "landscape opens existing road tool without grading");
    ui.Activate(ui.Properties()->GetID("Water"), false);
    Check(!ui.state.showRoadSpline && ui.state.showLakeBrush && !ui.doc.CanUndo(),
          "landscape opens existing brush without an authored change");
    ui.Object().landscape.reset();
    ui.state.showLakeBrush = false;
    const auto path = fs::path(project.AssetsDir()) / "menu.judasui";
    UIDocument document;
    UIElement canvas;
    canvas.id = "root";
    canvas.kind = UIKind::Canvas;
    document.elements.push_back(canvas);
    if (!Check(SaveUIDocument(path.string(), document, error), "write valid UI document")) return;
    AssetRecord menu;
    if (!Check(assets.Track(path.string(), menu, error), "track bound UI document")) return;
    ui.Object().ui = SceneUIComponent{menu.id, "menu", true};
    ui.Frame();
    const auto originalUI = ui.Bytes();
    ui.Activate(ui.Properties()->GetID("Edit UI document"), false);
    Check(ui.state.browserSelection == menu.id && ui.state.showUIDocument && ui.state.selectAssetDetails &&
              ui.Bytes() == originalUI, "direct UI action resolves the binding without a scene change");
    ui.Object().ui->asset = record.id;
    Check(!InspectBoundUI(ui.Object(), ui.state) && ui.state.browserSelection == menu.id,
          "wrong asset type cannot replace the current UI selection");
    ui.Object().ui->asset = "ffffffffffffffffffffffffffffffff";
    Check(!InspectBoundUI(ui.Object(), ui.state), "missing UI document rejects");
    ui.Object().ui.reset();
    ui.state.showUIDocument = ui.state.selectAssetDetails = false;
    ui.Object().render = SceneRenderComponent{};
    ui.Object().render->shape = SceneShape::Mesh;
    ui.Object().render->meshAsset = record.id;
    ui.state.showAssetBrowser = false;
    const auto before = ui.Bytes();
    const auto generation = ui.doc.Generation();
    ui.Frame();
    ui.Frame();
    ImRect modelAction;
    if (!Check(ui.FocusNative(ui.Window()->GetID("Inspect model"), modelAction),
               "actual model action is reachable through ordinary keyboard navigation"))
        return;
    ui.Click(modelAction.GetCenter());
    Check(ui.state.showAssetBrowser && ui.state.selectAssetDetails && ui.state.revealModelStructure &&
              ui.state.browserSelection == record.id,
          "actual Inspect model action opens details for the exact source mesh and requests model structure");
    Check(ui.Bytes() == before && ui.doc.Generation() == generation && !ui.doc.CanUndo() &&
              !ui.doc.EditInProgress(),
          "inspecting a model does not create scene children or change authored content/history");
    ui.state.showAssetBrowser = ui.state.selectAssetDetails = ui.state.revealModelStructure = false;
    ui.state.mode = EditorMode::Play;
    ui.Frame();
    auto modelInPlay = modelAction.GetCenter();
    modelInPlay.y += ImGui::GetTextLineHeightWithSpacing(); // The read-only notice occupies one line.
    ui.Click(modelInPlay);
    Check(!ui.state.showAssetBrowser && !ui.state.revealModelStructure && ui.Bytes() == before,
          "Play's model action is disabled until the authored Asset Browser can actually display it");
}
void ReadOnlyDisclosureNavigation() {
    InspectorFrames ui;
    ui.Object().body = SceneBodyComponent{};
    ui.Frame();
    ui.Frame();
    auto *properties = ui.Properties();
    if (!Check(properties != nullptr, "read-only navigation uses the actual component panel"))
        return;
    const auto header = ImHashStr("Body", 0, properties->GetID("Body"));
    const auto before = ui.Bytes();
    ui.state.mode = EditorMode::Play;
    ui.Frame();
    ImRect playHeader;
    if (!Check(ui.FocusNative(header, playHeader, properties),
               "Play component disclosure remains keyboard focusable"))
        return;
    ui.Click(playHeader.GetCenter());
    Check(properties->StateStorage.GetBool(header) && ui.Bytes() == before,
          "actual Play pointer expands component details without changing the authored scene");

    ui.state.mode = EditorMode::Edit;
    ui.Frame();
    ImRect enabledField;
    if (!Check(ui.FocusNative(properties->GetID("Collider enabled"), enabledField, properties),
               "enabled authored toggle is reached through real keyboard navigation"))
        return;
    const bool originalEnabled = ui.Object().body->enabled;
    ui.Click(enabledField.GetCenter());
    Check(ui.Object().body->enabled != originalEnabled && ui.doc.CanUndo(),
          "same pointer stimulus changes the enabled collider control in Edit");
    ui.doc.Undo();
    ui.Frame();
    ImRect editHeader;
    if (!Check(ui.FocusNative(header, editHeader, properties),
               "actual header rectangle is available before Play comparison"))
        return;
    const auto ellipsis = [](ImRect headerRect) {
        return ImVec2(headerRect.Max.x - 16, headerRect.Min.y + 14);
    };
    ui.Click(ellipsis(editHeader));
    ui.Frame();
    if (!ImGui::GetCurrentContext()->OpenPopupStack.empty()) {
        auto *popup = ImGui::GetCurrentContext()->OpenPopupStack.back().Window;
        ui.Activate(popup->GetID("Copy component"), false);
        Check(ui.doc.ClipboardComponent() == "body" && ui.Bytes() == before,
              "component card copies without changing authored state");
        ui.Frame();
        ui.Click(ellipsis(editHeader));
    }
    Check(!ImGui::GetCurrentContext()->OpenPopupStack.empty(),
          "Edit pointer reaches the real component-actions button and opens its menu");
    if (!ImGui::GetCurrentContext()->OpenPopupStack.empty()) {
        ui.Frame(); // Popup auto-size resolves before observing its actual row bounds.
        auto *popup = ImGui::GetCurrentContext()->OpenPopupStack.back().Window;
        // Remove is the last row, below Copy and Paste. Use the same pointer target in Play.
        ui.Click({popup->InnerClipRect.GetCenter().x, popup->DC.CursorMaxPos.y - ImGui::GetFontSize() / 2});
        Check(!ui.Object().body, "enabled component menu genuinely removes the body");
        ui.doc.Undo();
    }
    ui.Frame();
    ImRect addComponent;
    if (!Check(ui.FocusNative(ui.Window()->GetID("##add"), addComponent),
               "Edit Add component is reachable as an actual native combo"))
        return;
    ui.Click(addComponent.GetCenter());
    Check(!ImGui::GetCurrentContext()->OpenPopupStack.empty(),
          "Edit pointer opens the actual Add component menu");
    ui.Key(ImGuiKey_Escape, true);
    ui.Key(ImGuiKey_Escape, false);

    const auto locked = ui.Bytes();
    const auto generation = ui.doc.Generation();
    // The fixture changes mode directly instead of handing focus to the Game
    // viewport as the application's actual Play workflow does. The child can
    // therefore remember its component-actions button, now disabled. Exercise
    // ordinary keyboard recovery as well as the read-only pointer safeguards.
    ui.state.mode = EditorMode::Play;
    ui.Frame();
    if (!Check(ui.FocusNative(header, playHeader, properties),
               "Play header stays navigable after authoring controls lock"))
        return;
    const ImVec2 shift{playHeader.Min.x - editHeader.Min.x, playHeader.Min.y - editHeader.Min.y};
    auto toggleInPlay = enabledField.GetCenter();
    toggleInPlay.x += shift.x;
    toggleInPlay.y += shift.y;
    ui.Click(toggleInPlay);
    Check(ui.Object().body && ui.Object().body->enabled == originalEnabled,
          "actual Play pointer cannot change the authored collider toggle");
    ui.Click(ellipsis(playHeader));
    Check(ImGui::GetCurrentContext()->OpenPopupStack.empty() && ui.Object().body.has_value(),
          "component removal action stays disabled while Play disclosure is enabled");
    ui.Click(addComponent.GetCenter());
    Check(ImGui::GetCurrentContext()->OpenPopupStack.empty(),
          "Add component stays disabled during Play despite enabled disclosure navigation");
    ui.Click(playHeader.GetCenter(), ImGuiMouseButton_Right);
    Check(!ImGui::GetCurrentContext()->OpenPopupStack.empty(),
          "read-only header context still exposes its component action menu");
    if (!ImGui::GetCurrentContext()->OpenPopupStack.empty()) {
        ui.Frame(); // Popup auto-size resolves before observing its actual row bounds.
        auto *popup = ImGui::GetCurrentContext()->OpenPopupStack.back().Window;
        // Remove is the last row, below Copy and Paste. Use the same pointer target in Play.
        ui.Click({popup->InnerClipRect.GetCenter().x, popup->DC.CursorMaxPos.y - ImGui::GetFontSize() / 2});
        ui.Key(ImGuiKey_Escape, true);
        ui.Key(ImGuiKey_Escape, false);
    }
    Check(ui.Object().body.has_value() && ui.Bytes() == locked && ui.doc.Generation() == generation &&
              !ui.doc.EditInProgress(),
          "disabled Remove menu and other Play pointers preserve exact authored bytes/history");
}
void NativeDeformableAuthoring(){
    namespace fs=std::filesystem;
    const auto root=fs::temp_directory_path()/("judas-inspector-native-material-"+std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    struct Cleanup{fs::path path;~Cleanup(){std::error_code error;fs::remove_all(path,error);}} cleanup{root};
    Project project;std::string error;if(!Project::CreateNew(root.string(),"Native material authoring",project,error))throw std::runtime_error(error);
    AssetDatabase assets;assets.Scan(project.RootDir(),project.AssetsDir());ResourceManager resources(nullptr,&assets);
    InspectorFrames ui;ui.state.project=&project;ui.state.assets=&assets;ui.state.resources=&resources;
    ui.Object().deformable=DeformableSettings{};
    ui.state.deformableColumns=2;ui.state.deformableRows=2;ui.state.deformableSubdivision=6;ui.state.deformableSize={2,1.2f,5};ui.state.deformableDestination="frame.judasdeform";
    Check(BakeEditorDeformable(ui.doc,ui.Object().id,ui.state,10),"fresh-object workflow creates a physical vehicle frame without native solver arrays");
    const auto frameId=ui.Object().deformable->asset;resources.RequestDeformable(frameId);resources.WaitForAll();
    auto frame=resources.GetDeformable(frameId,error);
    Check(frame&&frame->fracture&&frame->fracture->rigid&&frame->fracture->parts.size()==24&&frame->fracture->HasMaterials()&&frame->fracture->filterNeighbours,"structural preset owns 24 real MK2 sections with finite material connections");
    double volume=0;if(frame)for(const auto& element:frame->solids)volume+=element.volume;
    Check(std::abs(volume*ui.Object().deformable->material.density-1500)<1e-8&&!ui.Object().deformable->panel.enabled,"physical frame preset assigns coherent total mass and does not activate sheet material on rigid cells");
    const auto source=root/"Assets/source.obj";{std::ofstream out(source);out<<"v -1 0 -2\nv 1 0 -2\nv 1 0 2\nv -1 0 2\nf 1 3 2\nf 1 4 3\n";}
    AssetRecord sourceAsset;if(!assets.Track(source.string(),sourceAsset,error))throw std::runtime_error(error);
    ui.state.deformableSource=sourceAsset.id;ui.state.deformableDestination="bound-frame.judasdeform";
    Check(BakeEditorDeformable(ui.doc,ui.Object().id,ui.state,9),"ordinary inspector workflow binds a detailed source to an existing physical structure");
    const auto boundId=ui.Object().deformable->asset;resources.RequestDeformable(boundId);resources.WaitForAll();auto bound=resources.GetDeformable(boundId,error);
    Check(bound&&bound->structuralSkin&&bound->sourceAsset==sourceAsset.id,"inspector-created detailed binding passes the actual normal resource preparation path");
    ui.doc.Undo();const bool undone=ui.Object().deformable->asset==frameId;ui.doc.Redo();
    Check(undone&&ui.Object().deformable->asset==boundId,"structural source binding participates in ordinary authored undo and redo");
    Check(!BakeEditorDeformable(ui.doc,ui.Object().id,ui.state,9)&&ui.Object().deformable->asset==boundId,"existing destination rejects without replacing the current physical binding");
    auto& panel=ui.doc.GetScene().CreateObject("Separately authored physical panel");const auto panelId=panel.id;panel.deformable=DeformableSettings{};
    ui.state.deformableColumns=6;ui.state.deformableRows=6;ui.state.deformableNormalAxis=1;ui.state.deformableDestination="panel.judasdeform";
    Check(BakeEditorDeformable(ui.doc,panelId,ui.state,8),"normal authoring fits a detailed single-surface panel on a fresh scene object");
    const auto* authored=ui.doc.GetScene().Find(panelId);
    Check(authored&&authored->deformable&&authored->deformable->panel.enabled,"fitted panel uses native physical panel material rather than a cosmetic mesh");
}

} // namespace

int main() {
    try {
        FocusedSpecialists();
        FindByIntent();
        MaterialGesture();
        SelectionTasks();
        IdleFrames();
        PositionAxis(0, "12.5", 12.5f);
        PositionAxis(1, "-8.25", -8.25f);
        PositionAxis(2, "0.125", .125f);
        RotationUndo();
        NameUndo();
        ReadOnlyPlay();
        AddComponent();
        ScriptPropertyLayoutAndUndo();
        ModelInspectionShortcut();
        ReadOnlyDisclosureNavigation();
        NativeDeformableAuthoring();
    } catch (const std::exception &error) {
        Check(false, error.what());
    }
    std::printf("Inspector workflow: %u checks, %u failures\n", checks, failures);
    return failures ? 1 : 0;
}
