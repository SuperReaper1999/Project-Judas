#include "EditorAutomation.h"
#include "EditorApplication.h"
#include "EditorDocument.h"
#include "planet/PlanetGeography.h"
#include "imgui_internal.h"
#include <SDL2/SDL.h>
#include <cmath>
#include <cstdio>

// Exercise the regular Scene mouse path on an unselected Atlas. The matching
// desktop test also checks the rendered silhouette and the saved source.
void EditorAutomation::RunPlanetViewCheck() {
    const int frame = autotestFrame;
    const auto &doc = app.m_document;
    const auto &view = app.m_sceneViewport;
    const auto &box = app.m_shell.views.Scene().bounds;
    const auto &camera = view.camera;
    const auto &scene = doc.GetScene();
    const auto *owner = scene.Find(3);
    if (!owner || !owner->planet) {
        navigationCheck(false, "Atlas planet present");
        app.m_quit = true;
        return;
    }
    const auto &p = *owner->planet;
    const glm::dvec3 centre = p.center - scene.Settings().worldOrigin;
    const auto offset = glm::dvec3(camera.Position()) - centre;
    const auto aim = glm::dvec3(camera.Forward());
    const auto altitude = glm::length(offset) - p.radius;
    auto wheel = [&](int steps) {
        SDL_Event event{};
        event.type = SDL_MOUSEWHEEL;
        event.wheel.windowID = SDL_GetWindowID(SceneWindow());
        event.wheel.y = steps;
#if SDL_VERSION_ATLEAST(2, 0, 18)
        event.wheel.preciseY = float(steps);
#endif
        SDL_PushEvent(&event);
    };
    auto shot = [&](const char *label) { screenshot(std::string(autotest) + "." + label + ".png"); };
    if (frame == 32) {
        navigationCheck(!doc.Selected() && !doc.IsDirty(), "fresh Atlas without preselection");
        const auto local = NativePoint(box.position);
        std::fprintf(stderr, "[Scene] %d %d %d %d\n", int(local.position.x), int(local.position.y),
                     int(box.size.x), int(box.size.y));
        ViewportPointer(box.position + box.size * .5f);
        shot("entry");
    }
    if (frame >= 34) {
        std::fprintf(stderr, "[Globe] %d %.4f %.4f %.4f %.4f %.6f %.6f %.6f %.3f %.5f\n",
                     frame, altitude, offset.x, offset.y, offset.z, aim.x, aim.y, aim.z,
                     camera.FocusDistance(), ImGui::GetIO().DeltaTime * 1000.0);
    }
    if (frame >= 38 && frame < 76) wheel(-1);
    if (frame == 115) {
        const double halfAngle = std::atan(std::min(1.f, box.size.x / box.size.y) * std::tan(glm::radians(30.)));
        navigationCheck(glm::dot(aim, -glm::normalize(offset)) > .9999 &&
                        glm::length(offset) * std::sin(halfAngle) > p.radius,
                        "wheel reaches the full globe in Scene");
        shot("orbit");
    }
    // Traverse to the other hemisphere with a right drag. No camera
    // methods, selection injection or geographic coordinates drive this.
    static glm::dvec3 depart, arrival;
    if (frame == 118) {
        depart = glm::normalize(offset);
        navigationButton(true,true);
    }
    if (frame >= 122 && frame < 146) navigationMotion(50,0);
    if (frame == 148) navigationButton(false,true);
    if (frame == 182) {
        navigationCheck(glm::dot(depart, glm::normalize(offset)) < -.98 && !doc.Selected(),
                        "right drag reaches far hemisphere with nothing selected");
        shot("far");
    }
    static glm::vec2 landing;
    if (frame == 184) landing = box.position + box.size * glm::vec2(.46f,.59f);
    if (frame == 184 || frame == 186 || frame == 188 || frame == 190 || frame == 192)
        ViewportPointer(landing, frame == 184 ? -1 : int(frame == 186 || frame == 190));
    if (frame == 235) {
        arrival = glm::normalize(offset);
        std::fprintf(stderr, "[Landing] selected=%llu distance=%f hover=%d status=%s\n",
                     (unsigned long long)doc.Selected(), camera.FocusDistance(),
                     app.m_panels.sceneViewHovered, app.m_panels.status.c_str());
        navigationCheck(altitude<100 && altitude>10 && doc.Selected()==owner->id &&
                        glm::dot(arrival,depart)<-.9 && glm::dot(aim,arrival)<-.9 && !doc.IsDirty(),
                        "double click bare ground selects the planet and lands above that surface");
        shot("landing");
    }
    if (frame == 237 || frame == 239)
        ImGui::GetIO().AddKeyEvent(ImGuiKey_F, frame == 237);
    if (frame == 283) {
        navigationCheck(camera.InOrbit() && glm::dot(arrival,glm::normalize(offset))>.9999,
                        "F on planet frames this hemisphere");
        shot("return");
    }
    auto click = [&](int at) {
        if (frame==at || frame==at+2 || frame==at+4)
            ViewportPointer(box.position+glm::vec2(182,27),frame==at ? -1 : int(frame==at+2));
    };
    click(285);
    if (frame == 319) {
        navigationCheck(!camera.InOrbit() && altitude < 100 && altitude > 10,"Focus ground from Scene");
        shot("focus");
    }
    click(320);
    if (frame == 359) {
        navigationCheck(camera.InOrbit() && !doc.IsDirty(),"View planet from Scene leaves authored state clean");
        navigationCheck(view.gizmoLines.Lines().empty() && doc.SelectionHasPlanetAnchor(),
                        "no free transform handles on the planet owner");
        navigationButton(true,true);
    }
    if (frame >= 362 && frame < 386) navigationMotion(-50,0);
    if (frame == 388) navigationButton(false,true);
    if (frame == 412) {
        shot("home");
        const auto *harbour = PlanetGeography::Find(p,101);
        if (!harbour) {
            navigationCheck(false,"Harbour road missing");
            app.m_quit = true;
            return;
        }
        auto clip = camera.ProjectionMatrix(box.size.x/box.size.y) * camera.ViewMatrix() *
                    glm::vec4(harbour->Position(p,scene.Settings().worldOrigin),1);
        landing = box.position + box.size * (glm::vec2(.5f) + glm::vec2(.5f,-.5f) *
                  glm::vec2(clip) / clip.w) + glm::vec2(36,0);
    }
    if (frame==414 || frame==416 || frame==418)
        ViewportPointer(landing,frame==414 ? -1 : int(frame==416));
    if (frame == 465) {
        navigationCheck(doc.Selected()==101 && !camera.InOrbit() &&
                        glm::dot(glm::normalize(offset),depart)>.999 && !doc.IsDirty(),
                        "clicking the Harbour marker visits the authored road");
        shot("harbour");
        app.m_quit = true;
    }
}
