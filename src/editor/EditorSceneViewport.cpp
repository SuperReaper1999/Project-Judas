#include "PlanetStamp.h"
#include "PlanetExcavation.h"
#include "PlanetConstruction.h"
#include "EditorPlanetView.h"
#include "../lighting/ShadowSystem.h"
#include "EditorPlaySession.h"
#include "InteractivePlay.h"
#include "EditorSceneViewport.h"
#include "WorldDraftControls.h"
#include "EditorAssetPreview.h"
#include "EditorContext.h"
#include "EditorCreationMenu.h"
#include "EditorDocument.h"
#include "EditorPanels.h"
#include "EditorPrimitiveAssets.h"
#include "EditorSceneGeometry.h"
#include "EngineHost.h"
#include "PerformanceProfiler.h"
#include "Prefab.h"
#include "Project.h"
#include "Ragdoll.h"
#include "RuntimeWorld.h"
#include "SceneSerialization.h"
#include "TerrainV2Editor.h"
#include "TilemapEditor.h"
#include "WorldCoordinates.h"
#include "WorldPresentation.h"
#include "WorldDebugView.h"
#include "WorldStreaming.h"
#include "imgui.h"
#include "imgui_internal.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>
#include <iterator>
#include <memory>
#include <string>
#include <unordered_set>
#include <vector>
using EditorSceneGeometry::BuildSelectionLines;
using EditorSceneGeometry::PickRadius;

namespace fs = std::filesystem;
EditorSceneViewport::EditorSceneViewport() = default;
EditorSceneViewport::~EditorSceneViewport() = default;
void EditorSceneViewport::ViewportRay(EditorContext &context, int x, int y, glm::vec3 &origin,
                                      glm::vec3 &direction) const {
    const auto &view = context.panels.workspace.viewport;
    camera.PixelRay(x - static_cast<int>(view.position.x), y - static_cast<int>(view.position.y),
                    std::max(1, static_cast<int>(view.size.x)), std::max(1, static_cast<int>(view.size.y)),
                    origin, direction);
}

const SceneObject *EditorSceneViewport::PlanetOwner(const EditorContext &context) const {
    if (context.panels.view2D || context.phase != EditorPanelPhase::Edit) return nullptr;
    const auto &doc = context.document;
    const auto &scene = doc.GetScene();
    const auto *selected = scene.Find(doc.Selected());
    const SceneObject *found = nullptr;
    bool several = false;
    for (const auto &owner : scene.Objects()) {
        if (!owner.planet) continue;
        if (found) several = true;
        found = &owner;
        if (selected && (owner.id == selected->id ||
                         (selected->landscape && selected->landscape->planet == owner.id) ||
                         PlanetGeography::Find(*owner.planet, selected->id))) return found;
    }
    return several ? nullptr : found;
}

void EditorSceneViewport::FrameWorld(EditorContext &context, const SceneObject &owner) {
    const auto &p = *owner.planet;
    const auto centre = p.center - context.document.GetScene().Settings().worldOrigin;
    const auto &box = context.panels.workspace.viewport;
    CancelCameraNavigation(context);
    beforeOverview.reset();
    camera.SetGlobe(centre, p.radius, PlanetSurface(p).MaximumHeight());
    auto target = glm::dvec3(camera.Focus());
    if (glm::distance(target, centre) < .5 * p.radius) target = camera.Position();
    camera.FrameGlobe(target, box.size.y > 0 ? box.size.x / box.size.y : 1.f);
    context.panels.cameraFocus = camera.Focus();
}

bool EditorSceneViewport::VisitGround(EditorContext &context, const SceneObject &owner, glm::dvec3 axis) {
    const auto &p = *owner.planet;
    const auto origin = context.document.GetScene().Settings().worldOrigin;
    const PlanetSurface surface(p);
    const auto point = surface.Point(axis) - origin;
    if (glm::length(point) > 65536) {
        context.panels.status = "Move the scene origin nearer this site for precise ground editing.";
        return false;
    }
    CancelCameraNavigation(context);
    beforeOverview.reset();
    camera.SetGlobe(p.center - origin, p.radius, surface.MaximumHeight());
    camera.FocusGround(point, std::min(64., p.radius * .04));
    context.panels.cameraFocus = camera.Focus();
    return true;
}

void EditorSceneViewport::PickAtPixel(EditorContext &context, int x, int y, const EditorPickPresentation *live) {
    glm::vec3 origin, direction;
    ViewportRay(context, x, y, origin, direction);
    std::string error;
    auto hit = picker.Pick(context.document.GetScene(), origin, direction, &context.host.Assets(),
                           &context.host.Resources(), &error, nullptr, live);
    if (ImGui::GetIO().KeyAlt && error.empty()) {
        const auto hits = picker.PickAll(context.document.GetScene(), origin, direction,
                                         &context.host.Assets(), &context.host.Resources(), &error, live);
        for (std::size_t i = 0; i < hits.size(); ++i)
            if (hits[i].id == context.document.Selected()) {
                hit = hits[(i + 1) % hits.size()];
                break;
            }
    }
    if (!error.empty()) {
        context.panels.status = "Selection failed: " + error;
        return;
    }
    // The generated globe is not an authored mesh. Retain nearby roads,
    // patches and buildings, but never select through to the far hemisphere.
    if (!live && !context.panels.view2D && !ImGui::GetIO().KeyAlt) {
        const auto &world = context.document.GetScene();
        const auto eye = world.Settings().worldOrigin + glm::dvec3(origin);
        const SceneObject *owner = nullptr;
        glm::dvec3 axis{};
        for (const auto &o : world.Objects()) {
            if (!o.planet) continue;
            PlanetFrame frame;
            std::string why;
            if (!PlanetConstruction::Pick(*o.planet, eye, glm::dvec3(direction), frame, why)) continue;
            const double range = glm::length(frame.Origin(*o.planet, eye));
            if (range + (hit.visual ? 4. : .25) < hit.distance) {
                hit = {o.id, float(range), true};
                owner = &o;
                axis = frame.axis;
            }
        }
        if (owner && !ImGui::GetIO().KeyCtrl && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left))
            VisitGround(context, *owner, axis);
    }
    context.document.Select(hit.id, ImGui::GetIO().KeyCtrl);
    if (hit.id && context.document.IsSelected(hit.id)) {
        context.panels.showHierarchy = true;
        context.panels.revealHierarchyObject = hit.id;
    }
}

void EditorSceneViewport::UpdateGizmo(EditorContext &context, bool allowInteraction) {
    gizmoLines.Clear();
    SceneObject *selected = context.document.SelectedObject();
    if (!selected || context.document.SelectionHasPlanetAnchor()) {
        if (drag.Active()) {
            drag = GizmoDrag{};
            context.document.CancelEdit();
        }
        hoverAxis = GizmoAxis::None;
        return;
    }
    const auto pointer = ImGui::GetIO().MousePos;
    const int mx = static_cast<int>(pointer.x), my = static_cast<int>(pointer.y);
    glm::vec3 rayOrigin, rayDirection;
    ViewportRay(context, mx, my, rayOrigin, rayDirection);
    Scene flattened;
    std::string error;
    if (!FlattenHierarchy(context.document.GetScene(), flattened, error))
        return;
    auto presented = flattened.Find(selected->id)->transform;
    if (context.document.Selection().size() > 1) {
        presented.position = {0, 0, 0};
        auto roots = context.document.SelectionRoots();
        for (auto id : roots)
            presented.position += flattened.Find(id)->transform.position;
        presented.position /= float(roots.size());
    }
    const glm::vec3 origin = presented.position;
    // Handles keep a roughly constant on-screen size.
    gizmoHandleLength = camera.Is2D() ? camera.OrthographicHeight() * 0.14f
                                      : std::max(0.2f, glm::length(origin - camera.Position()) * 0.14f);
    const bool snap = context.panels.gizmoSnap || ImGui::GetIO().KeyCtrl;

    if (drag.Active()) {
        if (ImGui::IsKeyPressed(ImGuiKey_Escape)) {
            context.document.CancelEdit();
            drag = GizmoDrag{};
            return;
        }
        if (ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
            auto value = UpdateGizmoDrag(drag, rayOrigin, rayDirection, snap);
            Scene baseline;
            std::string error;
            if (FlattenHierarchy(context.document.EditBaseline(), baseline, error)) {
                auto delta = value.position - drag.startTransform.position;
                auto rotation = glm::normalize(value.rotation * glm::inverse(drag.startTransform.rotation));
                auto scale = value.scale / drag.startTransform.scale;
                auto candidate = context.document.EditBaseline();
                for (auto id : context.document.SelectionRoots()) {
                    auto t = baseline.Find(id)->transform;
                    t.position = (context.panels.gizmoIndividualOrigins
                                      ? t.position
                                      : drag.origin + rotation * ((t.position - drag.origin) * scale)) +
                                 delta;
                    t.rotation = glm::normalize(rotation * t.rotation);
                    t.scale *= scale;
                    glm::mat4 matrix = glm::translate(glm::mat4(1), t.position) * glm::mat4_cast(t.rotation) *
                                       glm::scale(glm::mat4(1), t.scale);
                    auto *o = candidate.Find(id);
                    if (o->parent) {
                        auto p = baseline.Find(o->parent)->transform;
                        matrix =
                            glm::inverse(glm::translate(glm::mat4(1), p.position) *
                                         glm::mat4_cast(p.rotation) * glm::scale(glm::mat4(1), p.scale)) *
                            matrix;
                    }
                    JointTransform local;
                    if (!DecomposeRigidPose(matrix, local, error))
                        break;
                    o->transform = {local.translation, local.rotation, local.scale};
                }
                if (error.empty())
                    context.document.GetScene() = std::move(candidate);
                else
                    context.panels.status = error;
            }
        } else {
            // Release: one undo step for the whole drag.
            context.document.CommitEdit();
            drag = GizmoDrag{};
        }
    } else if (allowInteraction) {
        hoverAxis = PickGizmoAxis(context.panels.gizmoMode, rayOrigin, rayDirection, origin,
                                  glm::normalize(presented.rotation), context.panels.gizmoSpace,
                                  gizmoHandleLength, gizmoHandleLength * 0.12f);
        if (hoverAxis != GizmoAxis::None && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
            GizmoDrag candidateDrag;
            if (BeginGizmoDrag(context.panels.gizmoMode, hoverAxis, rayOrigin, rayDirection, presented,
                               context.panels.gizmoSpace, gizmoHandleLength, candidateDrag)) {
                drag = candidateDrag;
                context.document.BeginEdit();
            }
        }
    } else {
        hoverAxis = GizmoAxis::None;
    }
    BuildGizmoLines(context.panels.gizmoMode, presented.position, glm::normalize(presented.rotation),
                    context.panels.gizmoSpace, gizmoHandleLength, drag.Active() ? drag.axis : hoverAxis,
                    gizmoLines);
}

void EditorSceneViewport::DrawEditOverlay(EditorContext &context, Renderer &renderer, const Scene &scene) {
    debugLines.Clear();
    BuildAuthoredDebugLines(scene, context.panels.debug, debugLines);
    if (context.panels.debug.navigation)
        debugLines.Append(context.panels.navigationPreview);
    debugLines.Append(context.panels.recipePreview);
    debugLines.Append(context.panels.deformablePreview);
    debugLines.Append(context.panels.collisionPreview);
    for (auto id : context.document.Selection())
        if (const SceneObject *selected = scene.Find(id); selected && !selected->planet)
            BuildSelectionLines(*selected, selected->transform, debugLines,
                                picker.SelectionBounds(*selected, context.assets, context.document.Selection().size() == 1));
    if (const auto *selected = scene.Find(context.document.Selected())) {
        const auto *owner = selected->socket ? scene.Find(selected->socket->target) : selected;
        if (owner && owner->render) {
            auto asset = context.host.Resources().TryGetSkeletal(owner->render->meshAsset);
            if (asset) {
                auto global = PoseGlobalMatrices(asset->skeleton, asset->skeleton.rest);
                auto t = owner->transform;
                auto model = glm::translate(glm::mat4(1), t.position) * glm::mat4_cast(t.rotation) *
                             glm::scale(glm::mat4(1), t.scale);
                for (auto &matrix : global) {
                    JointTransform joint;
                    std::string error;
                    if (DecomposeRigidPose(model * matrix, joint, error))
                        debugLines.Axes(joint.translation, joint.rotation, .18f);
                }
            }
        }
    }
    // M70 authored preview uses the same CPU resolver as runtime. It never
    // mutates imported poses, and all lines remain renderer-owned debug draws.
    if (const auto *o = scene.Find(context.document.Selected()); o && o->animation && o->render) {
        auto asset = context.host.Resources().TryGetSkeletal(o->render->meshAsset);
        if (asset) {
            auto root = o->transform;
            auto model = glm::translate(glm::mat4(1), root.position) * glm::mat4_cast(root.rotation) *
                         glm::scale(glm::mat4(1), root.scale);
            auto pose = asset->skeleton.rest;
            if (o->animation->fullBodyIK) {
                const auto &k = *o->animation->fullBodyIK;
                FullBodyIKMapping mapping;
                FullBodyIKResult result;
                std::vector<FullBodyIKTarget> targets;
                std::string error;
                if (PrepareFullBodyIK(asset->skeleton, k, mapping, error) &&
                    FullBodyIKTargetsToModel(k.targets, glm::dvec3(root.position), root.rotation, root.scale,
                                             targets, error) &&
                    SolveFullBodyIK(asset->skeleton, pose, mapping, targets, result, error)) {
                    pose = result.pose;
                    auto global = PoseGlobalMatrices(asset->skeleton, pose);
                    for (const auto &target : targets) {
                        auto chain = std::find_if(mapping.chains.begin(), mapping.chains.end(),
                                                  [&](const auto &c) { return c.id == target.chain; });
                        if (chain == mapping.chains.end())
                            continue;
                        JointTransform actual;
                        std::string diagnostic;
                        if (!DecomposeRigidPose(model * global[chain->end], actual, diagnostic))
                            continue;
                        auto desired = glm::vec3(model * glm::vec4(glm::vec3(target.position), 1));
                        auto point = actual.translation + actual.rotation * (actual.scale * target.offset);
                        debugLines.Axes(desired, root.rotation * target.orientation, .13f);
                        debugLines.Axes(point, actual.rotation * target.frame, .1f);
                        debugLines.Line(desired, point, {1, .3f, .1f});
                    }
                    auto reference = PoseGlobalMatrices(asset->skeleton, asset->skeleton.rest);
                    auto center = glm::vec3(
                        model *
                        glm::vec4(glm::vec3(reference[mapping.root][3]) + (k.rootMin + k.rootMax) * .5f, 1));
                    debugLines.Box(center, root.rotation, (k.rootMax - k.rootMin) * .5f * root.scale,
                                   {.2f, .8f, 1});
                    for (const auto &limit : k.limits) {
                        int joint = FindSkeletonJoint(asset->skeleton, limit.joint);
                        JointTransform frame;
                        std::string diagnostic;
                        if (joint >= 0 && DecomposeRigidPose(model * global[joint], frame, diagnostic))
                            debugLines.Axes(frame.translation, frame.rotation * limit.frame, .15f);
                    }
                }
            }
            if (o->ragdoll && o->ragdoll->physicalAnimation) {
                auto global = PoseGlobalMatrices(asset->skeleton, pose);
                for (const auto &region : o->ragdoll->physicalAnimation->regions)
                    if (region.enabled)
                        for (const auto &key : region.joints) {
                            int joint = FindSkeletonJoint(asset->skeleton, key);
                            if (joint >= 0) {
                                auto point = glm::vec3(model * global[joint][3]);
                                int parent = asset->skeleton.parents[joint];
                                if (parent >= 0)
                                    debugLines.Line(point, glm::vec3(model * global[parent][3]),
                                                    {1, .5f, .1f});
                            }
                        }
            }
        }
    }
    if (context.panels.skeletonFitPreview &&
        context.panels.skeletonFitGeneration == context.document.Generation()) {
        if (const auto *o = scene.Find(context.panels.skeletonFitOwner); o && o->render) {
            if (auto asset = context.host.Resources().TryGetSkeletal(o->render->meshAsset)) {
                auto global = PoseGlobalMatrices(asset->skeleton, asset->skeleton.rest);
                auto model = glm::translate(glm::mat4(1), o->transform.position) *
                             glm::mat4_cast(o->transform.rotation) *
                             glm::scale(glm::mat4(1), o->transform.scale);
                for (const auto &bone : context.panels.skeletonFitPreview->bones) {
                    int index = FindSkeletonJoint(asset->skeleton, bone.joint);
                    if (index < 0)
                        continue;
                    JointTransform joint;
                    std::string error;
                    if (!DecomposeRigidPose(model * global[size_t(index)], joint, error))
                        continue;
                    auto center = joint.translation + joint.rotation * (joint.scale * bone.offset);
                    auto orientation = glm::normalize(joint.rotation * bone.orientation);
                    if (bone.shape == RagdollShape::Capsule)
                        debugLines.Capsule(center, orientation, bone.radius*joint.scale.x, bone.halfExtents.y*joint.scale.x, {1, .5f, .1f});
                    else if (bone.shape == RagdollShape::Sphere)
                        debugLines.Sphere(center, bone.radius, {1, .5f, .1f});
                    else
                        debugLines.Box(center, orientation, bone.halfExtents * joint.scale, {1, .5f, .1f});
                }
            }
        }
    }
    renderer.DrawDebugLines(debugLines.Lines(), /*depthTest=*/true);
    renderer.DrawDebugLines(gizmoLines.Lines(), /*depthTest=*/false);
}

void EditorSceneViewport::CancelCameraNavigation(EditorContext &context) {
    gesture.Cancel();
    orbitPivot.reset();
    orbitGlobe = false;
    context.host.GetWindow().SetMouseCaptured(false);
}

void EditorSceneViewport::Navigate3D(EditorContext &context, EditorCameraGesture previous,
                                     int dx, int dy, float dt, bool fast, glm::vec3 movement,
                                     const EditorPickPresentation *live) {
    const bool look = gesture.Active() == EditorCameraGesture::Look;
    if (!look || previous != gesture.Active() || fast || glm::length(movement) > 0) {
        orbitPivot.reset();
        orbitGlobe = false;
    }
    // Resolve the gizmo centre once per press. Flying releases the pivot
    // until the next press, even after the movement keys are released.
    auto &doc = context.document;
    if (look && previous != gesture.Active() && !fast && glm::length(movement) == 0) {
        if (!live && camera.InOrbit()) {
            orbitGlobe = true;
        } else if (!live && PlanetOwner(context) &&
                   (doc.Selection().empty() || (doc.SelectedObject() && doc.SelectedObject()->planet) ||
                    context.panels.session.active == EditorToolSession::PlanetStamp)) {
            orbitPivot = camera.Focus();
        } else if (!doc.Selection().empty() && (!live || IsEditorPlaySource(doc, live->world))) {
            Scene flat;
            std::string error;
            if (live || FlattenHierarchy(doc.GetScene(), flat, error)) {
                const auto roots = doc.SelectionRoots();
                glm::vec3 centre(0);
                for (auto id : roots) {
                    const auto *object = live ? live->Object(id) : flat.Find(id);
                    if (!object)
                        return;
                    centre += live ? live->world.PresentedTransform(*object, live->alpha).position
                                   : object->transform.position;
                }
                if (!roots.empty())
                    orbitPivot = centre / float(roots.size());
            }
        }
    }
    if (orbitGlobe)
        camera.OrbitGlobe(dx, dy);
    else if (orbitPivot)
        camera.Orbit(*orbitPivot, dx, dy);
    else
        camera.UpdateLocal(dt, look, dx, dy, fast, movement);
}

void EditorSceneViewport::UpdateCameraNavigation(EditorContext &context,
                                                 const EditorCameraGestureInput &input, int mouseDeltaX,
                                                 int mouseDeltaY, float deltaSeconds, bool fast) {
    Window &window = context.host.GetWindow();
    const auto previous = gesture.Active();
    gesture.Update(input);
    const auto active = gesture.Active();
    const bool captured = active != EditorCameraGesture::None;
    if (window.IsMouseCaptured() != captured)
        window.SetMouseCaptured(captured);
    // Starting capture may warp the cursor. Consume only subsequent drag
    // samples so the initial press does not jump the view.
    if (active != previous)
        mouseDeltaX = mouseDeltaY = 0;
    if (active == EditorCameraGesture::Pan) {
        const auto height = std::max(1, int(context.panels.workspace.viewport.size.y));
        if (PlanetOwner(context)) camera.PanGlobe(mouseDeltaX, mouseDeltaY, height);
        else camera.Pan(mouseDeltaX, mouseDeltaY, height);
    }
    Navigate3D(context, previous, mouseDeltaX, mouseDeltaY, deltaSeconds, fast,
               {window.InputAxis("move_x"), window.InputAxis("move_z"), window.InputAxis("move_y")});
    // Keep the existing 8 m object-placement plane; the camera's separate
    // focus depth only determines the pan scale after framing a selection.
    context.panels.cameraFocus = camera.Is2D() ? camera.Focus() : camera.Position() + camera.Forward() * 8.0f;
}

// Inspector and Scene share a single draft. Observe the entire frame as one
// gesture, including numeric edits made before viewport input is processed.
void EditorSceneViewport::DrawWorldControls(EditorContext &context, TerrainV2Editor *terrain) {
    auto &ui = context.panels;
    auto &session = ui.session;
    const bool route = ui.showRoadSpline;
    const char *title = route ? "Roads" : lake.shape == LakeBrush::Draft::River ? "River" :
                        lake.shape == LakeBrush::Draft::Coastline ? (lake.geographic?"Ocean":"Coast") : "Pond";
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted(title);
    const auto space = ImGui::CalcTextSize("Back to selection").x + 2 * ImGui::GetStyle().FramePadding.x;
    if (ImGui::GetContentRegionAvail().x > space + ImGui::CalcTextSize(title).x + ImGui::GetStyle().ItemSpacing.x)
        ImGui::SameLine(ImGui::GetWindowContentRegionMax().x - space);
    if (ImGui::Button("Back to selection")) {
        ui.showRoadSpline = ui.showLakeBrush = false;
        session.active = EditorToolSession::Select;
        session.reviewPlay = false;
        return;
    }
    if (terrain && terrain->Pending()) {
        ImGui::TextWrapped("Update the landscape before editing roads or water. Your draft is kept.");
        if (ImGui::Button("Review landscape edits") && terrain->Review(context.document))
            ui.showRoadSpline = ui.showLakeBrush = false;
        session.active = EditorToolSession::Select;
        return;
    }
    if (session.reviewPlay && !session.roadDirty && !session.waterDirty) {
        ImGui::TextWrapped("Draft resolved. Play will check other pending edits.");
        if (ImGui::Button("Continue to Play")) {
            session.reviewPlay = false;
            context.requests.play = true;
        }
    }
    ImGui::Separator();
    const float footer = route ? WorldDraft::FooterHeight(road.gradeOnApply ? "Apply & grade" : road.layout ? "Apply junction" : "Apply road",
                                       session.roadDirty, road.landscape && road.layout <= 3 && road.points.size() >= 2) :
                                 WorldDraft::FooterHeight("Apply", session.waterDirty, false);
    const bool visible = ImGui::BeginChild(route ? "Road draft" : "Water draft", {0, -footer});
    const auto owner = ImGui::GetID("");
    // An applied recipe belongs to the scene. Scene Undo may swap its mesh
    // or bed while retaining the same object ID. Reload the actual owner,
    // never an unrelated selection. An unfinished draft keeps its own history.
    const auto generation = context.document.Generation();
    const bool refresh = generation != worldGeneration;
    const bool opening = ImGui::IsWindowAppearing();
    if (opening) worldOwnerMissing = false;
    if (refresh && !opening && !session.reviewPlay) {
        if (route && !session.roadDirty && road.object) {
            RoadSpline::Draft current;
            worldOwnerMissing = !RoadSpline::Load(current, context, road.object);
            if (!worldOwnerMissing) {
                current.landscape = road.landscape;
                current.gradeNeighbour = road.gradeNeighbour;
                road = std::move(current);
            }
            session.resetRoad = true;
        }
        if (!route && !session.waterDirty && lake.water) {
            std::string error;
            worldOwnerMissing = !LakeBrush::Load(lake, context, error, lake.water);
            session.resetWater = true;
        }
    }
    worldGeneration = generation;
    if (worldOwnerMissing) {
        session.active = EditorToolSession::Select;
        if (visible) ImGui::TextWrapped("This shape is no longer available. Use scene history to restore it or go back to selection.");
        ImGui::EndChild();
        return;
    }
    if (visible) {
        const InspectorRows rows;
        ImGui::PushItemWidth(-1);
        if (route) {
            if (ImGui::IsWindowAppearing() && !session.roadDirty && !session.reviewPlay) {
                RoadSpline::Draft selected;
                RoadSpline::Load(selected, context);
                road = std::move(selected);
                session.resetRoad = true;
            }
            beforeRoad = road;
            RoadSpline::Controls(road, context, terrain);
        } else {
            if (ImGui::IsWindowAppearing() && !session.waterDirty && !session.reviewPlay) {
                lake = {};
                const auto *selected = context.document.SelectedObject();
                if (selected && (selected->basicWater || selected->fluidVolume || selected->landscape || selected->planet)) {
                    std::string error;
                    if (!LakeBrush::Load(lake, context, error) && !selected->landscape && !selected->planet)
                        ui.status = error;
                }
                session.resetWater = true;
            }
            beforeWater = lake;
            LakeBrush::Controls(lake, context);
        }
        ImGui::PopItemWidth();
    }
    ImGui::EndChild();
    if (visible) {
        // Preserve control identity and draft ownership across the scroll boundary.
        ImGui::PushOverrideID(owner);
        if (route) RoadSpline::Footer(road, context, terrain);
        else LakeBrush::Footer(lake, context, terrain);
        ImGui::PopID();
        worldGeneration = context.document.Generation();
    }
}

void EditorSceneViewport::FrameEditMode(EditorContext &context, float deltaSeconds, TerrainV2Editor *terrain,
                                        TilemapEditor *tilemapEditor) {
    JUDAS_PROFILE_SCOPE("Editor viewport");
    Window &window = context.host.GetWindow();
    Renderer &renderer = context.host.GetRenderer();
    const ImGuiIO &io = ImGui::GetIO();
    const bool insideViewport = context.panels.workspace.viewport.Contains({io.MousePos.x, io.MousePos.y});
    const bool pointerAvailable =
        context.panels.sceneViewHovered;
    const bool keyboardAvailable =
        !io.WantTextInput && !ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopup);
    const bool escape = keyboardAvailable && ImGui::IsKeyPressed(ImGuiKey_Escape);

    if (camera.Is2D() != context.panels.view2D) {
        CancelCameraNavigation(context);
        camera.Set2D(context.panels.view2D);
    }
    const auto *globe = PlanetOwner(context);
    if (globe) {
        const auto *tiles = planetPreview.Cached(globe->id);
        const auto &p = *globe->planet;
        camera.SetGlobe(p.center - context.document.GetScene().Settings().worldOrigin, p.radius,
                        tiles ? tiles->surface.MaximumHeight() : PlanetSurface(p).MaximumHeight());
    } else camera.ClearGlobe();
    EditorCameraGestureInput navigation;
    navigation.focused = focused;
    navigation.canStart = insideViewport && pointerAvailable && keyboardAvailable && !drag.Active();
    navigation.cancel = !keyboardAvailable || io.WantTextInput || ImGui::IsKeyPressed(ImGuiKey_Escape);
    navigation.rightDown = !camera.Is2D() && io.MouseDown[ImGuiMouseButton_Right];
    navigation.middleDown = io.MouseDown[ImGuiMouseButton_Middle];
    navigation.leftDown = io.MouseDown[ImGuiMouseButton_Left];
    // Camera drags use physical Scene motion even when the game remaps look axes.
    const Uint8 *keys = SDL_GetKeyboardState(nullptr);
    const bool fast = io.KeyShift || keys[SDL_SCANCODE_LSHIFT] || keys[SDL_SCANCODE_RSHIFT];
    UpdateCameraNavigation(context, navigation, mouseDeltaX, mouseDeltaY, deltaSeconds, fast);
    if (EditorCameraCanDolly(navigation, gesture.Active(), true)) {
        if (globe && io.MouseWheel) {
            const auto &p = *globe->planet;
            const auto &rect = context.panels.workspace.viewport;
            const auto origin = context.document.GetScene().Settings().worldOrigin;
            glm::vec3 eye = camera.Position(), ray = camera.Forward();
            if (io.MouseWheel > 0)
                ViewportRay(context, int(io.MousePos.x), int(io.MousePos.y), eye, ray);
            PlanetFrame site;
            std::string why;
            if (PlanetConstruction::Pick(p, origin + glm::dvec3(eye), glm::dvec3(ray), site, why))
                camera.Approach(site.Origin(p, origin), io.MouseWheel, rect.size.x / rect.size.y);
            else if (io.MouseWheel < 0)
                FrameWorld(context, *globe);
            else context.panels.status = "Point at the planet to zoom in.";
        } else camera.Dolly(io.MouseWheel);
        context.panels.cameraFocus =
            camera.Is2D() ? camera.Focus() : camera.Position() + camera.Forward() * 8.0f;
    }

    // Gizmo first: a click on a handle is a drag, not a pick. The viewport
    // owns the mouse only when no panel does and no camera drag owns it.
    const bool sceneMouse = insideViewport && pointerAvailable &&
                                   gesture.Active() == EditorCameraGesture::None && !navigation.middleDown &&
                                   !navigation.rightDown;
    auto &session = context.panels.session;
    using Tool = EditorToolSession;
    const bool landing = EditorPlanetView::Landing(context,*this,globe,sceneMouse && !escape);
    const bool viewportOwnsMouse = sceneMouse && !landing;
    const bool placingBase = session.active == Tool::PlanetBase;
    if (placingBase)
        EditorPlanetView::PreviewBase(context,*this,globe,viewportOwnsMouse,escape || io.AppFocusLost);
    if (session.placeBase) {
        auto &doc=context.document;
        auto *target=doc.GetScene().Find(session.placeBase);
        auto &status=context.panels.status;
        const auto &base = session.foundation ? session.selectedBase : session.site;
        const auto *original = session.foundation && target && target->planet
            ? PlanetGeography::Find(*target->planet, session.foundation) : nullptr;
        if (!target || !target->planet || !base.ValidLocation())
            status="Choose a valid place on the planet first.";
        else if (session.foundation && (!original || session.baseObject != session.foundation ||
                                        session.baseRevision != original->revision))
            status="This foundation has changed. Check its current values before applying.";
        else if(!terrain || terrain->Guard(context.panels)){
            const auto lat=glm::radians(base.latitude),lon=glm::radians(base.longitude);
            PlanetFrame frame{{std::cos(lat)*std::sin(lon),std::sin(lat),std::cos(lat)*std::cos(lon)},0};
            frame.altitude=PlanetSurface(PlanetGeography::GroundOnly(*target->planet)).HeightAt(frame.axis);
            frame.bearing=glm::radians(double(base.bearing));
            if(PlanetConstruction::Foundation(context,session.placeBase,session.foundation,frame,
                    {base.baseWidth*.5f,.15f,base.baseDepth*.5f},base.levelBase,status)) {
                session.active=Tool::Select;
                if (!placingBase) {
                    session.visitPlanet=session.placeBase;
                    session.visitFeature=doc.Selected();
                }
                status="Foundation placed. Parent building parts to this base. Save the scene to keep it.";
            }
        }
        if (placingBase && session.active == Tool::PlanetBase) session.surfaceError = status;
        session.placeBase=0;
    }
    if (session.visitPlanet) {
        auto &doc=context.document;
        const auto &scene=doc.GetScene();
        const auto *target=scene.Find(session.visitPlanet);
        const auto id=session.visitFeature;
        if (target && target->planet && !session.roadDirty && !session.waterDirty) {
            const auto &p=*target->planet;
            const auto *feature=PlanetGeography::Find(p,id);
            auto &status=context.panels.status;
            if (id && !feature) status="This planet feature is no longer available.";
            else if (!feature && !session.site.ValidLocation())
                status="Use latitude −90 to 90 and longitude −180 to 180.";
            else {
                PlanetFrame frame;
                if (feature) frame = feature->frame;
                else {
                    const double lat = glm::radians(session.site.latitude), lon = glm::radians(session.site.longitude);
                    frame.axis = {std::cos(lat)*std::sin(lon), std::sin(lat), std::cos(lat)*std::cos(lon)};
                    frame.altitude = PlanetSurface(p).HeightAt(frame.axis);
                }
                PlanetConstruction::Space space(p,frame,scene.Settings().worldOrigin);
                const auto point=space.Point(feature?feature->local:glm::vec3(0));
                if (glm::length(point)>65536)status="Move the scene origin closer to this location for precise placement.";
                else {
                    CancelCameraNavigation(context);
                    beforeOverview.reset();
                    // On a tiny globe even a 64 m visit can leave the camera in orbit.
                    const double range = std::min(feature ? 34. : 64., p.radius * .125);
                    camera.SetSurfaceView(glm::mat3(space.rotation),point,float(range));
                    context.panels.cameraFocus=point;
                    if(feature)doc.Select(id);
                    status="Viewing the ground in its local frame. The scene has not moved.";
                }
            }
        }
        session.visitPlanet=session.visitFeature=0;
    }
    if (pointerAvailable && ImGui::IsMouseClicked(0)) session.asset = {};
    if (session.active == Tool::Route && !context.panels.showRoadSpline) session.active = Tool::Select;
    if (session.active == Tool::Body && !context.panels.showLakeBrush) session.active = Tool::Select;
    if (terrain && session.active != Tool::Brush) terrain->Deactivate();
    if (tilemapEditor && session.active != Tool::Tiles) tilemapEditor->painting = false;
    bool brushOwns = false;
    bool terrainTarget = false;
    if (terrain && terrain->Loaded()) {
        terrain->Prepare(renderer, context.panels);
        // A joined draft is centred between the owners. Keep the original
        // tile hit proxies for normal selection and use the draft for dabs.
        picker.SetDraftMesh(terrain->MeshId(), terrain->Paired() ? nullptr : terrain->Preview());
        Scene flat;
        std::string error;
        if (FlattenHierarchy(context.document.GetScene(), flat, error)) {
            glm::vec3 ro, rd;
            ViewportRay(context, int(io.MousePos.x), int(io.MousePos.y), ro, rd);
            terrainTarget = terrain->Editing() && terrain->Matches(context.document);
            const bool canSculpt = viewportOwnsMouse && terrainTarget && session.active == Tool::Brush;
            brushOwns = terrain->Stroke(flat, context.document.Selected(), ro, rd,
                                        canSculpt && ImGui::IsMouseClicked(ImGuiMouseButton_Left),
                                        canSculpt && io.MouseDown[ImGuiMouseButton_Left],
                                        escape,
                                        // Rebuilding a chunk is not focus loss. Stroke gates new dabs
                                        // while busy and keeps one undo snapshot until release.
                                        !io.AppFocusLost && (focused || canSculpt), context.panels.status);
        }
    }

    if (session.active == Tool::Brush && (!terrainTarget || !terrain->Editing())) {
        if (terrain) terrain->Deactivate();
        session.active = Tool::Select;
    }
    if (tilemapEditor && (tilemapEditor->painting || tilemapEditor->StrokeActive())) {
        glm::vec3 origin, direction;
        ViewportRay(context, int(io.MousePos.x), int(io.MousePos.y), origin, direction);
        brushOwns |= tilemapEditor->Stroke(
            context.document, context.host.Assets(), origin, direction, viewportOwnsMouse,
            ImGui::IsMouseClicked(ImGuiMouseButton_Left), ImGui::IsMouseClicked(ImGuiMouseButton_Right),
            io.MouseDown[ImGuiMouseButton_Left], io.MouseDown[ImGuiMouseButton_Right],
            escape, context.panels.status);
    }
    glm::vec3 roadOrigin, roadRay;
    const bool held = io.MouseDown[0] || io.WantTextInput;
    bool roadActive = false, lakeActive = false;
    if (!context.panels.showInspector) {
        context.panels.showRoadSpline = context.panels.showLakeBrush = false;
        if (session.active == Tool::Route || session.active == Tool::Body) session.active = Tool::Select;
    }
    if (session.active == Tool::Select) gizmoLines.Clear();
    if (context.panels.showRoadSpline || context.panels.showLakeBrush)
        ViewportRay(context, int(io.MousePos.x), int(io.MousePos.y), roadOrigin, roadRay);

    sketch.Clear();
    if (!context.panels.showRoadSpline) roadTargets.reset();
    // A previous Apply result no longer describes the edited shape. Expire
    // its matching footer too, without clearing a newer action's feedback.
    auto refreshFeedback = [&](const auto &before, auto &draft, bool changed) {
        if (changed && before.message == draft.message) draft.message.clear();
        if (!before.message.empty() && draft.message.empty() && context.panels.status == before.message)
            context.panels.status.clear();
    };
    auto drawLocal = [&](auto &draft, SceneObjectId id, bool active, auto run) {
        if (!draft.geographic) return run(gizmoLines,roadOrigin,roadRay);
        auto &scene=context.document.GetScene();
        auto *parent=scene.Find(id);
        if(!parent || !parent->planet) {draft.message="Restore the planet or discard this draft.";return active;}
        const auto &s=*parent->planet;
        if(!draft.frame && active && viewportOwnsMouse && !brushOwns && ImGui::IsMouseClicked(0))
            PlanetConstruction::Pick(s,scene.Settings().worldOrigin+glm::dvec3(roadOrigin),glm::dvec3(roadRay),draft.frame,draft.message);
        if constexpr (std::is_same_v<std::decay_t<decltype(draft)>,RoadSpline::Draft>)
            if(draft.frame && !draft.object && draft.points.empty())draft.frame.arcRadius=s.radius+draft.frame.altitude;
        if(!draft.frame) {
            if(escape)run(gizmoLines,roadOrigin,roadRay);
            return active;
        }
        const PlanetConstruction::Space space(s,draft.frame,scene.Settings().worldOrigin);
        glm::vec3 eye=roadOrigin,ray=roadRay;
        space.Ray(eye,ray);
        DebugLineList local;
        bool owns=run(local,eye,ray);
        space.Overlay(local,gizmoLines,sketch);
        return owns;
    };
    // A Discard click can close its Inspector before the viewport runs.
    // Consume that reset now, so a discarded draft cannot still block Play.
    if (!context.panels.showRoadSpline && session.resetRoad) {
        roadHistory.Clear();
        beforeRoad.reset();
        session.resetRoad = false;
    }
    if (!context.panels.showLakeBrush && session.resetWater) {
        lakeHistory.Clear();
        beforeWater.reset();
        session.resetWater = false;
    }
    if (context.panels.showRoadSpline) {
        if (session.active == Tool::Route) gizmoLines.Clear();
        const auto revision = roadHistory.revision;
        auto before = beforeRoad ? std::move(*beforeRoad) : road;
        beforeRoad.reset();
        before.dragging = false;
        before.dragSurface.reset();
        roadActive = drawLocal(road,road.landscape,session.active==Tool::Route,[&](auto &lines,auto eye,auto ray) {
            return RoadSpline::Tool(road,context,lines,viewportOwnsMouse && !brushOwns,eye,ray,terrain,sketch,roadTargets);
        });
        if (session.resetRoad || before.scene != road.scene) {
            roadHistory.Clear();
            session.resetRoad = false;
        } else {
            const auto inputs = [](const auto &d) {
                return std::tie(d.object, d.mesh, d.points, d.links, d.branch, d.loop, d.layout, d.landscape, d.gradeNeighbour, d.shoulder, d.clearance,
                                d.kind, d.width, d.walk, d.kerb, d.spacing, d.offset, d.asphalt,
                                d.paint, d.trim, d.model, d.prop, d.sections);
            };
            const bool changed = (!before.points.empty() || !road.points.empty()) && inputs(before) != inputs(road);
            refreshFeedback(before, road, changed);
            roadHistory.Observe(before, road, changed, held, escape || io.AppFocusLost);
            // Run the bounded deck query once on release, never per viewport frame.
            if (roadHistory.start) road.groundWarning.clear();
            else if (roadHistory.revision != revision) RoadSpline::CheckGround(road, context);
            if (changed && !escape) session.active = Tool::Route;
        }
        if (!context.panels.showRoadSpline && session.active == Tool::Route) session.active = Tool::Select;
    }
    if (context.panels.showLakeBrush) {
        if (session.active == Tool::Body) gizmoLines.Clear();
        auto before = beforeWater ? std::move(*beforeWater) : lake;
        beforeWater.reset();
        before.dragging = before.creatingPond = before.movingPond = false;
        const bool ocean=lake.geographic && lake.shape==LakeBrush::Draft::Coastline;
        lakeActive = !ocean && drawLocal(lake,lake.terrain,session.active==Tool::Body,[&](auto &lines,auto eye,auto ray) {
            return LakeBrush::Tool(lake,context,lines,viewportOwnsMouse && !brushOwns,eye,ray,terrain,sketch);
        });
        if (session.resetWater || before.scene != lake.scene || !before.terrain) {
            lakeHistory.Clear();
            session.resetWater = false;
        } else {
            const auto inputs = [](const auto &d) {
                return std::tie(d.points, d.shape, d.confluence, d.linked, d.mode, d.cell, d.edge, d.width, d.current,
                                d.terrain, d.second, d.level, d.depth, d.bank, d.shelf, d.runup, d.headwater, d.fall, d.windResponse);
            };
            const auto authored=[](const auto &d) {
                return !d.points.empty() || (d.geographic && d.shape==LakeBrush::Draft::Coastline);
            };
            const bool changed = (authored(before) || authored(lake)) && inputs(before) != inputs(lake);
            refreshFeedback(before, lake, changed);
            lakeHistory.Observe(before, lake, changed, held, escape || io.AppFocusLost);
            if (changed && !escape) session.active = Tool::Body;
        }
        if (!context.panels.showLakeBrush && session.active == Tool::Body) session.active = Tool::Select;
    }
    if (session.active == Tool::Route)
        roadHistory.Publish(session, road, EditorHistoryTarget::Road);
    else if (session.active == Tool::Body)
        lakeHistory.Publish(session, lake, EditorHistoryTarget::Water);
    else if (session.active == Tool::Brush && terrain) {
        terrain->DispatchHistory(context.panels);
    } else session.world = {};
    session.roadDirty = roadHistory.Dirty();
    session.waterDirty = lakeHistory.Dirty();
    const bool stamping = session.active == Tool::PlanetStamp;
    auto &path = session.stampPath;
    if (!stamping) path.clear();
    if (stamping) {
        const auto &doc = context.document;
        const auto &scene = doc.GetScene();
        const auto *selected = scene.Find(session.stampOwner);
        const auto *owner = selected && selected->landscape ? scene.Find(selected->landscape->planet) : selected;
        gizmoLines.Clear();
        if (escape || io.AppFocusLost || !context.panels.showInspector || context.panels.view2D ||
            doc.Selection().size() != 1 || doc.Selected() != session.stampOwner || !owner || !owner->planet ||
            context.phase != EditorPanelPhase::Edit) {
            if (!path.empty() && escape) context.panels.status = "Stroke cancelled. Scene unchanged.";
            session.active = Tool::Select;
            path.clear();
        } else if (viewportOwnsMouse && !ImGui::IsMouseDown(1)) {
            glm::vec3 ro, rd;
            ViewportRay(context, int(io.MousePos.x), int(io.MousePos.y), ro, rd);
            const auto &p = *owner->planet;
            const auto origin = scene.Settings().worldOrigin;
            PlanetFrame picked;
            std::string why;
            const bool hit=PlanetConstruction::Pick(p,origin+glm::dvec3(ro),glm::dvec3(rd),picked,why);
            const auto n=picked.axis;
            const bool volume=session.stampLayer<=-5;
            const double brushRadius=volume?session.volumeRadius:session.stampRadius;
            if (hit && brushRadius > 0 && brushRadius < p.radius) {
                const PlanetSurface surface(p);
                const auto x = glm::normalize(glm::cross(std::abs(n.y)<.8 ? glm::dvec3(0,1,0) : glm::dvec3(1,0,0),n));
                const auto y = glm::cross(n,x);
                glm::vec3 last{};
                for (int i=0; i<=48; ++i) {
                    const double a = i * 6.283185307179586 / 48;
                    const auto offset = x*std::cos(a) + y*std::sin(a);
                    const glm::vec3 point(surface.Point(n*p.radius + brushRadius*offset) - origin);
                    if (i) gizmoLines.Line(last,point,{1,.8f,.1f});
                    last=point;
                }
            }
            auto &message = context.panels.status;
            if (ImGui::IsMouseClicked(0) || !path.empty()) {
                session.surfaceError.clear();
                if (!hit || (terrain && (terrain->Pending() || terrain->Busy()))) {
                    path.clear();
                    session.surfaceError = message = !hit ? why : "Finish the local landscape edit first.";
                } else {
                    if (path.empty() || glm::length(path.back()-n)*p.radius > brushRadius*.025)
                        path.push_back(n);
                    if (path.size()>128) {
                        path.clear();
                        session.surfaceError = message = "Stroke cancelled. Use a shorter stroke.";
                    } else if (ImGui::IsMouseReleased(0)) {
                        if (volume ? PlanetStamp::Excavation(context,owner->id,path,brushRadius,session.volumeDepth,
                                                               session.stampLayer==-6,message)
                                   : PlanetStamp::Apply(context, owner->id, path.front(), brushRadius,
                                               session.stampLayer==-1 ? session.stampHeight :
                                               session.stampLayer==-4 ? -session.stampHeight : 1., message,
                                               path, session.stampLayer<0 ? -1 : session.stampLayer%4, session.stampLayer>=4,
                                               session.stampTextureLayer==session.stampLayer-4 ?
                                                   &session.stampTexture : nullptr, session.stampLayer == -2,
                                               session.stampLayer == -3)) {
                            message = "Planet surface updated. Save the scene.";
                        } else session.surfaceError = message;
                        path.clear();
                    } else if (!io.MouseDown[0]) path.clear();
                    else if (path.size()>1) {
                        const PlanetSurface surface(p);
                        for (size_t i=1; i<path.size(); ++i)
                            gizmoLines.Line(glm::vec3(surface.Point(path[i-1])-origin),
                                            glm::vec3(surface.Point(path[i])-origin),{1,.8f,.1f});
                    }
                }
            }
        } else if (!path.empty()) {
            path.clear();
            context.panels.status = "Planet stroke cancelled outside Scene.";
        }
    }
    if (stamping || placingBase || roadActive || lakeActive) {
        brushOwns = true;
        hoverAxis = GizmoAxis::None;
    } else if (session.active == Tool::Select || terrainTarget || (tilemapEditor && tilemapEditor->painting)) {
        if (session.active != Tool::Select) gizmoLines.Clear();
        hoverAxis = GizmoAxis::None;
    } else
        UpdateGizmo(context, viewportOwnsMouse && !brushOwns);
    if (viewportOwnsMouse && !brushOwns && !drag.Active() && hoverAxis == GizmoAxis::None &&
        ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
        const auto previous = context.document.Selected();
        PickAtPixel(context, static_cast<int>(io.MousePos.x), static_cast<int>(io.MousePos.y));
        if (previous != context.document.Selected())
            context.panels.showRoadSpline = context.panels.showLakeBrush = false;
    }

    // The Scene image accepts an actual ImGui drag-delivery. The viewport
    // owner applies the normal document operation after UI construction.
    if (pendingDropDelivered) {
        pendingDropDelivered = false;
        const AssetRecord *record = context.host.Assets().Find(pendingDropAsset);
        if (record && (record->type == AssetType::Mesh || record->type == AssetType::Texture)) {
            const int mx = static_cast<int>(pendingDropPosition.x),
                      my = static_cast<int>(pendingDropPosition.y);
            glm::vec3 rayOrigin, rayDirection;
            ViewportRay(context, mx, my, rayOrigin, rayDirection);
            glm::vec3 hit = context.panels.cameraFocus;
            RayPlaneIntersection(rayOrigin, rayDirection, context.panels.cameraFocus, -camera.Forward(), hit);
            std::string error;
            if (record->type == AssetType::Texture) {
                if (!CreateEditorSpriteFromImage(context.document, context.host.Assets(), pendingDropAsset,
                                                 hit, kInvalidSceneObjectId, error)) {
                    context.panels.status = error;
                } else
                    context.panels.status = "Placed sprite: " + record->relativePath;
            } else {
                CreateObjectOfKind(context.document, "mesh", hit, pendingDropAsset);
                context.panels.status = "Placed " + record->relativePath;
            }
        } else {
            context.panels.status = "Drop an image to create a sprite, or a mesh to create a model";
        }
        pendingDropAsset.clear();
    }

    Scene scene;
    std::string hierarchyError;
    if (!FlattenHierarchy(context.document.GetScene(), scene, hierarchyError)) {
        context.panels.status = hierarchyError;
        return;
    }

    const auto &viewport = context.panels.workspace.viewport;
    const int width = std::max(1, static_cast<int>(viewport.size.x));
    const int height = std::max(1, static_cast<int>(viewport.size.y));
    const float aspect = static_cast<float>(width) / static_cast<float>(height);
    // A raking light helps read low relief on the night hemisphere. Only
    // change the flattened editor preview, including its shadow passes.
    if (session.workLight && PlanetOwner(context)) {
        auto &light = scene.Settings();
        light.sunEnabled = true;
        light.sunDirection = glm::normalize(-camera.Forward() - camera.Right() * 1.3f);
        light.sunColor = {1,1,1};
        light.sunIntensity = 1.f;
        light.ambientColor = {.24f,.24f,.24f};
    }
    renderer.SetLighting(glm::normalize(scene.Settings().sunDirection),
                         scene.Settings().sunEnabled
                             ? scene.Settings().sunColor * scene.Settings().sunIntensity
                             : glm::vec3(0),
                         scene.Settings().ambientColor);
    const auto &appearance = scene.Settings();
    renderer.SetRectAreaLight(appearance.rectAreaLight ? &*appearance.rectAreaLight : nullptr);
    context.host.Resources().RequestEnvironment(appearance.environmentAsset);
    renderer.SetSceneAppearance(appearance.linearRendering, appearance.exposure,
                                context.host.Resources().TryGetEnvironment(appearance.environmentAsset),
                                appearance.environmentIntensity, appearance.environmentRotation,
                                appearance.environmentBackground, appearance.backgroundColor);
    renderer.SetDiffuseProbe(appearance.diffuseProbe);
    BindRoomProbes(renderer, &context.host.Resources(), appearance);
    RendererProfileScope editorCameraGPU(renderer, "Editor camera");
    // The authoring scene has its own render target and aspect ratio. Panels
    // never obscure or steal pixels from the scene's picking projection.
    std::string targetError;
    if (!renderer.ResizeRenderTarget(target, width, height, targetError, true) ||
        !renderer.BeginRenderTarget(target)) {
        context.panels.status = "Scene view unavailable: " + targetError;
        renderer.BeginFrame(window.Width(), window.Height());
        renderer.EndFrame();
        return;
    }
    renderer.SetCamera(camera.ViewMatrix(), camera.ProjectionMatrix(aspect));
    {
        const auto eye = scene.Settings().worldOrigin + glm::dvec3(glm::inverse(renderer.ViewMatrix())[3]);
        auto weather = SampleAuthoredWeather(scene, eye);
        if (weather.active)
            renderer.SetWeather(weather, eye, 1);
        else
            renderer.ClearWeather();
        renderer.SetWeatherShelter({});
    }

    if (context.panels.worldPreview && !context.project.Settings().worldManifest.empty()) {
        auto key = context.project.ProjectFile() + context.document.Path() +
                   std::to_string(context.panels.worldPreviewRevision);
        if (key != regionPreviewKey) {
            regionPreviewKey = key;
            regionPreview.clear();
            auto *asset = context.host.Assets().Find(context.project.Settings().worldManifest);
            WorldManifest manifest;
            std::string error;
            if (asset && LoadWorldManifest(asset->path, manifest, error)) {
                glm::dvec3 origin = scene.Settings().worldOrigin;
                glm::quat orientation{1, 0, 0, 0};
                for (auto &[_, r] : manifest.regions)
                    if (context.project.Resolve(r.scene) == context.document.Path()) {
                        origin = r.origin;
                        orientation = r.rotation;
                    }
                for (auto &[_, r] : manifest.regions) {
                    if (context.project.Resolve(r.scene) == context.document.Path())
                        continue;
                    PreparedWorldRegion prepared;
                    Scene flat;
                    if (!PrepareWorldRegion(r, context.project, context.host.Assets(), prepared, error) ||
                        !FlattenHierarchy(prepared.source, flat, error)) {
                        context.panels.status = "Preview: " + error;
                        continue;
                    }
                    auto rotation = glm::inverse(orientation) * r.rotation;
                    auto translation = glm::vec3(glm::inverse(glm::dquat(orientation)) * (r.origin - origin));
                    for (auto &o : flat.Objects()) {
                        o.transform.position = translation + rotation * o.transform.position;
                        o.transform.rotation = rotation * o.transform.rotation;
                    }
                    regionPreview.push_back(std::move(flat));
                }
            }
        }
    } else {
        regionPreview.clear();
        regionPreviewKey.clear();
    }
    // Replace only the baked mesh in each pass. Shadow cascades and the camera
    // share this scene, so drawing a draft must never clear authored visibility.
    if (terrain && terrain->Paired()) terrain->HidePair(scene);
    const std::string_view previewMesh = terrain && !terrain->Paired() && terrain->Loaded() && terrain->Preview()
        ? std::string_view(terrain->MeshId()) : std::string_view{};
    std::string planetError;
    planetPreview.Prepare(renderer, scene, context.host.Resources(), planetError);
    auto shadowScene=JudasLighting::AuthoredShadowScene(scene,context.host.Resources());
    for(const auto& region:regionPreview){
        auto snapshot=JudasLighting::AuthoredShadowScene(region,context.host.Resources());
        shadowScene.volatileContent|=snapshot.volatileContent;
        for(auto& caster:snapshot.casters)shadowScene.casters.push_back(std::move(caster));
    }
    JudasLighting::PrepareShadows(renderer,appearance,BuildAuthoredLights(scene),
        shadowScene,[&]{
            if(terrain)terrain->Draw(renderer,scene,context.host.Resources());
            planetPreview.DrawPrepared(renderer, scene, context.host.Resources());
            DrawAuthoredScene(renderer,scene,context.host.Resources(),false,previewMesh);
            for(auto& region:regionPreview)DrawAuthoredScene(renderer,region,context.host.Resources(),false);
        });
    if (terrain)
        terrain->Draw(renderer, scene, context.host.Resources());
    planetPreview.DrawPrepared(renderer, scene, context.host.Resources());
    planetPreview.DrawPaintedPatches(renderer, scene, context.host.Resources(), previewMesh, planetError);
    if (!planetError.empty()) context.panels.status = planetError;
    DrawAuthoredScene(renderer, scene, context.host.Resources(), false, previewMesh);
    for(auto& region:regionPreview)DrawAuthoredScene(renderer,region,context.host.Resources(),false);
    {
        if (camera.InOrbit() && context.project.Settings().basicWater)
            if (const auto *world = PlanetOwner(context))
                planetPreview.DrawSeaMap(renderer,scene,world->id,context.host.Jobs(),io.MouseWheel != 0);
        DrawAuthoredWaterSurfaces(renderer, scene, context.host.Resources(),context.project.Settings().basicWater);
        for (const auto &region : regionPreview)
            DrawAuthoredWaterSurfaces(renderer, region, context.host.Resources(),context.project.Settings().basicWater);
    }
    renderer.DrawWeather();
    DrawEditOverlay(context, renderer, scene);
    if (const auto* selected = scene.Find(context.document.Selected()); selected && selected->hairGroom) {
        const auto& groom = *selected->hairGroom;
        std::string groomError;
        if (groom.enabled && JudasHair::Validate(groom,groomError)) {
            JudasHair::Frame frame{selected->transform.position,selected->transform.rotation,selected->transform.scale};
            JudasHair::Guides guides;
            JudasHair::Seed(guides,groom,frame);
            DebugLineList preview;
            for (const auto& guide : guides.strands)
                preview.Line(guide.points.front(),guide.points[groom.segments],{1,.65f,.28f});
            for (const auto& capsule : groom.colliders) {
                const auto a=frame.position+frame.rotation*(capsule.start*frame.scale);
                const auto b=frame.position+frame.rotation*(capsule.end*frame.scale);
                const auto span=b-a;
                if(glm::length(span)>.0001f) {
                    const auto n=glm::normalize(span);
                    const auto orientation=n.y<-.99999f ? glm::quat(0,1,0,0):
                        glm::normalize(glm::quat(1+n.y,n.z,0,-n.x));
                    preview.Capsule((a+b)*.5f,orientation,capsule.radius,glm::length(span)*.5f,{.32f,.86f,.92f});
                } else preview.Sphere(a,capsule.radius,{.32f,.86f,.92f});
            }
            renderer.DrawDebugLines(preview.Lines(), false);
        }
    }

    if (terrain) {
        renderer.DrawDebugLines(terrain->Footprint().Lines(), true);
        renderer.DrawDebugLines(terrain->NeighbourPreview().Lines(), false);
    }
    if (tilemapEditor && tilemapEditor->painting)
        renderer.DrawDebugLines(tilemapEditor->overlay.Lines(), false);
    renderer.EndFrame();
    renderer.EndRenderTarget();
    renderer.ClearWeather();
    renderer.BeginFrame(window.Width(), window.Height());
    renderer.EndFrame();
}

void EditorSceneViewport::BeginObservation(glm::dvec3 authoredOrigin) {
    observedOrigin = authoredOrigin;
}

void EditorSceneViewport::SynchronizeObservationOrigin(EditorContext &context, glm::dvec3 origin) {
    if (!observedOrigin)
        BeginObservation(context.document.GetScene().Settings().worldOrigin);
    const auto delta = origin - *observedOrigin;
    if (delta != glm::dvec3(0)) {
        camera.ShiftOrigin(delta);
        if (orbitPivot) *orbitPivot = glm::vec3(glm::dvec3(*orbitPivot) - delta);
        context.panels.cameraFocus = glm::vec3(glm::dvec3(context.panels.cameraFocus) - delta);
    }
    observedOrigin = origin;
}

void EditorSceneViewport::EndObservation(EditorContext &context) {
    if (!observedOrigin)
        return;
    SynchronizeObservationOrigin(context, context.document.GetScene().Settings().worldOrigin);
    observedOrigin.reset();
}

// A live Scene camera is a read-only presentation of the same authoritative
// world. It never advances simulation, scripts, audio or save publication.
void EditorSceneViewport::RenderLive(EditorContext &context, const EditorPlaySession &session, float dt, bool primaryPresentation) {
    if (!session.world)
        return;
    SynchronizeObservationOrigin(context, session.world->Settings().worldOrigin);
    auto &renderer = context.host.GetRenderer();
    const auto size = renderer.RenderTargetSize(target);
    if (size.x < 1 || size.y < 1 ||
        (!primaryPresentation && !renderer.BeginRenderTarget(target)))
        return;
    const auto &io = ImGui::GetIO();
    auto *sceneWindow = ImGui::FindWindowByName("Scene###Judas.Scene");
    auto *navigationWindow = ImGui::GetCurrentContext()->NavWindow;
    EditorCameraGestureInput navigation;
    navigation.focused = !io.AppFocusLost && sceneWindow && navigationWindow &&
                         (navigationWindow == sceneWindow ||
                          ImGui::IsWindowChildOf(navigationWindow, sceneWindow, false, false));
    navigation.canStart =
        context.panels.sceneViewHovered && !io.WantTextInput && !ImGui::IsAnyItemActive() && !drag.Active();
    navigation.cancel = io.WantTextInput || ImGui::IsKeyPressed(ImGuiKey_Escape);
    navigation.rightDown = !camera.Is2D() && ImGui::IsMouseDown(ImGuiMouseButton_Right);
    navigation.middleDown = ImGui::IsMouseDown(ImGuiMouseButton_Middle);
    navigation.leftDown = ImGui::IsMouseDown(ImGuiMouseButton_Left);
    const auto previous = gesture.Active();
    gesture.Update(navigation);
    const auto active = gesture.Active();
    const int dx = active == previous ? int(io.MouseDelta.x) : 0;
    const int dy = active == previous ? int(io.MouseDelta.y) : 0;
    if (active == EditorCameraGesture::Pan)
        camera.Pan(dx, dy, size.y);
    glm::vec3 movement{0};
    if (navigation.focused && context.panels.sceneViewHovered && !io.WantTextInput) {
        movement = {float(ImGui::IsKeyDown(ImGuiKey_D)) - float(ImGui::IsKeyDown(ImGuiKey_A)),
                    float(ImGui::IsKeyDown(ImGuiKey_E)) - float(ImGui::IsKeyDown(ImGuiKey_Q)),
                    float(ImGui::IsKeyDown(ImGuiKey_W)) - float(ImGui::IsKeyDown(ImGuiKey_S))};
    }
    // Observe editor physical keys without unclaiming or rerouting gameplay.
    // A press begun over another panel cannot turn into navigation while held.
    const EditorPickPresentation live{*session.world, session.lastAlpha};
    Navigate3D(context, previous, dx, dy, dt, io.KeyShift, movement, &live);
    if (EditorCameraCanDolly(navigation, active, true))
        camera.Dolly(io.MouseWheel);
    const bool pick = context.phase != EditorPanelPhase::DebugStopped && context.panels.sceneViewHovered &&
                      context.panels.workspace.viewport.Contains({io.MousePos.x, io.MousePos.y}) &&
                      active == EditorCameraGesture::None && !navigation.middleDown && !navigation.rightDown &&
                      ImGui::IsMouseClicked(ImGuiMouseButton_Left);
    const bool source = (pick || !context.document.Selection().empty()) &&
                        IsEditorPlaySource(context.document, live.world);
    if (pick) {
        if (source)
            PickAtPixel(context, int(io.MousePos.x), int(io.MousePos.y), &live);
        else
            context.panels.status = "Scene selection is available in the scene you started Play from.";
    }
    RenderWorldFrame(renderer, size.x, size.y, *session.world, camera.ViewMatrix(),
                     camera.ProjectionMatrix(float(size.x) / size.y), camera.Position(), session.lastAlpha,
                     dt, primaryPresentation ? WorldRenderPurpose::ObserverFrame : WorldRenderPurpose::Observer,
                     primaryPresentation ? &target : nullptr);
    if (primaryPresentation && !renderer.BeginRenderTarget(target, true))
        return;
    if (context.panels.debug.AnyEnabled() || (source && !context.document.Selection().empty())) {
        debugLines.Clear();
        if (context.panels.debug.AnyEnabled())
            BuildWorldDebugLines(*session.world, session.lastAlpha, context.panels.debug, debugLines);
        if (source)
            for (auto id : context.document.Selection())
                if (const auto *object = live.Object(id); object && object->renderVisible &&
                    (!object->render || object->render->visible))
                    BuildSelectionLines(*object, live.world.PresentedTransform(*object, live.alpha), debugLines,
                        picker.SelectionBounds(*object, context.assets, context.document.Selection().size() == 1,
                                               live.world.AnimationSkin(id, live.alpha)));
        renderer.DrawDebugLines(debugLines.Lines());
    }
    renderer.EndRenderTarget();
}

void EditorSceneViewport::Destroy(Renderer &renderer) {
    if (target.IsValid())
        renderer.DestroyRenderTarget(target);
    target = {};
    planetPreview.Clear();
    regionPreview.clear();
}
