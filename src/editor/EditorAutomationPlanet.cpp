#include "EditorAutomation.h"
#include "EditorApplication.h"
#include "EditorDocument.h"
#include "planet/PlanetGeography.h"
#include "PlanetConstruction.h"
#include "PlanetPaint.h"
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
    auto shot = [&](const char *label) {
        if (camera.InOrbit()) {
            const auto right = camera.Right(), up = camera.Up();
            std::fprintf(stderr,"[Orbit] %s %.6f %.6f %.6f %.6f %.6f %.6f %.6f %.6f %.6f\n",
                         label,offset.x,offset.y,offset.z,right.x,right.y,right.z,up.x,up.y,up.z);
        }
        screenshot(std::string(autotest) + "." + label + ".png");
    };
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

// The two sites are chosen on the visible globe. No tool, entity, placement
// or camera state is injected. Use the same pointer stream for the overlay,
// Inspector, brush and construction inputs.
void EditorAutomation::RunPlanetBuildCheck(bool reopen) {
    const auto &doc = app.m_document;
    const auto &scene = doc.GetScene();
    const auto &ui = app.m_panels;
    const auto &t = ui.session;
    const auto &v = app.m_sceneViewport;
    const auto &camera = v.camera;
    const auto &box = app.m_shell.views.Scene().bounds;
    const auto *owner = scene.Find(3);
    if (!owner || !owner->planet || !owner->planet->geography) {
        navigationCheck(false,"Atlas ground");
        app.m_quit = true;
        return;
    }
    const auto &p = *owner->planet;
    const auto &g = *p.geography;
    const auto origin = scene.Settings().worldOrigin;
    auto found = [&](uint64_t id) { return PlanetGeography::Find(p,id); };
    auto &io = ImGui::GetIO();
    constexpr int length = 333;
    const int side = autotestFrame >= length;
    const int elapsed = autotestFrame - side * length;
    const bool shore = side && elapsed >= 107 && elapsed < 237;
    const int frame = elapsed - (side && elapsed >= 237 ? 130 : 0);
    auto shot = [&](const char *name) {
        screenshot(std::string(autotest) + "." + std::to_string(side) + "." + name + ".png");
    };
    auto key = [&](int at, ImGuiKey k, bool ctrl=true) {
        if (frame != at && frame != at+1) return;
        if (ctrl) io.AddKeyEvent(ImGuiMod_Ctrl,frame==at);
        io.AddKeyEvent(k,frame==at);
    };
    auto click = [&](int at,glm::vec2 pos,const char *window="Scene###Judas.Scene") {
        if (frame==at || frame==at+2 || frame==at+4)
            ViewportPointer(pos,frame==at ? -1 : int(frame==at+2),window);
    };
    auto overlay = [&](int at,float x,float y=27) { click(at,box.position+glm::vec2(x,y)); };
    auto menu = [&](int at,int row) {
        overlay(at,338);
        if (frame<at+8 || frame>at+12) return;
        if (!ImGui::GetCurrentContext()->OpenPopupStack.Size) {
            if (frame==at+8) navigationCheck(false,"Build opened its popup");
            return;
        }
        auto *w = ImGui::GetCurrentContext()->OpenPopupStack.back().Window;
        if (w) click(at+8,{w->Pos.x+42,w->DC.CursorStartPos.y+8+row*ImGui::GetTextLineHeightWithSpacing()},w->Name);
    };
    auto footer = [&](int at,int row) {
        auto *w = ImGui::FindWindowByName("Inspector");
        if (w) click(at,{w->Pos.x+62,w->Pos.y+w->Size.y-32-row*ImGui::GetFrameHeightWithSpacing()},"Inspector");
    };
    auto site = [&](float x,float y) {
        return box.position+box.size*.5f+glm::vec2(x,y)*box.size.y;
    };
    auto drag = [&](int at,glm::vec2 a,glm::vec2 b) {
        if (frame==at || frame==at+2) ViewportPointer(a,frame==at ? -1 : 1);
        if (frame==at+4 || frame==at+6) ViewportPointer(b,frame==at+4 ? -1 : 0);
    };
    auto check = [&](bool ok,const char *label) {
        if (!ok) std::fprintf(stderr,"[surface failure %d] %d owner %llu count %zu %s | %s | %s\n",
                 frame,int(t.active),(unsigned long long)doc.Selected(),g.Features().size(),
                 ui.status.c_str(),v.lake.message.c_str(),v.road.message.c_str());
        navigationCheck(ok,label);
    };
    if (reopen) {
        if (autotestFrame==40) {
            std::string error;
            check(!doc.IsDirty() && g.Features().size()==16 && PlanetGeography::ValidateOwners(scene,error),
                  "both new sites reopen with all owners and original sites");
            shot("reopened");
            app.m_quit = true;
        }
        return;
    }
    static glm::dvec3 hill[2], first;
    static double before[2];
    static uint64_t sites[2][3];
    if (frame==20) {
        check(!side ? !doc.Selected() && !doc.IsDirty() : doc.IsDirty(),"opening state before travelling");
        ViewportPointer(site(0,0));
    }
    overlay(23,181);
    if (frame==33) {
        check(camera.InOrbit(), "View planet with no hierarchy navigation");
        ViewportPointer(site(0,0));
    }
    if (frame==36) navigationButton(true,true);
    if (frame>=40 && frame<(side ? 64 : 42)) navigationMotion(50,0);
    if (frame==65) navigationButton(false,true);
    overlay(70,278); // Terrain on the globe
    if (frame==79) {
        check(camera.InOrbit() && doc.Selected()==owner->id &&
              t.active==EditorToolSession::PlanetStamp && t.stampLayer==-1,"Terrain selects globe and Raise");
        shot("globe");
    }
    click(81,site(0,0));
    if (!side) overlay(94,490); // Work light
    if (shore) {
        // On Atlas the antipode is ocean. Exercise a real authoring
        // refusal and leave it by the same Discard button as a user.
        menu(108,1);
        drag(125,site(.23f,-.17f),site(.32f,-.17f));
        static std::vector<glm::vec2> draft;
        if (frame==136) {
            shot("shore");
            draft = v.lake.points;
        }
        overlay(137,181);
        if (frame==144) check(camera.InOrbit() && t.waterDirty && !draft.empty(),
                              "View planet keeps anchored pond draft");
        click(146,site(.17f,0));
        if (frame==160) {
            check(!camera.InOrbit() && t.waterDirty && v.lake.points==draft &&
                  glm::distance(origin+glm::dvec3(camera.Focus()),p.center+p.radius*v.lake.frame.axis)<120.,
                  "orbital click returns to anchored pond without adding a point");
            shot("return-draft");
        }
        footer(168,0);
        if (frame==175) check(t.waterDirty && g.Features().size()==13 &&
            v.lake.message.find("overlap")!=std::string::npos,"ocean refuses independent pond");
        if (auto *w = ImGui::FindWindowByName("Inspector"))
            click(176,{w->Pos.x+w->Size.x-62,w->Pos.y+w->Size.y-32},"Inspector");
        if (frame==184) check(!t.waterDirty && !ui.showLakeBrush && g.Features().size()==13,
                              "Discard releases pond without changing site");
        overlay(185,211);
        if (frame==192) ViewportPointer(site(0,0));
        if (frame==194) navigationButton(true,true);
        if (frame==198) navigationMotion(-8,0);
        if (frame==200) navigationButton(false,true);
        overlay(204,308);
        click(214,site(0,0));
        return;
    }
    if (frame==107) {
        check(!camera.InOrbit() && t.workLight && t.stampPath.empty() &&
              (side || !doc.IsDirty()),"landing and lighting do not paint under controls");
        const auto axis = glm::normalize(origin+glm::dvec3(camera.Focus())-p.center);
        if (side) check(glm::dot(first,axis)<-.98,"second site on the opposite hemisphere");
        else first=axis;
        shot("ground");
    }
    const auto crest = site(-.27f,-.17f);
    if (frame==108 || frame==110 || frame==115)
        ViewportPointer(crest,frame==108 ? -1 : int(frame==110));
    key(112,ImGuiKey_Escape,false);
    if (frame==119) check(t.active==EditorToolSession::Select && t.stampPath.empty() &&
                            (side || !doc.IsDirty()),"Escape cancels in-progress stroke");
    overlay(120,270);
    if (frame==129) {
        auto &n = hill[side];
        glm::vec3 eye,ray;
        EditorRequests requests;
        auto context = app.Context(requests);
        v.ViewportRay(context,int(crest.x),int(crest.y),eye,ray);
        PlanetFrame hit;
        std::string error;
        check(PlanetConstruction::Pick(p,origin+glm::dvec3(eye),glm::dvec3(ray),hit,error),"real ground under brush");
        n=hit.axis;
        before[side]=PlanetSurface(p).HeightAt(n);
    }
    drag(131,crest,site(-.22f,-.17f));
    auto raised = [&](int i) { return PlanetSurface(p).HeightAt(hill[i])-before[i]; };
    if (frame==143) {
        check(doc.IsDirty() && raised(side)>1.8,"one stroke raised the chosen ground");
        shot("raised");
    }
    key(145,ImGuiKey_Z);
    if (frame==150) check(std::abs(raised(side))<.001,"Undo restores ground");
    key(152,ImGuiKey_Y);
    if (frame==157) check(raised(side)>1.8,"Redo restores hill");
    overlay(158,312,66); // Paint
    if (frame==165) check(t.stampLayer==5 && PlanetPaintWeights(p,hill[side]).y<.01,"Paint button is not a stroke");
    drag(166,crest,site(-.22f,-.17f));
    if (frame==181) {
        check(PlanetPaintWeights(p,hill[side]).y>.93 && raised(side)>1.8,"painted crest on raised ground");
        shot("painted");
    }
    menu(182,1); // Water
    if (frame==198) {
        check(t.active==EditorToolSession::Body && v.lake.geographic && v.lake.points.empty(),"Build water");
        shot("water");
    }
    drag(199,site(.23f,-.17f),site(.32f,-.17f));
    if (frame==210) {
        check(t.waterDirty && v.lake.points.size()>=3,"drag a new pond");
        shot("outline");
    }
    overlay(211,270);
    if (frame==217) check(t.waterDirty && t.active==EditorToolSession::Body,"unfinished pond keeps ownership");
    footer(218,0);
    if (frame==227) {
        const auto *o=scene.Find(doc.Selected());
        const auto *f=found(doc.Selected());
        check(!t.waterDirty && o && o->basicWater && f && !f->ocean && !f->nodes.empty(),
              "Apply created independent pond and bed");
        sites[side][0]=doc.Selected();
    }
    menu(228,0); // Road
    if (frame==243)
        check(t.active==EditorToolSession::Route && v.road.geographic && v.road.points.empty(),"Build road");
    click(244,site(-.35f,.21f));
    click(251,site(.34f,.21f));
    if (frame==258) {
        check(t.roadDirty && v.road.points.size()==2,"two road ends in Scene");
        shot("road");
    }
    footer(259,1);
    if (frame==266) check(v.road.gradeOnApply,"explicitly grade road");
    footer(267,0);
    if (frame==275) {
        const auto *f=found(doc.Selected());
        check(!t.roadDirty && f && !f->mesh.empty() && !f->collider.empty() && !f->nodes.empty(),
              "graded road with visual and collision meshes");
        sites[side][1]=doc.Selected();
        shot("deck");
    }
    menu(276,2); // Foundation
    if (frame==293) {
        check(t.active==EditorToolSession::PlanetBase,"choose foundation from Build");
        ViewportPointer(site(0,-.17f));
    }
    if (frame==296) {
        check(!v.gizmoLines.Lines().empty(),"foundation footprint follows cursor");
        shot("preview");
    }
    click(297,site(0,-.17f));
    if (frame==308) {
        sites[side][2]=doc.Selected();
        const auto *o=scene.Find(doc.Selected());
        const auto *f=found(doc.Selected());
        check(o && o->body && o->render && f && f->foundation &&
              g.Features().size()==13u+3*side,"placed a solid foundation without coordinates");
        shot("built");
    }
    key(309,ImGuiKey_Z);
    if (frame==315) check(!found(sites[side][2]) && found(sites[side][1]) && found(sites[side][0]),
                           "Undo removes only the base");
    key(317,ImGuiKey_Y);
    if (frame==324) check(found(sites[side][2]),"Redo restores base");
    if (!side) return;

    // Return by a clustered landmark, then persist and exit normally.
    overlay(335,181);
    if (frame==345) {
        check(camera.InOrbit(),"orbit for return");
        ViewportPointer(site(0,0));
    }
    if (frame==348) navigationButton(true,true);
    if (frame>=352 && frame<376) navigationMotion(frame==352 ? -42 : -50,0);
    if (frame==378) navigationButton(false,true);
    if (frame==397) shot("places");
    if (const auto *f=found(sites[0][1]); f && frame>=398 && frame<=402) {
        auto clip = camera.ProjectionMatrix(box.size.x/box.size.y) * camera.ViewMatrix() *
                    glm::vec4(f->Position(p,origin),1);
        click(398,box.position+box.size*(glm::vec2(.5f)+glm::vec2(.5f,-.5f)*glm::vec2(clip)/clip.w));
    }
    if (frame==434) {
        check(!camera.InOrbit() && doc.Selected()==sites[0][1],"return via the original new site marker");
        std::string error;
        check(PlanetGeography::ValidateOwners(scene,error),"both sites have valid owners");
        for (int i=0;i<2;++i) {
            check(PlanetPaintWeights(p,hill[i]).y>.93 && raised(i)>1.8,"both painted hills retained");
            for (auto id:sites[i]) if (const auto *f=found(id))
                std::fprintf(stderr,"[New site] %d %llu %s\n",i,(unsigned long long)id,f->revision.c_str());
        }
        shot("back");
    }
    key(436,ImGuiKey_S);
    if (frame==462) {
        check(!doc.IsDirty() && g.Features().size()==16,"saved both sites");
        app.m_quit=true;
    }
}
