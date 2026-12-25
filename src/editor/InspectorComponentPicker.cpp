#include "InspectorComponentPicker.h"
#include "ComponentEditors.h"
#include "EditorDesign.h"
#include "EditorPanels.h"
#include "EditorTheme.h"
#include "imgui_internal.h"
#include <algorithm>
#include <cstring>
#include <sstream>
#include <string_view>

namespace InspectorComponents {
EditorVisuals::Icon ComponentIcon(const char *name) {
    using Icon = EditorVisuals::Icon;
    const std::string title(name);
    if (title == "Scripts")
        return Icon::Script;
    if (title == "Character motor" || title == "Player start")
        return Icon::Person;
    if (title.find("Audio") == 0)
        return Icon::Audio;
    if (title.find("Animation") == 0 || title == "Ragdoll")
        return Icon::Animation;
    if (title == "Render camera")
        return Icon::Camera;
    if (title == "Light")
        return Icon::Light;
    if (title == "Runtime UI")
        return Icon::UI;
    if (title == "Planet terrain" || title == "Landscape" || title.find("Gravity") == 0)
        return Icon::Globe;
    return Icon::Cube;
}

const char *ComponentTitle(const ComponentEditor &editor, const SceneObject &object) {
    const std::string name(editor.name);
    if (name == "Render")
        return object.render && object.render->shape == SceneShape::Sprite ? "Sprite" : "Appearance";
    if (name == "Body")
        return "Physics body";
    if (name == "Character motor")
        return "Capsule & support";
    if (name == "Render camera") return "Lens and output";
    if (name == "Light") return "Lighting";
    if (name == "Audio emitter") return "Sound and playback";
    if (name == "Runtime UI")
        return "User interface";
    if (name == "Visual socket")
        return "Attachment";
    if (name == "Landscape" && !object.landscape)
        return "New landscape (Terrain tools)";
    return editor.name;
}

static const char *TaskTitle(const ComponentEditor &item, const SceneObject &object) {
    const std::string name = item.name;
    if (name == "Scripts") return object.characterMotor ? "Movement and script settings" : "Behaviour settings";
    if (name == "Character motor") return "Capsule and ground support";
    if (name == "Render" && object.render->shape != SceneShape::Sprite) return "Appearance and materials";
    if (name == "Audio emitter") return "Sound and playback";
    if (name == "Animation") return "Clip and playback";
    if (name == "Runtime UI") return "HUD binding";
    return ComponentTitle(item, object);
}

// The names come from the registry. These terms describe tasks, not another
// set of components. Looking up a property never loads a script or asset.
struct ComponentHelp {
    const char *summary;
    const char *terms;
};

static ComponentHelp HelpFor(std::string_view name) {
    if (name == "Render") return {"Shape, colour and material for this object.", "color texture opacity tint shadow mesh model metallic roughness visible hide sprite surface"};
    if (name == "Body") return {"Collision shape, mass and friction.", "collider collide rigidbody rigid body bounce restitution hitbox sensor trigger solid fall static dynamic"};
    if (name == "Character motor") return {"A character's shape and ground support.", "capsule player floor slope gravity movement collisions"};
    if (name == "Scripts") return {"Game behaviour and per-object settings.", "judasjs code behavior"};
    if (name == "Animation") return {"Play clips and blend poses on a model.", "animate skeleton bones ik inverse kinematics"};
    if (name == "Render camera") return {"Lens and output for an extra view.", "zoom fov field of view perspective orthographic screen"};
    if (name == "Light") return {"Colour, brightness, range and shadows.", "color lamp spot point intensity lighting cone"};
    if (name == "Audio emitter") return {"Play a sound from this object.", "clip source noise volume pitch loop spatial"};
    if (name == "Audio listener") return {"Listen from this object's position.", "hear ears sound"};
    if (name == "Audio environment") return {"Change how a room sounds.", "reverb zone acoustics"};
    if (name == "Runtime UI") return {"Display a UI document in the game.", "hud menus canvas buttons text interface"};
    if (name == "Particle emitter") return {"Emit particles in the scene.", "dust smoke sparks effects vfx"};
    if (name == "Powertrain") return {"Connect a chassis to driven wheels.", "car vehicle drive motor engine gears"};
    if (name == "Wheel") return {"Suspension, steering and tyre settings.", "car vehicle tire brakes"};
    if (name == "Gravity region") return {"Uniform for floors, radial for planets.", "faithful radical gravity field tilted room"};
    if (name == "Gravity selection") return {"Override gravity for this object only.", "weightless zero g acceleration"};
    if (name == "Celestial") return {"Mutual gravity between massive bodies.", "newton orbital orbit attraction"};
    if (name == "Basic water") return {"A visible surface and swimming area.", "swim lake pond river"};
    if (name == "Fluid volume") return {"Simulate water in a bounded grid.", "advanced water simulation liquid"};
    if (name == "Landscape") return {"Open the terrain tools to shape ground.", "terrain hills sculpt paint heightmap caves"};
    if (name == "Planet terrain") return {"Configure a spherical planet surface.", "sphere world"};
    if (name == "Navigation agent") return {"Follow a route across navigable ground.", "pathfinding npc walk"};
    if (name == "Navigation surface") return {"Bake walkable ground for agents.", "pathfinding navmesh"};
    if (name == "Navigation link") return {"Connect two points on a route.", "pathfinding bridge jump"};
    if (name == "Navigation obstacle") return {"Block a route for nearby agents.", "pathfinding avoid"};
    if (name == "Navigation modifier") return {"Adjust route preferences in an area.", "pathfinding cost"};
    if (name == "Visual socket") return {"Attach a prop to an animated joint.", "bone hand attachment hold"};
    if (name == "Ragdoll") return {"Map a rig to physical body parts.", "bones muscles fall physics"};
    if (name == "Joint") return {"Constrain motion between bodies.", "physics hinge spring slider"};
    if (name == "Deformable") return {"A mesh that bends under load.", "deform soft body panel"};
    if (name == "Hair and fur") return {"Fibre and grooming controls.", "groom strands"};
    if (name == "Atmosphere") return {"Scene atmosphere and sky settings.", "fog haze"};
    if (name == "Weather region") return {"Local weather within an area.", "rain wind storm"};
    if (name == "Weather wind response") return {"How wind affects this object.", "gust"};
    if (name == "Combustible") return {"How this object burns.", "fire flammable ignite"};
    return {"", ""};
}

bool ComponentMatches(const ComponentEditor &editor, const SceneObject &object, const char *query,
                      const char *task) {
    if (!*query) return true;
    const auto help = HelpFor(editor.name);
    std::string searchable = std::string(editor.name) + " " + ComponentTitle(editor, object) + " " + task +
                             " " + help.summary + " " + help.terms;
    if (object.characterMotor && std::string_view(editor.name) == "Scripts")
        searchable += " jump speed camera third person first person walk run";
    // Preserve the Add menu's explicit lists/exclusions, then accept short
    // phrases such as "make it collide" and "change jump speed".
    if (std::strchr(query, ',') || *query == '-' || std::strstr(query, " -"))
        return ImGuiTextFilter(query).PassFilter(searchable.c_str());
    std::istringstream words(query);
    for (std::string word; words >> word;) {
        if (!ImStricmp(word.c_str(), "a") || !ImStricmp(word.c_str(), "the") ||
            !ImStricmp(word.c_str(), "it") || !ImStricmp(word.c_str(), "make") ||
            !ImStricmp(word.c_str(), "change") || !ImStricmp(word.c_str(), "edit") ||
            !ImStricmp(word.c_str(), "add"))
            continue;
        if (!ImStristr(searchable.c_str(), nullptr, word.c_str(), nullptr)) return false;
    }
    return true;
}

static bool ComponentChoice(const ComponentEditor &editor, const char *label, bool selected = false) {
    const float em = ImGui::GetFontSize();
    const float pad = ImGui::GetStyle().FramePadding.x;
    const float width = std::max(1.f, ImGui::GetContentRegionAvail().x - 2 * pad - em * 1.6f);
    const auto *summary = HelpFor(editor.name).summary;
    const auto *end = ImGui::FindRenderedTextEnd(label);
    const float lines = ImGui::CalcTextSize(label, end, false, width).y;
    const float height = ImGui::CalcTextSize(summary, nullptr, false, width).y;
    ImGui::PushOverrideID(ImGui::GetID(label));
    const bool picked = EditorDesign::Row("", selected, {-1, em + lines + height});
    ImGui::PopID();
    if (ImGui::IsItemVisible()) {
        const auto lo = ImGui::GetItemRectMin();
        auto *draw = ImGui::GetWindowDrawList();
        const float top = lo.y + .38f * em;
        EditorVisuals::DrawIcon(draw, ComponentIcon(editor.name), {lo.x + pad, top}, em,
                                ImGui::GetColorU32(EditorSecondaryAccent()));
        const float x = lo.x + pad + em * 1.6f;
        draw->AddText(nullptr, em, {x, top}, ImGui::GetColorU32(ImGuiCol_Text), label, end, width);
        draw->AddText(nullptr, em, {x, top + lines + em * .24f}, ImGui::GetColorU32(ImGuiCol_TextDisabled),
                      summary, nullptr, width);
    }
    return picked;
}


const char *ComponentPurpose(const char *name) { return HelpFor(name).summary; }

static const ComponentEditor *AddOptions(const SceneObject &object, const char *query, bool suggested) {
    std::vector<const ComponentEditor *> choices;
    for (const auto &item : ComponentEditorRegistry())
        if ((item.add || item.requestAdd) && !item.has(object) && ComponentMatches(item, object, query))
            choices.push_back(&item);
    std::sort(choices.begin(), choices.end(), [&](auto *a, auto *b) {
        return ImStricmp(ComponentTitle(*a, object), ComponentTitle(*b, object)) < 0;
    });
    if (choices.empty()) {
        if (!suggested) ImGui::TextWrapped("Nothing to add matches this search. Check the settings already on this object.");
        return nullptr;
    }
    if (suggested) ImGui::SeparatorText("Available to add");
    for (auto *item : choices) {
        const auto name = ComponentTitle(*item, object);
        std::string title = std::string(suggested ? "Add " : "") + name + "###" + item->name;
        if (ComponentChoice(*item, title.c_str())) return item;
    }
    return nullptr;
}

static void SizePicker() {
    const auto work = ImGui::GetWindowViewport()->WorkSize;
    const float width = std::min(.95f * work.x, std::max(ImGui::GetContentRegionAvail().x, ImGui::GetFontSize() * 25));
    ImGui::SetNextWindowSizeConstraints({width, 0}, {width, std::min(work.y * .58f, ImGui::GetTextLineHeightWithSpacing() * 21)});
}

const ComponentEditor *FindSettings(const SceneObject &object, EditorPanelState &state,
                                    const std::vector<const ComponentEditor *> &attached) {
    const ComponentEditor *picked = nullptr;
    ImGui::SetNextItemWidth(-1);
    SizePicker();
    bool open;
    {
        EditorDesign::FieldFrame field;
        open = ImGui::BeginCombo("##jumpCard", "Find settings...", ImGuiComboFlags_PopupAlignLeft);
    }
    if (!open) {
        state.componentFilter[0] = 0;
        return nullptr;
    }
    if (ImGui::IsWindowAppearing()) {
        state.componentFilter[0] = 0;
        ImGui::SetKeyboardFocusHere();
    }
    ImGui::SetNextItemWidth(-1);
    const bool enter = ImGui::InputTextWithHint("##filterCards", "What would you like to change?",
        state.componentFilter, sizeof(state.componentFilter),
        ImGuiInputTextFlags_EscapeClearsAll | ImGuiInputTextFlags_EnterReturnsTrue);
    const ComponentEditor *first = nullptr;
    for (auto *item : attached) {
        const auto title = TaskTitle(*item, object);
        if (!ComponentMatches(*item, object, state.componentFilter, title)) continue;
        if (!first) first = item;
        ImGui::PushID(item->name);
        if (ComponentChoice(*item, title, first == item && state.componentFilter[0])) picked = item;
        ImGui::PopID();
    }
    if (!first) {
        ImGui::TextWrapped("No matching settings on this object.");
        // Enter in the search box can only open existing settings. Adding a
        // missing capability always requires choosing a labelled Add action.
        if (state.mode == EditorMode::Edit && state.componentFilter[0])
            picked = AddOptions(object, state.componentFilter, true);
    } else if (enter) {
        picked = first;
        ImGui::CloseCurrentPopup();
    }
    ImGui::EndCombo();
    if (picked) state.componentFilter[0] = 0;
    return picked;
}

void AddComponent(EditorDocument &doc, EditorPanelState &state, const ComponentEditor &component) {
    auto *object = doc.SelectedObject();
    if (state.mode != EditorMode::Edit || !object || component.has(*object)) return;
    if (component.requestAdd) {
        component.requestAdd(state);
    } else if (component.add) {
        doc.BeginEdit();
        component.add(*object);
        doc.CommitEdit();
        if (!doc.ValidationError().empty()) {
            state.status = doc.ValidationError();
            return;
        }
        state.inspectorTask.clear();
        state.componentFilter[0] = 0;
        state.revealComponent = component.name;
    }
}

void DrawAddComponentMenu(EditorDocument &doc, const SceneObject &object, EditorPanelState &state) {
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, {10, 8});
    ImGui::SetNextItemWidth(-1);
    SizePicker();
    bool open;
    {
        EditorDesign::FieldFrame field;
        open = ImGui::BeginCombo("##add", "+  Add component...", ImGuiComboFlags_PopupAlignLeft);
    }
    ImGui::PopStyleVar();
    if (!open) return;
    static char filter[192]{};
    if (ImGui::IsWindowAppearing()) {
        filter[0] = 0;
        ImGui::SetKeyboardFocusHere();
    }
    EditorDesign::Search("Find component", "Find by name or purpose", filter, sizeof(filter));
    const auto *choice = AddOptions(object, filter, false);
    ImGui::EndCombo();
    if (choice) AddComponent(doc, state, *choice);
}
} // namespace InspectorComponents
