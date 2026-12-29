#include "EditorCreationMenu.h"
#include "EditorCorePanels.h"
#include "planet/PlanetGeography.h"
#include "InspectorFieldLabel.h"
#include "InspectorComponentPicker.h"
#include "InspectorRows.h"
#include "InspectorTransform.h"
#include "TransformField.h"
#include "InspectorTasks.h"
#include "LandscapeScope.h"
#include "WorldDraftControls.h"
#include "SceneSerialization.h"
#include "ComponentEditors.h"
#include "EditorPanelWidgets.h"
#include "EditorPanels.h"
#include "LiveScriptFields.h"
#include "EditorWidgets.h"
#include "EditorWorkspace.h"
#include "EditorTheme.h"
#include "EditorVisuals.h"
#include "EditorDesign.h"
#include "Project.h"
#include "RuntimeWorld.h"
#include "imgui.h"
#include "imgui_internal.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string_view>
#include <filesystem>
#include <fstream>
#include <functional>
#include <optional>
#include <glm/gtc/quaternion.hpp>
#include <set>
#include <sstream>

using namespace EditorPanelWidgets;
using namespace InspectorComponents;
#include "EditorAIWorkflow.h"
#include "EditorScriptWorkflow.h"
#include "ModelCollision.h"
#include "ModelCook.h"
#include "Prefab.h"
#include "RenderPreview.h"
#include "ResourceManager.h"
#include "RuntimeInspector.h"

namespace {
// One real input owns the entire heading, including the second line of a
// long name. Only the resting text wraps; activation never swaps widgets.
void ObjectName(EditorDocument &doc, SceneObject &object) {
    ImGui::PushFont(EditorVisuals::HeadingFont());
    ImGui::PushOverrideID(ImGui::GetID("Name"));
    ImGui::PushStyleColor(ImGuiCol_FrameBg, ImVec4(0, 0, 0, 0));
    ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 0.f);
    const float width = std::max(1.f, ImGui::GetContentRegionAvail().x - 12.f);
    const auto &name = object.name;
    const float line = ImGui::GetTextLineHeight();
    const bool wrap = ImGui::GetActiveID() != ImGui::GetID("") && ImGui::CalcTextSize(name.c_str()).x > width;
    const float height = wrap ? std::min(ImGui::CalcTextSize(name.c_str(), nullptr, false, width).y, 3 * line) : line;
    const auto ink = ImGui::GetColorU32(ImGuiCol_Text);
    if (wrap) ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0, 0, 0, 0));
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, {6, 3 + (height - line) * .5f});
    std::string buffer = name;
    buffer.resize(buffer.size() + 512);
    ImGui::SetNextItemWidth(-1);
    const bool renamed = ImGui::InputText("", buffer.data(), buffer.size());
    if (ImGui::IsItemActivated()) doc.BeginEdit();
    if (renamed) object.name = buffer.c_str();
    if (wrap) {
        ImGui::PopStyleColor();
        auto *draw = ImGui::GetWindowDrawList();
        const auto at = ImGui::GetItemRectMin();
        draw->PushClipRect(at, {at.x + width + 6, at.y + height + 3}, true);
        draw->AddText(nullptr, 0, {at.x + 6, at.y + 3}, ink, name.c_str(), nullptr, width);
        draw->PopClipRect();
    }
    ImGui::SetItemTooltip("%s\nClick to rename", name.c_str());
    TrackEdit(doc);
    ImGui::PopStyleVar(2);
    ImGui::PopStyleColor();
    ImGui::PopID();
    ImGui::PopFont();
}

// Shared surfaces do not introduce child windows or ID scopes. The inspector
// owns edit transactions; the design primitives own only interaction/paint.
EditorVisuals::Icon ObjectIcon(const SceneObject &object) {
    using Icon = EditorVisuals::Icon;
    if (object.characterMotor )
        return Icon::Person;
    if (object.renderCamera)
        return Icon::Camera;
    if (object.light)
        return Icon::Light;
    if (object.planet || object.landscape || object.gravity || object.celestial)
        return Icon::Globe;
    if (object.ui)
        return Icon::UI;
    if (object.audioEmitter || object.audioListener)
        return Icon::Audio;
    if (!object.scripts.empty() && !object.render)
        return Icon::Script;
    return Icon::Cube;
}

const char *ObjectType(const SceneObject &object) {
    if (object.characterMotor)
        return "Character";
    if (object.renderCamera)
        return "Camera";
    if (object.light)
        return "Light";
    if (object.planet)
        return "Planet terrain";
    if (object.landscape)
        return "Landscape";
    if (object.ui) return "User interface";
    if (object.gravity) return "Gravity region";
    if (object.basicWater) return "Basic water";
    if (object.fluidVolume) return "Advanced water";
    if (object.audioEmitter) return "Audio source";
    if (object.body) return "Physical object";
    if (object.render && object.render->shape == SceneShape::Sprite)
        return "Sprite";
    if (!object.scripts.empty())
        return "Scripted object";
    return "Scene object";
}

template <class Publish>
void CompactAxes(const TransformGrid &grid, EditorDocument &doc, const char *id, const char *label,
                 glm::vec3 values, float speed, const char *format, Publish publish) {
    const auto originalId = ImGui::GetID(id);
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted(label);
    // Match the original native widget IDs, keyboard focus and transaction boundaries.
    ImGui::PushOverrideID(originalId);
    ImGui::PushID("");
    for (int axis = 0; axis < 3; ++axis) {
        ImGui::SameLine(grid.Column(axis), 0);
        ImGui::PushID(axis);
        ImGui::SetNextItemWidth(grid.field);
        if (values[axis] == 0.f) values[axis] = 0.f; // Avoid displaying negative zero from Euler conversion.
        const bool changed = TransformField(values[axis], speed, format);
        grid.Underline();
        if (changed || ImGui::IsItemActivated())
            doc.BeginEdit();
        if (changed)
            publish(values);
        TrackEdit(doc);
        ImGui::SetItemTooltip("%s %c   %.7g\nClick to type or drag to adjust. Esc cancels.", id, 'X' + axis,
                              double(values[axis]));
        ImGui::PopID();
    }
    ImGui::PopID();
    ImGui::PopID();
}

void FoundationFields(EditorToolSession &session, uint64_t owner, uint64_t id=0) {
    auto &tool = id ? session.selectedBase : session.site;
    ImGui::DragFloat(InspectorFieldLabel("Width (m)"),&tool.baseWidth,.1f,1,100,"%.1f");
    ImGui::DragFloat(InspectorFieldLabel("Depth (m)"),&tool.baseDepth,.1f,1,100,"%.1f");
    ImGui::DragFloat(InspectorFieldLabel("Heading (°)"),&tool.bearing,.5f,-180,180,"%.1f");
    ImGui::Checkbox("Level ground beneath base",&tool.levelBase);
    ImGui::SetItemTooltip("Flatten the footprint with a 3 m shoulder. Clear to restore the original ground.");
    if (!id && session.active == EditorToolSession::PlanetBase) return;
    if(ImGui::Button(id?"Update foundation":"Place foundation",{-1,0})){
        session.placeBase=owner;
        session.foundation=id;
    }
}

glm::dvec2 AnchorDegrees(const PlanetFeature &feature) {
    const auto &axis = feature.frame.axis;
    return {glm::degrees(std::asin(std::clamp(axis.y, -1., 1.))), glm::degrees(std::atan2(axis.x, axis.z))};
}

// The editable value lives in geography. Three disabled drags discard the
// exponent of a large origin-relative offset in the default Inspector width.
void AnchoredTransform(const SceneObject &object, const PlanetFeature *feature, const SceneObject *owner) {
    if (!feature) {
        ImGui::TextWrapped("Fixed planet patch. Use the terrain brushes below.");
    } else if (feature->ocean) {
        ImGui::TextWrapped("Sea level on %s   %.3f m", owner->name.c_str(), feature->frame.altitude);
    } else {
        const auto degrees = AnchorDegrees(*feature);
        ImGui::TextWrapped("Anchor on %s", owner->name.c_str());
        ImGui::TextWrapped("%.5f° %c    %.5f° %c", std::abs(degrees.x), degrees.x < 0 ? 'S' : 'N',
                           std::abs(degrees.y), degrees.y < 0 ? 'W' : 'E');
        ImGui::SetItemTooltip("Latitude and longitude of the construction frame. Linked roads can share an anchor.");
    }
    if (ImGui::TreeNode("Scene transform")) {
        const auto axes = [](const char *name, glm::vec3 v, int digits = 6) {
            ImGui::TextDisabled("%s", name);
            for (int axis = 0; axis < 3; ++axis) {
                char value[48];
                std::snprintf(value, sizeof value, "%c %.*g", 'X' + axis, digits, double(v[axis]));
                if (axis) NextActionOnRow(value);
                ImGui::TextUnformatted(value);
            }
        };
        const auto &t = object.transform;
        axes("From scene origin (m)", t.position, 9);
        axes("Rotation (degrees)", glm::degrees(glm::eulerAngles(glm::normalize(t.rotation))));
        axes("Scale", t.scale);
        ImGui::TreePop();
    }
    ImGui::Spacing();
}

void PinnedTransform(EditorDocument &doc, SceneObject &object) {
    const SceneObject *owner = nullptr;
    const auto *feature = PlanetGeography::Find(doc.GetScene(), object.id, owner);
    if (feature || (object.landscape && object.landscape->planet))
        return AnchoredTransform(object, feature, owner);

    const TransformGrid grid;
    grid.Begin(object.parent ? "Local" : "World");
    CompactAxes(grid, doc, "Position", grid.compact ? "Pos" : "Position", object.transform.position, .05f, "%.4g",
                [&](glm::vec3 value) { object.transform.position = value; });
    CompactAxes(grid, doc, "Rotation (deg)", grid.compact ? "Rot" : "Rotation",
                glm::degrees(glm::eulerAngles(glm::normalize(object.transform.rotation))), .5f, "%.3g",
                [&](glm::vec3 value) { object.transform.rotation = glm::normalize(glm::quat(glm::radians(value))); });
    CompactAxes(grid, doc, "Scale", "Scale", object.transform.scale, .01f, "%.4g",
                [&](glm::vec3 value) { object.transform.scale = value; });
    grid.End();
}

// Collapsed sections should still tell you which sort of object you selected.
// Use only authored data. Never load a material, inspect code or query Play here.
const char *ComponentSummary(const char *name, const SceneObject &o) {
    const std::string_view kind(name);
    if (kind == "Render") {
        if (!o.render->visible || !o.renderVisible) return "Hidden";
        switch (o.render->shape) {
        case SceneShape::Box: return "Box";
        case SceneShape::Sphere: return "Sphere";
        case SceneShape::Mesh: return "Mesh";
        case SceneShape::Compound: return "Compound";
        default: return "";
        }
    }
    if (kind == "Body") {
        if (!o.body->enabled) return "Off";
        if (o.body->sensor) return "Sensor";
        if (o.body->motion == SceneBodyMotion::Static) return "Static";
        return o.body->motion == SceneBodyMotion::Dynamic ? "Dynamic" : "Kinematic";
    }
    if (kind == "Light")
        return !o.light->enabled ? "Off" : o.light->kind == SceneLightKind::Spot ? "Spot" : "Point";
    if (kind == "Audio emitter")
        return !o.audioEmitter->enabled ? "Off" : o.audioEmitter->asset.empty() ? "No clip" :
               o.audioEmitter->spatial ? "3D" : "2D";
    if (kind == "Render camera")
        return !o.renderCamera->enabled ? "Off" :
               o.renderCamera->lens.projection == CameraProjectionKind::Perspective ? "Perspective" : "Ortho";
    if (kind == "Gravity region") return o.gravity->kind == SceneGravityKind::Uniform ? "Uniform" : "Radial";
    if (kind == "Character motor") return o.characterMotor->enabled ? "On" : "Off";
    if (kind == "Runtime UI") return !o.ui->enabled ? "Off" : o.ui->asset.empty() ? "Unbound" : "Bound";
    return "";
}

bool ComponentHeader(EditorDocument &doc, const ComponentEditor &editor, SceneObject &o,
                     EditorPanelState &state, bool &paste, bool primary) {
    ImGui::PushID(editor.name);
    const bool reveal = state.revealComponent == editor.name;
    if (reveal) {
        ImGui::SetNextItemOpen(true);
        state.revealComponent.clear();
    }
    const bool common = std::string(editor.name) == "Scripts" || std::string(editor.name) == "Landscape";
    const char *title = ComponentTitle(editor, o);
    // Display friendlier titles without changing existing collapse/widget IDs.
    const char *originalTitle =
        std::string(editor.name) == "Render" && o.render && o.render->shape == SceneShape::Sprite
            ? "Sprite"
            : editor.name;
    const auto headerId = ImGui::GetID(originalTitle);
    bool open = InspectorDisclosure(title, primary || common, headerId, ImGui::GetFontSize() + 9);
    if (reveal)
        ImGui::SetScrollHereY(0.08f);
    const auto minimum = ImGui::GetItemRectMin(), maximum = ImGui::GetItemRectMax();
    const float size = ImGui::GetFontSize();
    const float top = minimum.y + (maximum.y - minimum.y - size) * .5f;
    const auto color = common ? EditorSecondaryAccent() : EditorVisuals::AccentColor();
    EditorVisuals::DrawIcon(ImGui::GetWindowDrawList(), ComponentIcon(editor.name),
                            {minimum.x + size + 8, top}, size, ImGui::GetColorU32(color));
    const char *summary = ComponentSummary(editor.name, o);
    if (!open && *summary && ImGui::IsItemVisible()) {
        const float right = maximum.x - 38 * ImGui::GetIO().FontGlobalScale;
        const float left = right - ImGui::CalcTextSize(summary).x;
        const float textWidth = EditorVisuals::HeadingFont()->CalcTextSizeA(size, FLT_MAX, 0, title).x;
        if (left > minimum.x + 2 * size + textWidth + 26)
            ImGui::GetWindowDrawList()->AddText({left, top}, ImGui::GetColorU32(ImGuiCol_TextDisabled), summary);
    }
    const auto *purpose = ComponentPurpose(editor.name);
    ImGui::SetItemTooltip("%s%s%s  /  Right-click for actions", purpose, *purpose ? "\n" : "", editor.name);
    ImGui::OpenPopupOnItemClick("Component actions");
    const auto afterHeader = ImGui::GetCursorScreenPos();
    const float scale = ImGui::GetIO().FontGlobalScale;
    ImGui::SetCursorScreenPos({maximum.x - 32 * scale, (maximum.y + minimum.y) * .5f - 12 * scale});
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, {2, 2});
    ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0,0,0,0));
    if (ImGui::Button("...##componentActions", {28 * scale, 24 * scale}))
        ImGui::OpenPopup("Component actions");
    ImGui::SetItemTooltip("Actions for %s", title);
    ImGui::PopStyleColor();
    ImGui::PopStyleVar();
    ImGui::SetCursorScreenPos(afterHeader);
    if (ImGui::BeginPopup("Component actions")) {
        if (const auto *key = InspectorClipboardKey(editor.name)) {
            if (ImGui::MenuItem("Copy component")) {
                doc.CopyComponent(key);
                state.status = doc.ClipboardComponent().empty() ? "No component data to copy."
                                                               : std::string("Copied ") + editor.name;
            }
            if (ImGui::MenuItem("Paste component", nullptr, false, doc.ClipboardComponent() == key))
                paste = true;
            ImGui::Separator();
        }
        if (ImGui::MenuItem("Remove component")) {
            doc.BeginEdit();
            editor.remove(o);
            doc.CommitEdit();
            if (!doc.ValidationError().empty())
                state.status = doc.ValidationError();
            open = false;
        }
        ImGui::EndPopup();
    }
    ImGui::PopID();
    return open && editor.has(o);
}

} // namespace

void DrawInspectorPanel(EditorDocument &doc, EditorPanelState &state, EditorRequests *requests) {
    DrawInspectorWithTools(doc, state, requests, {});
}

void DrawInspectorWithTools(EditorDocument &doc, EditorPanelState &state, EditorRequests *requests,
                            const std::function<void()> &tools) {
    if (!state.showInspector)
        return;
    if (!BeginEditorPanel("Inspector", &state.showInspector, state)) {
        ImGui::End();
        return;
    }
    doc.PruneSelection();
    if (doc.Selection().size() < 2 || state.mode != EditorMode::Edit) {
        if (!state.selectionEdit.targets.empty()) state.selectionEdit = {};
        if (!state.axisDraft.targets.empty()) state.axisDraft = {};
    }
    const bool selectionChanged = state.inspectorOwner != doc.Selected() || state.inspectorScene != doc.Path();
    if (selectionChanged)
        state.componentFilter[0] = 0;
    if (selectionChanged || doc.Selection().size() != 1 || state.mode != EditorMode::Edit) {
        state.inspectorTask.clear();
        state.inspectorOwner = doc.Selected();
        state.inspectorScene = doc.Path();
    }
    state.revealScriptFields = false;
    if (state.mode == EditorMode::Edit && state.worldControls &&
        (state.showRoadSpline || state.showLakeBrush)) {
        state.worldControls();
        ImGui::End();
        return;
    }
    if (state.mode == EditorMode::Edit && requests) {
        auto resume = [&](bool road) {
            const auto label = road ? std::string("Review road draft") : "Review " + state.session.waterLabel + " draft";
            if (ImGui::Button(label.c_str(), {-1, 0}))
                RequestEditorCreation(state, *requests, road ? "open.road" : "open.water");
        };
        if (state.session.roadDirty) resume(true);
        if (state.session.waterDirty) resume(false);
    }
    DrawLiveScriptTargets(doc, state);
    auto liveScripts = SelectedLiveScripts(doc, state);
    if (state.mode == EditorMode::Edit && doc.Selection().size() > 1) {
        const InspectorRows rows;
        const auto *land = doc.SelectedObject();
        if (state.landscapeControls && LandscapeScope::Tile(land) && LandscapeScope::Partner(doc, land->id)) {
            state.landscapeControls(*land);
            // A pair is still a normal editable selection. Its transforms
            // should not displace the tools that actually cross the seam.
            if (!InspectorDisclosure("Transform both tiles", false)) {
                ImGui::End();
                return;
            }
        }
        auto &batch = state.selectionEdit;
        if (batch.targets != doc.Selection() || batch.generation != doc.Generation()) {
            batch = {};
            batch.targets = doc.Selection();
            batch.generation = doc.Generation();
        }
        DrawSelectionFields(doc, state);
        ImGui::Separator();
        if (InspectorDisclosure("Move as a group", false, ImGui::GetID("Move hierarchy roots"))) {
            ImGui::TextWrapped("Selected children follow their parent. Only the top level of each selection moves.");
            EditorDesign::Toggle("World axes", &batch.world);
            EditorDesign::Toggle("Individual origins", &batch.individual);
            auto vector = [](const char *title, glm::vec3 &vector, float speed) {
                const InspectorFieldLabel label(title);
                EditorDesign::FieldFrame field;
                ImGui::DragFloat3(label, &vector.x, speed);
            };
            vector("Move by (m)", batch.translation, .05f);
            vector("Rotate by (degrees)", batch.angles, 1.f);
            vector("Scale multiplier", batch.scale, .01f);
            const bool unsupported = !batch.individual && !batch.world;
            if (unsupported) ImGui::TextWrapped("Choose World axes to rotate around one shared centre.");
            ImGui::BeginDisabled(unsupported);
            if (ImGui::Button("Apply transform delta", {-1, 0})) {
                batch.error.clear();
                if (!doc.BatchTransform(batch.translation, glm::quat(glm::radians(batch.angles)), batch.scale,
                                        batch.error, batch.individual, batch.world))
                    state.status = batch.error;
            }
            ImGui::EndDisabled();
        }
        if (InspectorDisclosure("Change parent")) {
            ImGui::TextWrapped("Move the selection in the hierarchy and keep its world pose.");
            ImGui::SetNextItemWidth(-1);
            if (ImGui::BeginCombo("##selectionParent", "Choose parent")) {
                SceneObjectId destination{};
                bool change = ImGui::Selectable("None");
                for (const auto &parent : doc.GetScene().Objects()) {
                    if (doc.IsSelected(parent.id)) continue;
                    const auto id = std::to_string(parent.id);
                    if (ImGui::Selectable((parent.name + "  #" + id + "###parent" + id).c_str())) {
                        destination = parent.id;
                        change = true;
                    }
                }
                ImGui::EndCombo();
                if (change) {
                    batch.error.clear();
                    if (!doc.ReparentSelection(destination, batch.error)) state.status = batch.error;
                }
            }
        }
        if (InspectorDisclosure("Advanced batch properties")) {
            auto common = ObjectProperties(*doc.SelectedObject());
            std::set<std::string> mixed;
            for (auto id : doc.Selection()) {
                auto properties = ObjectProperties(*doc.GetScene().Find(id));
                for (auto it = common.begin(); it != common.end();) {
                    auto found = properties.find(it->first);
                    if (found == properties.end())
                        it = common.erase(it);
                    else {
                        if (found->second != it->second)
                            mixed.insert(it->first);
                        ++it;
                    }
                }
            }
            ImGui::TextWrapped("Common authored fields: mixed values change only after Apply. Values "
                               "use normal record notation.");
            if (InspectorFieldLabel label("Common property");
                ImGui::BeginCombo(label, batch.property.empty() ? "Choose field" : batch.property.c_str())) {
                for (const auto &[key, v] : common) {
                    if (key == "_name" || key == "parent" || key.rfind("prefab", 0) == 0) continue;
                    if (ImGui::Selectable((key + (mixed.count(key) ? " (mixed)" : "")).c_str(),
                                          batch.property == key)) {
                        batch.property = key;
                        CopyToBuffer(mixed.count(key) ? "" : v, batch.value, sizeof batch.value);
                        batch.error.clear();
                    }
                }
                ImGui::EndCombo();
            }
            if (common.count(batch.property)) {
                ImGui::InputText(InspectorFieldLabel("New value"), batch.value, sizeof batch.value);
                if (ImGui::Button("Apply field")) {
                    batch.error.clear();
                    if (!doc.BatchProperties({{batch.property, batch.value}}, batch.error))
                        state.status = batch.error;
                }
            }
        }
        if (!batch.error.empty()) ImGui::TextWrapped("%s", batch.error.c_str());
        ImGui::End();
        return;
    }
    SceneObject *o = doc.SelectedObject();
    if (!o) {
        ImGui::Spacing();
        if (state.mode == EditorMode::Play) {
            ImGui::TextWrapped("Click an object in Scene or select it in the Hierarchy.");
            ImGui::Spacing();
            ImGui::TextWrapped("Keep Game open to see your changes. Click inside Game to play again.");
            ImGui::End();
            return;
        }
        ImGui::TextUnformatted("Nothing selected");
        ImGui::TextWrapped("Pick an object in the scene or hierarchy to edit it. Use Create to add one.");
        ImGui::Spacing();
        ImGui::BeginDisabled(state.mode != EditorMode::Edit);
        if (ImGui::Button("Scene settings"))
            state.showSceneSettings = true;
        ImGui::EndDisabled();
        ImGui::TextWrapped("Lighting, baked colour bounce, environment and local reflections");
        ImGui::End();
        return;
    }
    std::optional<InspectorReadOnlyScope> authoredLock;
    if (state.mode == EditorMode::Play) {
        if (liveScripts.empty())
            ImGui::TextWrapped("%s has no live fields. Scene properties are read-only during Play.", o->name.c_str());
        authoredLock.emplace(true);
    }
    if (liveScripts.empty()) {
        const auto selected = o->id;
        ObjectName(doc, *o);
        // A rejected name can restore the scene snapshot.
        o = doc.GetScene().Find(selected);
        if (!o) {
            authoredLock.reset();
            ImGui::End();
            return;
        }
        const float iconSize = ImGui::GetTextLineHeight();
        EditorVisuals::DrawIcon(ImGui::GetWindowDrawList(), ObjectIcon(*o), ImGui::GetCursorScreenPos(),
                                iconSize, ImGui::GetColorU32(EditorSecondaryAccent()));
        ImGui::Dummy({iconSize, iconSize});
        ImGui::SameLine();
        if (o->planet && !o->parent)
            ImGui::TextDisabled("Planet   %.3g km radius", o->planet->radius / 1000.);
        else ImGui::TextDisabled("%s", ObjectType(*o));
        if (const auto *parent = doc.GetScene().Find(o->parent)) {
            ImGui::SameLine();
            const auto &name = parent->name;
            const std::string label = "In " + (name.empty() ? std::string("unnamed object") : name) + "###selectParent";
            ImGui::PushStyleColor(ImGuiCol_Text, EditorVisuals::AccentColor());
            const bool goUp = EditorDesign::Row(label.c_str(), false, {-1, ImGui::GetTextLineHeight()});
            ImGui::PopStyleColor();
            if (goUp) {
                doc.Select(parent->id);
                state.revealHierarchyObject = parent->id;
                state.showHierarchy = true;
                authoredLock.reset();
                ImGui::End();
                return;
            }
            ImGui::SetItemTooltip("Select parent: %s", name.c_str());
        }
        if (state.inspectorTask.empty() && o->render && !o->landscape &&
            o->render->shape == SceneShape::Mesh && !o->render->meshAsset.empty()) {
            // The asset authoring panel is available after Stop, not during Play.
            const auto skeleton =
                state.resources ? state.resources->TryGetSkeletal(o->render->meshAsset) : nullptr;
            if (skeleton && !skeleton->skeleton.skinNodes.empty())
                ImGui::TextDisabled("Skinned model / %zu nodes", skeleton->skeleton.names.size());
            EditorPanelWidgets::NextActionOnRow("Inspect model");
            if (ImGui::SmallButton("Inspect model")) {
                state.browserSelection = o->render->meshAsset;
                state.selectAssetDetails = true;
                state.showAssetBrowser = true;
                state.revealModelStructure = true;
            }
            ImGui::SetItemTooltip(
                state.mode == EditorMode::Play
                    ? "Stop Play to inspect the authored model in Assets."
                    : "View the actual imported model and its skeleton in Assets. Model nodes are not scene children.");
        }
    }
    // Keep ordinary authoring ahead of specialist systems regardless of the
    // engine component registry's historical registration order.
    std::vector<const ComponentEditor *> attached;
    for (const auto &editor : ComponentEditorRegistry())
        if (editor.has(*o))
            attached.push_back(&editor);
    // A lamp/camera/speaker with a visible housing is first a lamp/camera/speaker.
    const auto priority = [](const ComponentEditor *editor) {
        const std::string name(editor->name);
        return name == "Landscape" ? -3
               : name == "Light" || name == "Audio emitter" || name == "Render camera" ||
                 name == "Runtime UI" || name == "Gravity region" ? -2
               : name == "Scripts" ? 0
               : name == "Render"          ? 1
               : name == "Body"            ? 2
               : name == "Character motor" ? 3
               : name == "Animation"       ? 4
                                           : 5;
    };
    std::stable_sort(attached.begin(), attached.end(),
                     [&](const auto *a, const auto *b) { return priority(a) < priority(b); });
    // Focus the existing card. The component registry is also the task inventory.
    if (!state.revealComponent.empty() ||
        std::none_of(attached.begin(), attached.end(), [&](auto *item) { return state.inspectorTask == item->name; }))
        state.inspectorTask.clear();
    const ComponentEditor *suggestedAddition = nullptr;
    const bool landTools = o->landscape && o->render && state.mode == EditorMode::Edit && state.landscapeControls &&
                           state.inspectorTask.empty() && state.assets && state.assets->Find(o->landscape->asset);
    // Keep authored coordinates immediately below the identity. A focused
    // specialist, a planet patch and Live Play have their own primary controls.
    if (state.inspectorTask.empty() && liveScripts.empty() && !landTools && !o->planet)
        PinnedTransform(doc, *o);
    if(state.mode==EditorMode::Edit && state.inspectorTask.empty() && !state.view2D){
        const SceneObject *root=nullptr;
        const auto *f=PlanetGeography::Find(doc.GetScene(),o->id,root);
        if(f && f->foundation) {
            auto &tool=state.session;
            ImGui::PushID(("base-"+std::to_string(o->id)).c_str());
            if(ImGui::TreeNode("Foundation")){
                auto &base = tool.selectedBase;
                // History can replace this exact ID while the disclosure stays open.
                if (ImGui::IsItemToggledOpen() || tool.baseObject != o->id || tool.baseRevision != f->revision) {
                    tool.baseObject = o->id;
                    tool.baseRevision = f->revision;
                    const auto degrees = AnchorDegrees(*f);
                    base.latitude = degrees.x;
                    base.longitude = degrees.y;
                    base.baseWidth = 2 * f->halfExtents.x;
                    base.baseDepth = 2 * f->halfExtents.z;
                    base.bearing = float(glm::degrees(f->frame.bearing));
                    base.levelBase = !f->nodes.empty();
                }
                ImGui::InputDouble(InspectorFieldLabel("Latitude (°)"), &base.latitude, 0, 0, "%.5f");
                ImGui::InputDouble(InspectorFieldLabel("Longitude (°)"), &base.longitude, 0, 0, "%.5f");
                ImGui::BeginDisabled(tool.roadDirty || tool.waterDirty);
                FoundationFields(tool,root->id,o->id);
                ImGui::EndDisabled();
                ImGui::TreePop();
            }
            ImGui::PopID();
        }
    }
    if (state.mode == EditorMode::Edit && !state.view2D && state.inspectorTask.empty() &&
        (o->planet || (o->landscape && o->landscape->planet))) {
        auto &tool = state.session;
        const bool placing = tool.active == EditorToolSession::PlanetStamp && tool.stampOwner == o->id;
        const bool base = o->planet && tool.active == EditorToolSession::PlanetBase && tool.stampOwner == o->id;
        const InspectorRows planetRows;
        ImGui::BeginDisabled(tool.roadDirty || tool.waterDirty);
        if (base) {
            ImGui::SeparatorText("Foundation");
            FoundationFields(tool, o->id);
            ImGui::TextWrapped("Click the ground to place. Esc cancels.");
            if (EditorDesign::ActionButton("Cancel placement", EditorDesign::Tone::Quiet, {-1,0}))
                tool.active = EditorToolSession::Select;
        } else if (placing) {
            if (EditorDesign::ActionButton("Finish sculpting", EditorDesign::Tone::Primary, {-1,0}))
                tool.BeginSurface(EditorToolSession::Select, o->id);
        } else {
            const bool planet = o->planet && requests;
            const float width = ImGui::GetContentRegionAvail().x;
            const bool columns = planet && width >= 17.f * ImGui::GetFontSize();
            const float cell = columns ? (width - ImGui::GetStyle().ItemSpacing.x)*.5f : width;
            using Shape = WorldDraft::Shape;
            // Keep the original IDs for keyboard activation and automation.
            auto action = [&](const char *id, const char *caption, Shape shape, const char *hint) {
                const bool clicked = WorldDraft::ShapeButton(caption, shape, false, cell, id);
                ImGui::SetItemTooltip("%s", hint);
                return clicked;
            };
            ImGui::SeparatorText("Shape the world");
            if (action("Sculpt across planet","Terrain",Shape::Terrain,"Sculpt, smooth, paint or excavate."))
                tool.BeginSurface(EditorToolSession::PlanetStamp, o->id);
            if (planet) {
                for (bool road : {true,false}) {
                    if (columns && road) ImGui::SameLine();
                    if (action(road ? "Draw road" : "Draw water", road ? "Road" : "Water",
                               road ? Shape::Road : Shape::Coast, road ? "Draw a road or junction." : "Draw a lake or river.") &&
                        RequestEditorCreation(state,*requests,road ? "open.road" : "open.water")) {
                        tool.active=road ? EditorToolSession::Route : EditorToolSession::Body;
                        state.showSceneView=true;
                    }
                }
                if (columns) ImGui::SameLine();
                if (action("Place a foundation","Foundation",Shape::Foundation,"Place a level building base."))
                    tool.BeginSurface(EditorToolSession::PlanetBase, o->id);
            }
        }
        if (o->planet && requests && !placing && !base) {
            ImGui::SeparatorText("Travel");
            const auto &geo = o->planet->geography;
            if (geo && !geo->Features().empty()) {
                ImGui::SetNextItemWidth(-1);
                if (ImGui::BeginCombo("##places", "Visit a place", ImGuiComboFlags_HeightLarge)) {
                    for (const auto &[id,feature] : geo->Features()) {
                        const auto *object=doc.GetScene().Find(id);
                        if (!object) continue;
                        ImGui::PushID(std::to_string(id).c_str());
                        const auto pos=AnchorDegrees(*feature);
                        char location[80];
                        std::snprintf(location,sizeof location,"%.3f°%c   %.3f°%c",
                                      std::abs(pos.x),pos.x<0?'S':'N',std::abs(pos.y),pos.y<0?'W':'E');
                        if (ImGui::MenuItem(object->name.c_str(),feature->ocean?"Ocean":location)) {
                            tool.visitPlanet=o->id;
                            tool.visitFeature=id;
                            tool.active=EditorToolSession::Select;
                        }
                        ImGui::SetItemTooltip("%s  (#%llu)",object->name.c_str(),static_cast<unsigned long long>(id));
                        ImGui::PopID();
                    }
                    ImGui::EndCombo();
                }
            }
            if (ImGui::TreeNode("Go to a place","Coordinates")) {
                ImGui::InputDouble(InspectorFieldLabel("Latitude (°)"), &tool.site.latitude, 0, 0, "%.5f");
                ImGui::InputDouble(InspectorFieldLabel("Longitude (°)"), &tool.site.longitude, 0, 0, "%.5f");
                if (EditorDesign::ActionButton("View ground", EditorDesign::Tone::Primary, {-1,0})) {
                    tool.visitPlanet=o->id;
                    tool.visitFeature=0;
                    tool.active=EditorToolSession::Select;
                }
                if (ImGui::TreeNode("Building foundation")) {
                    FoundationFields(tool,o->id);
                    ImGui::TreePop();
                }
                ImGui::TreePop();
            }
        }
        ImGui::EndDisabled();
        if ((placing || base) && !tool.surfaceError.empty())
            ImGui::TextWrapped("%s",tool.surfaceError.c_str());
        if (placing) {
            const std::string title = std::string("Brush    ") + tool.SurfaceBrush();
            if (EditorDesign::Disclosure(title.c_str(), false, ImGui::GetID("Planet brushes"))) {
                const int previous = tool.stampLayer;
                const bool pair = ImGui::GetContentRegionAvail().x >= ImGui::GetFontSize()*16;
                const float width = pair ? (ImGui::GetContentRegionAvail().x-ImGui::GetStyle().ItemSpacing.x)*.5f : -1;
                auto brush = [&](const char *label, int value, bool second=false) {
                    if (pair && second) ImGui::SameLine();
                    const bool selected = value<0 ? previous==value : value>=4 ? previous>=4 : previous>=0 && previous<4;
                    if (EditorDesign::Row(label,selected,{width,0}) && !selected) tool.stampLayer=value;
                };
                brush("Raise",-1); brush("Lower",-4,true);
                brush("Flatten",-3); brush("Smooth",-2,true);
                brush("Excavate",-5); brush("Fill rock",-6,true);
                brush("Paint globe",5); brush("Paint terrain",1,true);
                if (previous != tool.stampLayer) {
                    tool.stampTextureLayer = -1;
                    tool.surfaceError.clear();
                }
            }
            if (tool.stampLayer <= -5) {
                ImGui::InputDouble(InspectorFieldLabel("Radius (m)"), &tool.volumeRadius, .25, 1, "%.2f");
                ImGui::InputDouble(InspectorFieldLabel("Depth (m)"), &tool.volumeDepth, .25, 1, "%.2f");
                ImGui::TextWrapped("Drag a level cut or fill. Depth is measured from the first point. Use zero at the surface, positive below or negative to tunnel into a hillside.");
            } else ImGui::InputDouble(InspectorFieldLabel("Radius (m)", "Radius", 6), &tool.stampRadius, 0, 0, "%.2f m");
            if (tool.stampLayer == -2) {
                ImGui::TextWrapped("Drag to soften globe relief. Local sculpt offsets stay intact.");
            } else if (tool.stampLayer == -3) {
                ImGui::TextWrapped("Drag from the height you want to keep. Level ground follows the planet.");
            } else if (tool.stampLayer == -1 || tool.stampLayer == -4) {
                ImGui::InputDouble(InspectorFieldLabel("Height change (m)", "Height change", 6), &tool.stampHeight, 0, 0, "%.2f m");
                tool.stampHeight=std::max(0.,tool.stampHeight);
            } else if (tool.stampLayer >= 0) {
                const bool globe = tool.stampLayer >= 4;
                int layer = tool.stampLayer % 4;
                ImGui::Combo(InspectorFieldLabel("Layer"), &layer, "1\0" "2\0" "3\0" "4\0");
                if (tool.stampLayer%4 != layer) tool.stampTextureLayer=-1;
                tool.stampLayer = layer + (globe ? 4 : 0);
                if (globe && state.assets) {
                    const auto *planet = o->planet ? o : doc.GetScene().Find(o->landscape->planet);
                    const bool pending = tool.stampTextureLayer == layer;
                    const auto id = pending ? tool.stampTexture :
                        planet && planet->planet ? planet->planet->paintTextures[layer] : std::string{};
                    const auto *current = state.assets->Find(id);
                    const char *name = current ? current->relativePath.c_str() :
                        !id.empty() ? "Missing texture" : pending ? "Colour only" : "Keep existing";
                    if (InspectorFieldLabel label("Layer texture"); ImGui::BeginCombo(label,name)) {
                        if (ImGui::Selectable("Keep existing",!pending)) tool.stampTextureLayer=-1;
                        if (ImGui::Selectable("Colour only",pending && id.empty())) {
                            tool.stampTexture.clear();
                            tool.stampTextureLayer=layer;
                        }
                        for (const auto &[key,asset] : state.assets->Records()) {
                            if (asset.type!=AssetType::Texture || asset.missing) continue;
                            const auto caption = asset.relativePath+"###globe-"+key;
                            if (ImGui::Selectable(caption.c_str(),id==key)) {
                                tool.stampTexture=key;
                                tool.stampTextureLayer=layer;
                            }
                        }
                        ImGui::EndCombo();
                    }
                    ImGui::TextWrapped("%s", pending ? "This texture change affects layer use across the planet." :
                                       "Paint inside the brush. Textures repeat every 4 m.");
                }
                else ImGui::TextWrapped("Paint on attached terrain only. Keep the circle inside its outer edges.");
            }
            ImGui::TextWrapped("Release to apply each stroke. Esc cancels the current drag or finishes sculpting.");
        }
    }
    if (!state.inspectorTask.empty()) {
        const bool back = ImGui::IsWindowFocused(ImGuiFocusedFlags_ChildWindows) &&
                          !ImGui::GetIO().WantTextInput && !ImGui::IsAnyItemActive() &&
                          !ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopup) &&
                          ImGui::IsKeyPressed(ImGuiKey_Escape, false);
        if (ImGui::Button("All properties") || back) state.inspectorTask.clear();
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Esc returns to all properties after editing a field.");
    } else if (!landTools && !attached.empty() && liveScripts.empty()) {
        const bool movement = state.mode == EditorMode::Edit && o->characterMotor && !o->scripts.empty();
        auto focus = [&](const char *name) {
            state.revealComponent = name;
            if (state.mode == EditorMode::Edit) {
                state.inspectorTask = name;
                state.revealScriptFields = state.inspectorTask == "Scripts";
            }
        };
        if (movement) {
            if (EditorDesign::ActionButton("Movement")) focus("Scripts");
            ImGui::SetItemTooltip("Open this character's script settings. The starter script controls movement and camera.");
            EditorPanelWidgets::NextActionOnRow("Find settings...     ");
        }
        if (const auto *picked = FindSettings(*o, state, attached)) {
            if (picked->has(*o)) focus(picked->name);
            else suggestedAddition = picked;
        }
    }
    const bool task = !state.inspectorTask.empty();
    const float addHeight = liveScripts.empty() ? ImGui::GetFontSize() + 16.f + ImGui::GetStyle().ItemSpacing.y : 0;
    if (selectionChanged || (!liveScripts.empty() && !state.playFieldSelection) || state.revealScriptFields)
        ImGui::SetNextWindowScroll({-1, 0});
    ImGui::BeginChild("Inspector component properties", {0, -addHeight});
    const InspectorRows rows;
    if (state.mode == EditorMode::Play && state.runtime) {
        authoredLock.reset();
        DrawLiveScriptFields(doc, state, liveScripts);
        // A rejected copy transaction can restore the document snapshot.
        o = doc.SelectedObject();
        if (!o) {
            ImGui::EndChild();
            ImGui::End();
            return;
        }
        DrawRuntimeRenderPreview(doc, o->id, state);
        DrawSelectedAIShortcuts(*o, state);
        if (ImGui::CollapsingHeader("Ownership & readiness")) {
            DrawRuntimeEntity(*state.runtime, o->id, &state);
            if (ImGui::SmallButton("Open Runtime Inspector")) {
                state.runtimeInspectEntity = o->id;
                state.showRuntimeInspector = true;
            }
        }
        authoredLock.emplace(true);
        if (!liveScripts.empty())
            PinnedTransform(doc, *o);
    }
    bool paste = false;
    if (state.mode == EditorMode::Edit) {
        if (tools) tools();
        if (!task) DrawSelectedAIShortcuts(*o, state);
        if (requests) {
            const SceneObject *owner=nullptr;
            DrawInspectorTasks(*o, state, *requests, PlanetGeography::Find(doc.GetScene(),o->id,owner)!=nullptr);
        }
        if (landTools) {
            // Keep source editing in the terrain owner. Object-level properties
            // remain available without placing the brush under the card stack.
            state.landscapeControls(*o);
            if (state.revealComponent == "Landscape") state.revealComponent.clear();
            if (!state.revealComponent.empty()) ImGui::SetNextItemOpen(true);
            if (!InspectorDisclosure("Advanced landscape properties")) {
                ImGui::EndChild();
                DrawAddComponentMenu(doc, *o, state);
                ImGui::End();
                return;
            }
            if (InspectorDisclosure("Landscape transform", false)) PinnedTransform(doc, *o);
            if (ImGui::Button("Inspect terrain mesh")) {
                state.browserSelection = o->render->meshAsset;
                state.selectAssetDetails = state.showAssetBrowser = state.revealModelStructure = true;
            }
        }
    }
    const auto drawScriptStarter = [&] {
        EditorDesign::Surface scriptCard(EditorDesign::Tone::Flat, {3, 2});
        ImGui::PushFont(EditorVisuals::HeadingFont());
        EditorVisuals::IconText(EditorVisuals::Icon::Script, "Scripts");
        ImGui::PopFont();
        ImGui::TextWrapped("Add behaviour to this object with JudasJS.");
        const auto owner = o->id;
        DrawEditorScriptWorkflow(doc, *o, state);
        o = doc.GetScene().Find(owner); // An AI starter may append scene objects.
    };
    // A landscape's primary workflow is editing its source, not attaching a
    // script. Keep the optional script starter available below its components.
    const bool landscape = bool(o->landscape);
    const bool inlineFilter = (landTools || !liveScripts.empty()) && !attached.empty();
    if (inlineFilter) {
        ImGui::SetNextItemWidth(-1);
        ImGui::InputTextWithHint("##filterCards", "Find a component...", state.componentFilter,
                                 sizeof(state.componentFilter), ImGuiInputTextFlags_EscapeClearsAll);
    }
    bool anyVisible = false;
    for (const auto *entry : attached) {
        const auto &editor = *entry;
        if (task && state.inspectorTask != editor.name) continue;
        if (inlineFilter && !ComponentMatches(editor, *o, state.componentFilter)) continue;
        anyVisible = true;
        ImGui::Separator();
        EditorDesign::Surface card(EditorDesign::Tone::Flat, {3, 2});
        const auto ownerId = o->id;
        const bool primary = entry == attached.front() && !landscape && state.mode == EditorMode::Edit &&
            (priority(entry) < 0 || (std::strcmp(editor.name, "Render") == 0 && !o->characterMotor &&
                                     o->render->shape != SceneShape::Sprite) ||
             (std::strcmp(editor.name, "Body") == 0 && !o->characterMotor));
        const bool expanded = ComponentHeader(doc, editor, *o, state, paste, primary);
        // Rejected removals can restore the scene from an undo snapshot.
        o = doc.GetScene().Find(ownerId);
        if (expanded) {
            editor.draw(doc, *o, state);
            if (std::string(editor.name) == "Scripts" && editor.has(*o) &&
                InspectorDisclosure("Add another script")) {
                const auto owner = o->id;
                if (ImGui::Button("Add empty slot", {-1, 0})) {
                    uint64_t id = 1;
                    for (const auto &slot : o->scripts)
                        id = std::max(id, slot.id + 1);
                    doc.BeginEdit();
                    o->scripts.push_back({id, "", true, "{}"});
                    doc.CommitEdit();
                    o = doc.GetScene().Find(owner);
                }
                DrawEditorScriptWorkflow(doc, *o, state);
                o = doc.GetScene().Find(owner);
            }
        }
    }
    if (inlineFilter && !anyVisible) ImGui::TextWrapped("No matching component on this object.");
    if (!task && o->scripts.empty() && InspectorDisclosure("Add behaviour", false))
        drawScriptStarter();
    if (requests && state.mode == EditorMode::Edit && !landscape)
        DrawGravityHelp(*o, state, *requests);
    authoredLock.reset();
    ImGui::Spacing();
    if (InspectorDisclosure("Advanced object tools")) {
        {
            InspectorReadOnlyScope advancedLock(state.mode != EditorMode::Edit);
            if (ImGui::CollapsingHeader("Object settings")) {
                ImGui::TextDisabled("Object ID: %llu", static_cast<unsigned long long>(o->id));
                Checkbox(doc, "Entity render visible", o->renderVisible);
                if (!o->prefabRoot) {
                    const auto *parent = doc.GetScene().Find(o->parent);
                    ImGui::TextWrapped("Parent (local transform)");
                    ImGui::SetNextItemWidth(-1);
                    ImGui::PushOverrideID(ImGui::GetID("Parent (local transform)"));
                    if (ImGui::BeginCombo("", parent ? parent->name.c_str() : "None")) {
                        if (ImGui::Selectable("None", !o->parent)) {
                            doc.BeginEdit();
                            o->parent = 0;
                            doc.CommitEdit();
                        }
                        for (const auto &candidate : doc.GetScene().Objects())
                            if (candidate.id != o->id &&
                                ImGui::Selectable(candidate.name.c_str(), candidate.id == o->parent)) {
                                const auto old = o->parent;
                                doc.BeginEdit();
                                o->parent = candidate.id;
                                std::string error;
                                if (!ValidateHierarchy(doc.GetScene(), error)) {
                                    o->parent = old;
                                    state.status = error;
                                }
                                doc.CommitEdit();
                            }
                        ImGui::EndCombo();
                    }
                    ImGui::PopID();
                }
                if (state.project) {
                    const auto &c = state.project->Settings().classification;
                    DrawCategoryMask(doc, "Tags", o->tags, c.tags, false);
                    if (state.runtime)
                        ImGui::Text("Runtime entities matching these tags: %zu",
                                    state.runtime->QueryEntities(o->tags).size());
                    DrawCategoryLayer(doc, "Render layer", o->renderLayer, c.render);
                }
            }
            if (state.mode == EditorMode::Edit && state.project && state.assets &&
                ImGui::TreeNode("Prefab tools")) {
                if (ImGui::Button("Create prefab from hierarchy")) {
                    Scene source;
                    std::string error;
                    if (CreatePrefab(doc.GetScene(), o->id, source, error)) {
                        auto path = std::filesystem::path(state.project->AssetsDir()) / "prefabs" /
                                    ("prefab-" + MintAssetId() + ".judasprefab");
                        std::filesystem::create_directories(path.parent_path());
                        if (SaveSceneToFile(source, path.string(), error)) {
                            auto *db = const_cast<AssetDatabase *>(state.assets);
                            AssetRecord record;
                            if (db->Track(path.string(), record, error))
                                state.status = "Created prefab asset " + record.id;
                        }
                    }
                    if (!error.empty())
                        state.status = error;
                }
                ImGui::TreePop();
            }
            if (state.mode == EditorMode::Edit && doc.SelectedObject() &&
                ImGui::CollapsingHeader("Component clipboard")) {
                static int component = 0;
                const char *names[] = {"render", "body",     "animation", "socket",  "motor",
                                       "audio",  "particle", "joint",     "ragdoll", "scripts"};
                ImGui::TextWrapped("Component clipboard");
                ImGui::SetNextItemWidth(-1);
                // Keep the original control identity while its visible label moves
                // above the full-width selector in the narrow inspector rail.
                ImGui::PushOverrideID(ImGui::GetID("Component clipboard"));
                ImGui::Combo("", &component, names, 10);
                ImGui::PopID();
                if (ImGui::Button("Copy component"))
                    doc.CopyComponent(names[component]);
                ImGui::SameLine();
                if (ImGui::Button("Paste to selection"))
                    paste = true;
            }
            ImGui::Separator();
        }
        if (o->prefabRoot && ImGui::CollapsingHeader("Prefab instance")) {
            const auto *root = doc.GetScene().Find(o->prefabRoot);
            ImGui::Text("Prefab member %llu / instance %llu", (unsigned long long)o->prefabSource,
                        (unsigned long long)o->prefabRoot);
            if (root)
                ImGui::TextWrapped("Source asset: %s", root->prefabAsset.c_str());
            ImGui::Text("Property overrides: %zu", o->prefabOverrides.size());
            if (state.mode == EditorMode::Edit && state.assets) {
                std::string revert;
                for (const auto &pair : o->prefabOverrides) {
                    ImGui::PushID(pair.first.c_str());
                    ImGui::TextWrapped("%s = %s", pair.first.c_str(), pair.second.c_str());
                    if (ImGui::SmallButton("Revert property"))
                        revert = pair.first;
                    ImGui::PopID();
                }
                if (!revert.empty()) {
                    doc.BeginEdit();
                    std::string error;
                    if (!RevertPrefabProperty(doc.GetScene(), o->id, revert, *state.assets, error))
                        state.status = error;
                    doc.CommitEdit(false);
                    o = doc.SelectedObject();
                    root = doc.GetScene().Find(o->prefabRoot);
                }
                if (root && o->id == o->prefabRoot &&
                    ImGui::Button("Apply this hierarchy to prefab source")) {
                    const auto id = o->id;
                    doc.BeginEdit();
                    std::string error;
                    if (!ApplyPrefabSource(doc.GetScene(), id, *state.assets, error))
                        state.status = error;
                    else
                        state.status = "Saved prefab source; non-overridden instances refreshed";
                    doc.CommitEdit(false);
                    o = doc.SelectedObject();
                    root = doc.GetScene().Find(o->prefabRoot);
                }
                if (ImGui::Button("Reload prefab sources")) {
                    Scene resolved;
                    std::string error;
                    doc.BeginEdit();
                    if (ResolvePrefabs(doc.GetScene(), state.assets, resolved, error)) {
                        doc.GetScene() = std::move(resolved);
                        state.status = "Reloaded prefab sources";
                    } else
                        state.status = error;
                    doc.CommitEdit(false);
                    o = doc.SelectedObject();
                    root = doc.GetScene().Find(o->prefabRoot);
                }
            }
            if (state.mode == EditorMode::Play && state.runtime && root && o->id == o->prefabRoot) {
                if (ImGui::Button("Spawn independent prefab")) {
                    std::string error;
                    auto placement = o->transform;
                    placement.position += glm::vec3(0, 2, 3);
                    const auto id = state.runtime->SpawnPrefab(root->prefabAsset, placement, error);
                    state.lastPrefabSpawn = id;
                    state.status = id ? "Spawned root " + std::to_string(id) : error;
                }
                if (state.lastPrefabSpawn && ImGui::Button("Destroy last spawned hierarchy")) {
                    std::string error;
                    state.status = state.runtime->DestroyHierarchy(state.lastPrefabSpawn, error)
                                       ? "Destroyed spawned hierarchy"
                                       : error;
                    state.lastPrefabSpawn = 0;
                }
            }
        }
        if (state.mode == EditorMode::Play && state.runtime) {
            // Milestone 29: the runtime entity behind the selected object.
            if (ImGui::CollapsingHeader("Runtime diagnostics")) {
                const EntityRecord *e = state.runtime->FindEntity(o->id);
                if (!e) {
                    ImGui::TextDisabled("Not a persistent entity (static content or no body).");
                } else {
                    ImGui::Text("Persistent id: %llu (%s)", static_cast<unsigned long long>(e->id),
                                e->authored ? "authored" : "runtime-created");
                    ImGui::Text("Lifecycle: %s", LifecycleName(e->lifecycle));
                    ImGui::Text("Fidelity: %s%s", FidelityName(e->fidelity),
                                e->forcedFidelity ? " (forced)" : "");
                    ImGui::Text("Managed by policy: %s | reduced form: %s", e->managed ? "yes" : "no",
                                e->requiresFull ? "none (Full-only)" : "coarse/dormant");
                    if (e->fidelity == SimulationFidelity::Coarse) {
                        ImGui::Text("Coarse motion: %s | coarse steps: %llu",
                                    e->coarseMotion == CoarseMotion::Settled ? "settled" : "inertial",
                                    static_cast<unsigned long long>(e->coarseStepsSimulated));
                    }
                    ImGui::Text("Reconstructions: %u", e->reconstructions);
                    EntityPhysicalState live;
                    if (state.runtime->GetEntityState(e->id, live)) {
                        ImGui::Text("Position: %.3f %.3f %.3f", live.position.x, live.position.y,
                                    live.position.z);
                        ImGui::Text("Velocity: %.3f %.3f %.3f", live.linearVelocity.x, live.linearVelocity.y,
                                    live.linearVelocity.z);
                    }
                    if (e->lifecycle != EntityLifecycle::Destroyed) {
                        ImGui::TextDisabled("Debug override:");
                        std::string error;
                        if (ImGui::SmallButton("Force Full"))
                            state.runtime->ForceEntityFidelity(e->id, SimulationFidelity::Full, &error);
                        ImGui::SameLine();
                        if (ImGui::SmallButton("Force Coarse"))
                            state.runtime->ForceEntityFidelity(e->id, SimulationFidelity::Coarse, &error);
                        ImGui::SameLine();
                        if (ImGui::SmallButton("Force Dormant"))
                            state.runtime->ForceEntityFidelity(e->id, SimulationFidelity::Dormant, &error);
                        ImGui::SameLine();
                        if (ImGui::SmallButton("Clear"))
                            state.runtime->ForceEntityFidelity(e->id, std::nullopt, &error);
                        if (!error.empty())
                            state.status = error;
                    }
                }
            }
            ImGui::Separator();
        }
    } // Advanced object tools
    ImGui::EndChild();
    if (liveScripts.empty()) {
        InspectorReadOnlyScope addLock(state.mode != EditorMode::Edit);
        if (auto *selected = doc.SelectedObject())
            DrawAddComponentMenu(doc, *selected, state);
    }
    if (suggestedAddition) AddComponent(doc, state, *suggestedAddition);
    // Pasting replaces the scene snapshot. Finish drawing all borrowed objects first.
    if (paste && state.mode == EditorMode::Edit) {
        std::string error;
        state.status = doc.PasteComponent(error) ? "Component pasted. Save the scene to keep it." : error;
    }
    ImGui::End();
}
