#include "EditorPlanetView.h"
#include "EditorContext.h"
#include "EditorDocument.h"
#include "EditorPanels.h"
#include "EditorSceneViewport.h"
#include "PlanetConstruction.h"
#include "imgui_internal.h"
#include <algorithm>
#include <vector>

namespace EditorPlanetView {
namespace {
void GoTo(EditorContext &context, uint64_t id) {
    context.document.Select(id);
    auto &ui = context.panels;
    ui.revealHierarchyObject = id;
    ui.showRoadSpline = ui.showLakeBrush = false;
    ui.session.active = EditorToolSession::Select;
    ui.session.stampPath.clear();
    context.requests.focusSelection = true;
}

void MarkPlaces(EditorContext &context, const EditorSceneViewport &view, const SceneObject &owner, bool &owns) {
    const auto &p = *owner.planet;
    if (!p.geography || !view.camera.InOrbit()) return;
    const auto &scene = context.document.GetScene();
    const auto area = context.panels.workspace.viewport;
    const auto vp = view.camera.ProjectionMatrix(area.size.x / area.size.y) * view.camera.ViewMatrix();
    const auto origin = scene.Settings().worldOrigin;
    const auto eye = origin - p.center + glm::dvec3(view.camera.Position());
    const float scale = ImGui::GetIO().FontGlobalScale;
    struct Place {
        glm::vec2 pin;
        const SceneObject *target;
        bool road;
        unsigned neighbours = 0;
    };
    // Collapse nearby pins at this zoom. The Places menu still lists
    // every individual site, including those on the far hemisphere.
    std::vector<Place> places;
    for (auto &[id, site] : p.geography->Features()) {
        if (site->ocean) continue;
        const auto point = site->Position(p, origin);
        const auto radial = glm::dvec3(point) + (origin - p.center);
        if (glm::dot(radial, eye - radial) <= 0) continue;
        const auto clip = vp * glm::vec4(point, 1);
        if (clip.w <= 0) continue;
        const auto uv = glm::vec2(.5f) + glm::vec2(.5f,-.5f) * glm::vec2(clip) / clip.w;
        const auto px = area.size * uv;
        if (px.x < 6 || px.y < 60*scale || px.x > area.size.x-6 || px.y > area.size.y-50*scale) continue;
        const auto *object = scene.Find(id);
        if (!object) continue;
        auto pin = area.position + px;
        auto place = std::find_if(places.begin(), places.end(), [=](const Place &v) {
            return glm::distance(pin, v.pin) < 35*scale;
        });
        if (place == places.end()) {
            if (places.size() < 16) places.push_back({pin,object,!site->mesh.empty()});
        } else {
            ++place->neighbours;
            if (!place->road && !site->mesh.empty()) {
                place->target = object;
                place->road = true;
                place->pin = pin;
            }
        }
    }
    auto *draw = ImGui::GetWindowDrawList();
    std::vector<ImRect> occupied;
    for (const auto &place : places) {
        const auto label = place.target->name + (place.neighbours ? "  +" + std::to_string(place.neighbours) : "");
        const float width = std::min(176*scale, ImGui::CalcTextSize(label.c_str()).x + 18*scale);
        const float height = ImGui::GetFrameHeight();
        const float x = place.pin.x + (place.pin.x - area.position.x + width + 18*scale < area.size.x ?
                                       12*scale : -12*scale-width);
        const float y = place.pin.y-height*.5f;
        ImRect box{x,y,x+width,y+height};
        if (x < area.position.x || std::any_of(occupied.begin(),occupied.end(),
                [&](const auto &other){ return box.Overlaps(other); })) continue;
        occupied.push_back(box);
        const ImVec2 point{place.pin.x,place.pin.y};
        draw->AddCircleFilled(point,6*scale,IM_COL32(12,32,36,235));
        draw->AddCircleFilled(point,4*scale,IM_COL32(113,246,214,255));
        ImGui::PushID(std::to_string(place.target->id).c_str());
        ImGui::SetCursorScreenPos(box.Min);
        if (ImGui::InvisibleButton("Visit", box.GetSize())) GoTo(context, place.target->id);
        const bool over = ImGui::IsItemHovered();
        if (over) ImGui::SetTooltip("Visit %s",place.target->name.c_str());
        owns |= (over && !ImGui::GetIO().MouseWheel) || ImGui::IsItemActive();
        draw->AddRectFilled(box.Min, box.Max, over ? IM_COL32(21,89,86,255) : IM_COL32(10,30,36,220),6*scale);
        ImGui::RenderTextEllipsis(draw, {x+9*scale,y+ImGui::GetStyle().FramePadding.y},box.Max,
                                  box.Max.x-6*scale,box.Max.x-6*scale,label.c_str(),nullptr,nullptr);
        ImGui::PopID();
    }
}
}

void Draw(EditorContext &context, EditorSceneViewport &view, const SceneObject &owner, bool &owns) {
    auto &ui = context.panels;
    const auto &tool = ui.session;
    const auto &p = *owner.planet;
    const auto &scene = context.document.GetScene();
    const auto width = ui.workspace.viewport.size.x;
    const float scale = ImGui::GetIO().FontGlobalScale;
    const auto watch = [&] {
        owns |= ImGui::IsMouseHoveringRect(ImGui::GetItemRectMin(), ImGui::GetItemRectMax()) || ImGui::IsItemActive();
    };
    if (width < 270*scale) return;
    const bool orbit = view.camera.InOrbit();
    const bool pending = tool.roadDirty || tool.waterDirty || !tool.stampPath.empty();
    ImGui::SameLine();
    if (ImGui::Button(orbit ? "Focus ground" : "View planet")) {
        if (!orbit) view.FrameWorld(context, owner);
        else {
            const auto origin = scene.Settings().worldOrigin;
            PlanetFrame site;
            std::string error;
            if (PlanetConstruction::Pick(p,origin+glm::dvec3(view.camera.Position()),
                                         view.camera.Forward(),site,error))
                view.VisitGround(context,owner,site.axis);
            else ui.status = error;
        }
    }
    watch();
    ImGui::SetItemTooltip("%s",orbit ? "Focus the centre, or double-click a place on the globe." :
                                      "Show the whole planet. Right-drag to orbit.");
    if (p.geography && width >= 510*scale) {
        ImGui::SameLine();
        ImGui::BeginDisabled(pending);
        if (ImGui::Button("Places")) ImGui::OpenPopup("Planet places");
        watch();
        if (ImGui::BeginPopup("Planet places")) {
            for (const auto &[id,site] : p.geography->Features()) {
                const auto *object = scene.Find(id);
                if (!object || site->ocean) continue;
                ImGui::PushID(std::to_string(id).c_str());
                if (ImGui::MenuItem(object->name.c_str())) GoTo(context,id);
                ImGui::PopID();
            }
            ImGui::EndPopup();
        }
        ImGui::EndDisabled();
    }
    if (!pending) MarkPlaces(context,view,owner,owns);
}
}
