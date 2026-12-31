#include "EditorPlanetView.h"
#include "EditorContext.h"
#include "EditorCreationMenu.h"
#include "EditorDesign.h"
#include "EditorDocument.h"
#include "EditorPanels.h"
#include "EditorSceneViewport.h"
#include "PlanetConstruction.h"
#include "imgui_internal.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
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
    // Reserve the pin itself before laying out captions. A nearby name
    // must never hide the location a user just made.
    auto *draw = ImGui::GetWindowDrawList();
    std::vector<ImRect> occupied;
    for (const auto &v : places)
        occupied.emplace_back(v.pin.x-9*scale,v.pin.y-9*scale,v.pin.x+9*scale,v.pin.y+9*scale);
    for (const auto &place : places) {
        const auto label = place.target->name + (place.neighbours ? "  +" + std::to_string(place.neighbours) : "");
        const float width = std::min(176*scale, ImGui::CalcTextSize(label.c_str()).x + 18*scale);
        const float height = ImGui::GetFrameHeight();
        const ImVec2 point{place.pin.x,place.pin.y};
        ImGui::PushID(std::to_string(place.target->id).c_str());
        auto hit = [&](const char *name,const ImRect &bounds) {
            ImGui::SetCursorScreenPos(bounds.Min);
            if (ImGui::InvisibleButton(name,bounds.GetSize())) GoTo(context,place.target->id);
            const bool over = ImGui::IsItemHovered();
            if (over) ImGui::SetTooltip("Visit %s",place.target->name.c_str());
            // A pin owns only the primary click. Pan, orbit and zoom
            // must be able to start right over the centre landmark.
            const auto &io = ImGui::GetIO();
            owns |= (over && !io.MouseWheel && !io.MouseDown[1] && !io.MouseDown[2]) || ImGui::IsItemActive();
            return over;
        };
        const bool pin = hit("Pin",{point.x-9*scale,point.y-9*scale,point.x+9*scale,point.y+9*scale});
        for (float offset : {12*scale, -12*scale-width}) {
            const float x = point.x + offset, y = point.y - height*.5f;
            const ImRect box{x,y,x+width,y+height};
            if (x < area.position.x || box.Max.x > area.position.x + area.size.x ||
                std::any_of(occupied.begin(),occupied.end(),[&](const ImRect &b){ return box.Overlaps(b); }))
                continue;
            occupied.push_back(box);
            const bool over = hit("Visit",box);
            draw->AddRectFilled(box.Min,box.Max,(pin || over) ? IM_COL32(21,89,86,255) : IM_COL32(10,30,36,220),6*scale);
            ImGui::RenderTextEllipsis(draw,{x+9*scale,y+ImGui::GetStyle().FramePadding.y},box.Max,
                                      box.Max.x-6*scale,box.Max.x-6*scale,label.c_str(),nullptr,nullptr);
            break;
        }
        draw->AddCircleFilled(point,(pin ? 8 : 6)*scale,IM_COL32(12,32,36,235));
        draw->AddCircleFilled(point,(pin ? 6 : 4)*scale,IM_COL32(113,246,214,255));
        ImGui::PopID();
    }
}
using Tool = EditorToolSession;

// These are entry points into the same Inspector sessions. Selecting a tool
// never creates a brush stroke, an empty geographic feature or a new site.
void StartTool(EditorContext &c, EditorSceneViewport &view, const SceneObject &owner, Tool::Tool next) {
    auto &ui = c.panels;
    auto &t = ui.session;
    if (t.roadDirty || t.waterDirty || !t.stampPath.empty()) return;
    const bool draw = next == Tool::Route || next == Tool::Body;
    if (draw && !RequestEditorCreation(ui,c.requests,next == Tool::Route ? "open.road" : "open.water")) {
        ui.status = "Open a project to build on this planet.";
        return;
    }
    c.document.Select(owner.id);
    ui.revealHierarchyObject = owner.id;
    ui.inspectorTask.clear();
    ui.showInspector = ui.showSceneView = true;
    if (draw) {
        // Starting another feature immediately after Apply may reuse an
        // already visible Inspector. Never sketch into that old recipe.
        if (next == Tool::Route) {
            view.road = {};
            view.roadTargets.reset();
            t.resetRoad = true;
        } else {
            view.lake = {};
            t.resetWater = true;
        }
        view.worldOwnerMissing = false;
    } else {
        ui.showRoadSpline = ui.showLakeBrush = false;
        if (next == Tool::PlanetStamp) t.stampLayer = -1;
    }
    t.reviewPlay = false;
    t.BeginSurface(next,owner.id);
}

struct Overlay {
    bool &owns;
    float width, scale;
    ImVec2 start;
    int line = 0;
    void Row() {
        ++line;
        ImGui::SetCursorScreenPos({start.x,start.y+line*39*scale});
    }
    void Watch() const {
        owns |= ImGui::IsMouseHoveringRect(ImGui::GetItemRectMin(), ImGui::GetItemRectMax()) || ImGui::IsItemActive();
    }
    bool Button(const char *label, bool active = false) const {
        const ImVec2 size{0,32*scale};
        const bool clicked = active ? EditorDesign::HighlightButton(label,size) : ImGui::Button(label,size);
        Watch();
        return clicked;
    }
};

void Brushes(Overlay &bar, Tool &t, bool attached) {
    bar.Row();
    struct Brush { const char *name; int mode; };
    static constexpr Brush modes[] = {
        {"Raise",-1}, {"Lower",-4}, {"Flatten",-3}, {"Smooth",-2}, {"Paint",5},
        {"Excavate",-5}, {"Fill rock",-6}, {"Paint attached terrain",1}
    };
    auto selected = [&](int mode) {
        return mode == 5 ? t.stampLayer >= 4 : mode == 1 ? t.stampLayer >= 0 && t.stampLayer < 4 :
               t.stampLayer == mode;
    };
    auto pick = [&](int mode) {
        if (!selected(mode)) {
            t.stampLayer = mode;
            t.stampTextureLayer = -1;
        }
        t.surfaceError.clear();
    };
    const int count = bar.width >= 535*bar.scale ? 5 : 0;
    for (int i=0; i<count; ++i) {
        if (i) ImGui::SameLine();
        if (bar.Button(modes[i].name,selected(modes[i].mode))) pick(modes[i].mode);
    }
    if (count) ImGui::SameLine();
    if (bar.Button(count ? "More..." : "Brush...", !count || t.stampLayer <= -5 || selected(1)))
        ImGui::OpenPopup("Brushes");
    if (ImGui::BeginPopup("Brushes")) {
        bar.owns = true;
        for (int i=count; i<int(std::size(modes)); ++i) {
            if (modes[i].mode == 1 && !attached) continue;
            if (ImGui::MenuItem(modes[i].name,nullptr,selected(modes[i].mode))) pick(modes[i].mode);
        }
        ImGui::EndPopup();
    }
    ImGui::SameLine();
    if (bar.Button("Done")) t.active = Tool::Select;
    ImGui::SetItemTooltip("Return to selection. Completed strokes stay in scene history.");
}
}

namespace {
// A screen ray from orbit is meaningless in the small tangent frame of
// an existing drawing. Visiting the draft must never extend its outline.
const PlanetFrame *Drawing(const Tool &t, const EditorSceneViewport &view, const SceneObject &owner) {
    if (t.active == Tool::Route && view.road.geographic && view.road.landscape == owner.id)
        return &view.road.frame;
    if (t.active == Tool::Body && view.lake.geographic && view.lake.terrain == owner.id &&
        view.lake.shape != LakeBrush::Draft::Coastline)
        return &view.lake.frame;
    return nullptr;
}

bool Point(EditorContext &c, EditorSceneViewport &view, const SceneObject &owner,
           PlanetFrame &site, std::string &why) {
    const auto mouse = ImGui::GetMousePos();
    glm::vec3 eye, ray;
    view.ViewportRay(c, int(mouse.x), int(mouse.y), eye, ray);
    return PlanetConstruction::Pick(*owner.planet, c.document.GetScene().Settings().worldOrigin +
                                    glm::dvec3(eye), glm::dvec3(ray), site, why);
}
}

const char *OrbitHint(const EditorContext &c, const EditorSceneViewport &view, const SceneObject &owner) {
    const auto &t = c.panels.session;
    const auto *frame = Drawing(t,view,owner);
    if (frame && *frame) return "Click to return to your drawing";
    if (frame || t.active == Tool::PlanetStamp || t.active == Tool::PlanetBase)
        return "Click ground to zoom in before editing    Esc to cancel";
    return t.roadDirty || t.waterDirty ? nullptr : "Right-drag to orbit    Double-click ground to visit";
}

bool Landing(EditorContext &c, EditorSceneViewport &view, const SceneObject *owner, bool mouse) {
    auto &t = c.panels.session;
    if (!owner || !view.camera.InOrbit()) return false;
    const auto *frame = Drawing(t,view,*owner);
    if (!frame && t.active != Tool::PlanetStamp && t.active != Tool::PlanetBase) return false;
    if (mouse && ImGui::IsMouseClicked(0)) {
        if (frame && *frame) {
            if (view.VisitGround(c,*owner,frame->axis)) c.panels.status = "Back at the drawing.";
        } else {
            PlanetFrame site;
            if (Point(c,view,*owner,site,c.panels.status) && view.VisitGround(c,*owner,site.axis))
                c.panels.status = "At ground level. Draw here or choose another place.";
        }
    }
    return true;
}

void PreviewBase(EditorContext &c, EditorSceneViewport &view, const SceneObject *owner,
                 bool mouse, bool cancel) {
    auto &t = c.panels.session;
    view.gizmoLines.Clear();
    if (cancel || !owner || owner->id != t.stampOwner || c.document.Selection().size() != 1 ||
        c.document.Selected() != t.stampOwner || !c.panels.showInspector || t.roadDirty || t.waterDirty) {
        t.active = Tool::Select;
        return;
    }
    if (!mouse) return;
    PlanetFrame site;
    std::string error;
    if (!Point(c,view,*owner,site,error)) {
        if (ImGui::IsMouseClicked(0)) c.panels.status = t.surfaceError = error;
        return;
    }
    auto &base = t.site;
    site.bearing = glm::radians(double(base.bearing));
    const auto origin = c.document.GetScene().Settings().worldOrigin;
    const PlanetConstruction::Space space(*owner->planet,site,origin);
    view.gizmoLines.Box(space.Point({0,.15f,0}),glm::quat_cast(glm::mat3(space.rotation)),
                        {base.baseWidth*.5f,.15f,base.baseDepth*.5f},{1,.82f,.18f});
    if (ImGui::IsMouseClicked(0)) {
        base.latitude = glm::degrees(std::asin(std::clamp(site.axis.y,-1.,1.)));
        base.longitude = glm::degrees(std::atan2(site.axis.x,site.axis.z));
        t.placeBase = owner->id;
        t.foundation = 0;
    }
}

void Draw(EditorContext &context, EditorSceneViewport &view, const SceneObject &owner, bool &owns) {
    auto &ui = context.panels;
    auto &t = ui.session;
    const auto &p = *owner.planet;
    const auto &scene = context.document.GetScene();
    const auto &box = ui.workspace.viewport;
    const float scale = ImGui::GetIO().FontGlobalScale;
    Overlay bar{owns,box.size.x,scale,{box.position.x + 12*scale,box.position.y + 12*scale}};
    if (bar.width < 270*scale) return;
    ImGui::PushID("Planet tools");
    const bool orbit = view.camera.InOrbit();
    const bool pending = t.roadDirty || t.waterDirty || !t.stampPath.empty();
    ImGui::SameLine();
    const auto *frame = Drawing(t,view,owner);
    const bool resume = orbit && frame && *frame;
    if (bar.Button(resume ? "Go to draft" : orbit ? "Focus ground" : "View planet")) {
        if (!orbit) view.FrameWorld(context, owner);
        else if (resume) view.VisitGround(context,owner,frame->axis);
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
    ImGui::SetItemTooltip("%s",resume ? "Return to this drawing without adding a point." :
                                orbit ? "Focus the centre, or double-click a place on the globe." :
                                      "Show the whole planet. Right-drag to orbit.");
    const float available = bar.width/scale - (bar.width > 650*scale ? 185 : 0);
    if (available < 555) bar.Row();
    else ImGui::SameLine();
    ImGui::BeginDisabled(pending);
    const bool sculpt = t.active == Tool::PlanetStamp;
    if (bar.Button("Terrain",sculpt)) {
        if (sculpt) t.active = Tool::Select;
        else StartTool(context,view,owner,Tool::PlanetStamp);
    }
    ImGui::SetItemTooltip("Sculpt, flatten or paint the ground on %s.", owner.name.c_str());
    ImGui::SameLine();
    if (bar.Button("Build...",t.active == Tool::PlanetBase || t.active == Tool::Route || t.active == Tool::Body))
        ImGui::OpenPopup("Build on planet");
    if (ImGui::BeginPopup("Build on planet")) {
        owns = true;
        ImGui::TextDisabled("Applying a local feature adds its pin to Places.");
        if (ImGui::MenuItem("Road or junction")) StartTool(context,view,owner,Tool::Route);
        if (ImGui::MenuItem("Water")) StartTool(context,view,owner,Tool::Body);
        if (ImGui::MenuItem("Building foundation")) StartTool(context,view,owner,Tool::PlanetBase);
        ImGui::EndPopup();
    }
    if (p.geography) {
        ImGui::SameLine();
        if (bar.Button("Places")) ImGui::OpenPopup("Planet places");
        if (ImGui::BeginPopup("Planet places")) {
            owns = true;
            ImGui::TextDisabled("Use Build... and apply a local feature to add a pin.");
            ImGui::Separator();
            for (const auto &[id,site] : p.geography->Features()) {
                const auto *object = scene.Find(id);
                if (!object || site->ocean) continue;
                ImGui::PushID(std::to_string(id).c_str());
                // Names are editable and often repeated. Show the site in
                // the same local latitude/longitude as Go to a place.
                const auto axis = site->frame.axis;
                char location[64];
                std::snprintf(location,sizeof(location),"%.2f %s  %.2f %s",
                              glm::degrees(std::asin(std::clamp(std::abs(axis.y),0.,1.))),axis.y<0?"S":"N",
                              glm::degrees(std::atan2(std::abs(axis.x),axis.z)),axis.x<0?"W":"E");
                if (ImGui::MenuItem(object->name.c_str(),location)) GoTo(context,id);
                ImGui::PopID();
            }
            ImGui::EndPopup();
        }
    }
    ImGui::EndDisabled();
    if (bar.width >= 330*scale) ImGui::SameLine();
    else bar.Row();
    if (bar.Button("Work light",t.workLight)) t.workLight = !t.workLight;
    ImGui::SetItemTooltip("Light the ground from this camera in Scene only. Play uses the authored sun.");
    if (t.active == Tool::PlanetStamp) {
        bool attached = false;
        for (const auto &o : scene.Objects())
            if (o.landscape && o.landscape->planet == owner.id) { attached = true; break; }
        Brushes(bar,t,attached);
    }
    if (!pending && (t.active == Tool::Select || t.active == Tool::Transform))
        MarkPlaces(context,view,owner,owns);
    ImGui::PopID();
}
}
