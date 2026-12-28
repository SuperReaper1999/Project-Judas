#include "EditorAutomation.h"
#include "EditorApplication.h"
#include "EditorDocument.h"
#include "PlanetConstruction.h"
#include "../PlanetPaint.h"
#include "terrain/TerrainAsset.h"
#include "AssetDatabase.h"
#include "imgui_internal.h"

#include <SDL2/SDL.h>
#include <cstdio>
#include <map>

// The agent selects an object and supplies geographic coordinates. Actual
// toolbar requests, screen-space SDL events, history and save own the edits.
void EditorAutomation::RunHarbourCheck() {
    auto &doc=app.m_document;
    auto &ui=app.m_panels;
    auto &view=app.m_sceneViewport;
    const int frame=autotestFrame;
    auto &scene=doc.GetScene();
    const auto *root=scene.Find(3);
    if(!root || !root->planet) {
        navigationCheck(false,"Harbour fixture planet");
        app.m_quit=true;
        return;
    }
    const auto &planet=*root->planet;
    auto click=[&](int at,const char *window,const char *label,const char *parent=nullptr) {
        if(frame!=at)return;
        for(auto *w:ImGui::GetCurrentContext()->Windows) {
            bool match=std::string(window)=="Inspector"?std::string(w->Name)==window:
                       std::string(w->Name).find(window)!=std::string::npos;
            if(!w->Active || !match)continue;
            ImGui::ActivateItemByID(parent?ImHashStr(label,0,w->GetID(parent)):w->GetID(label));
            return;
        }
        navigationCheck(false,label);
    };
    auto key=[&](int at,ImGuiKey k) {
        if(frame!=at && frame!=at+1)return;
        auto &io=ImGui::GetIO();
        io.AddKeyEvent(ImGuiMod_Ctrl,frame==at);
        io.AddKeyEvent(k,frame==at);
    };
    auto back=[&](int at) {click(at,"Inspector","Back to selection");};
    auto choose=[&](int at,unsigned id=3) {
        if(frame==at)doc.Select(id);
    };
    auto site=[&](int at,double lat,double lon) {
        if(frame==at) {
            auto *w=ImGui::FindWindowByName("Inspector");
            ui.session.site.latitude=lat;
            ui.session.site.longitude=lon;
            if(w && !w->StateStorage.GetInt(w->GetID("Go to a place")))
                ImGui::ActivateItemByID(w->GetID("Go to a place"));
        }
        click(at+4,"Inspector","View ground","Go to a place");
        if(frame==at+9) {
            const auto here=scene.Settings().worldOrigin+glm::dvec3(view.camera.Focus());
            auto a=glm::radians(lat),b=glm::radians(lon);
            navigationCheck(glm::length(here-PlanetSurface(planet).Point({cos(a)*sin(b),sin(a),cos(a)*cos(b)}))<.02,
                            "ground view at requested latitude and longitude");
        }
    };
    const bool atlas=std::string(std::getenv("JUDAS_EDITOR_AUTOTEST_COMMANDS"))=="atlas";
    const bool corner=std::string(std::getenv("JUDAS_EDITOR_AUTOTEST_COMMANDS"))=="corner";
    const bool ridge=(atlas && frame>=164 && frame<342) || std::string(std::getenv("JUDAS_EDITOR_AUTOTEST_COMMANDS"))=="ridge";
    const bool cave=std::string(std::getenv("JUDAS_EDITOR_AUTOTEST_COMMANDS"))=="tunnel";
    const bool far=atlas?(frame>=342 && frame<430):(!cave && !corner && frame>=176 && frame<237);
    const PlanetFrame basis{ridge?glm::normalize(glm::dvec3(0,1,1)):corner?glm::normalize(glm::dvec3(1)):far?glm::dvec3(0,-.5,-std::sqrt(.75)):glm::normalize(glm::dvec3(1,0,1)),0};
    const PlanetConstruction::Space space(planet,basis,scene.Settings().worldOrigin);
    auto pointer=[&](float x,float z,int button) {
        const auto &v=ui.workspace.viewport;
        auto point=space.Point({x,0,z});
        if(atlas || corner || cave)point=glm::vec3(PlanetSurface(planet).Point(basis.Basis()*glm::dvec3(x,planet.radius,z))-
                                  scene.Settings().worldOrigin);
        auto clip=view.camera.ProjectionMatrix(v.size.x/v.size.y)*view.camera.ViewMatrix()*
                  glm::vec4(point,1);
        auto uv=glm::vec2(1+clip.x/clip.w,1-clip.y/clip.w)*.5f;
        navigationCheck(uv.x>.01f && uv.y>.01f && uv.x<.99f && uv.y<.99f && clip.w>0,"pointer inside Scene");
        ViewportPointer(v.position+v.size*uv,button);
    };
    auto place=[&](int at,float x,float z){
        if(frame==at || frame==at+2 || frame==at+4)pointer(x,z,frame==at?-1:frame==at+2);
    };
    auto drag=[&](int at,float x,float z,float dx,float dz){
        if(frame==at || frame==at+2)pointer(x,z,frame==at?-1:1);
        if(frame==at+4 || frame==at+6 || frame==at+8)pointer(x+dx,z+dz,frame==at+8?0:-1);
    };
    auto record=[&](unsigned id) {return PlanetGeography::Find(planet,id);};
    static std::map<uint64_t,std::shared_ptr<const PlanetFeature>> original;
    auto check=[&](int at,unsigned count,const char *message) {
        if(frame!=at)return;
        const auto &g=planet.geography;
        std::fprintf(stderr,"[Harbour %d] %s | %s | %s | %zu pages\n",frame,ui.status.c_str(),
                     view.lake.message.c_str(),view.road.message.c_str(),g?g->Pages():0);
        navigationCheck(g && g->Features().size()==count && record(99+count) && !record(99+count)->nodes.empty(),message);
        if(!g)return;
        for(unsigned i=100;i<100+count;++i)if(record(i) && !original.count(i))original[i]=g->Features().at(i);
        if(count==4)for(unsigned i:{101,102,103})navigationCheck(original.count(i) && record(i)==original[i].get(),
                                                              "unchanged source and revision retained by reference");
    };
    auto snapshot=[&](int at,const char *suffix) {
        if(frame==at)screenshot(std::string(autotest)+"."+suffix+".png");
    };
    if(std::string(std::getenv("JUDAS_EDITOR_AUTOTEST_COMMANDS"))=="atlas-focus") {
        // Opening and F must look down at the actual site, regardless of
        // which axis was up at the last site. Do not invoke View ground.
        if(frame==36) {
            auto *road=record(101);
            navigationCheck(road && !doc.IsDirty() && !doc.Selected() && app.m_shell.views.Scene().visible &&
                            glm::dot(view.camera.Forward(),glm::vec3(road->frame.Rotation(planet)[1]))<-.9f &&
                            view.camera.FocusDistance()>70.f,"opens above the full curved road");
            screenshot(std::string(autotest)+".entry.png");
        }
        auto focus=[&](int at,unsigned id) {
            choose(at,id);
            if(frame==at+2) {
                const auto &box=app.m_shell.views.Scene().bounds;
                ViewportPointer(box.position+box.size*.5f);
            }
            if(frame==at+4 || frame==at+5)
                ImGui::GetIO().AddKeyEvent(ImGuiKey_F,frame==at+4);
            if(frame!=at+83)return;
            auto *f=record(id);
            const auto &camera=view.camera;
            navigationCheck(f && doc.Selected()==id && !doc.IsDirty() && app.m_shell.views.Scene().visible &&
                            glm::dot(camera.Forward(),glm::vec3(f->frame.Rotation(planet)[1]))<-.9f &&
                            glm::distance(camera.Focus(),scene.Find(id)->transform.position)<5.f,
                            "Frame selection uses local up without editing");
            navigationCheck(doc.SelectionHasPlanetAnchor() && view.gizmoLines.Lines().empty(),
                            "a planet anchor has no free transform handles");
            screenshot(std::string(autotest)+"."+std::to_string(id)+".png");
        };
        focus(40,106);
        focus(128,107);
        click(196,"Inspector","Scene transform");
        if (frame == 201) {
            auto *w = ImGui::FindWindowByName("Inspector");
            navigationCheck(w && w->StateStorage.GetInt(w->GetID("Scene transform")) && !doc.IsDirty(),
                            "inspect the full scene offsets without editing");
            snapshot(201,"transform");
        }
        click(204,"Inspector","Scene transform");
        focus(216,100);
        // A distant visit must not silently change the Inspector values
        // for a foundation. Reuse the expanded node and return to the same ID.
        choose(302,107);
        auto padClick=[&](int at,bool apply) {
            if(frame!=at)return;
            auto *w=ImGui::FindWindowByName("Inspector");
            navigationCheck(w && w->Active,"visible foundation Inspector");
            if(!w)return;
            const auto node=ImHashStr("Foundation",0,w->GetID("base-107"));
            if(apply)ImGui::ActivateItemByID(ImHashStr("Update foundation",0,node));
            else if(!w->StateStorage.GetInt(node))ImGui::ActivateItemByID(node);
        };
        padClick(305,false);
        auto checkBase=[&](int at,double width,const char *reason) {
            if(frame!=at)return;
            const auto *f=record(107);
            const auto &base=ui.session.selectedBase;
            navigationCheck(f && f->foundation && doc.Selected()==107 &&
                            std::abs(base.latitude+30.018)<.000001 &&
                            std::abs(base.longitude-179.941)<.000001 &&
                            base.baseWidth==width && 2*f->halfExtents.x==width &&
                            base.levelBase && !f->nodes.empty(),reason);
        };
        checkBase(311,8,"reads the selected coast foundation");
        choose(313);
        site(316,45,0);
        choose(328,107);
        padClick(331,false);
        checkBase(335,8,"visiting Highlands keeps the coast foundation coordinates");
        snapshot(336,"foundation");
        if(frame==338)ui.session.selectedBase.baseWidth=9;
        padClick(340,true);
        checkBase(350,9,"Update foundation publishes its width");
        key(352,ImGuiKey_Z);
        checkBase(359,8,"Undo refreshes the open foundation controls");
        key(361,ImGuiKey_Y);
        checkBase(368,9,"Redo refreshes the open foundation controls");
        key(370,ImGuiKey_Z);
        if(frame==378){
            navigationCheck(!doc.IsDirty() && doc.Selected()==107 && ui.session.site.latitude==45 &&
                            ui.session.site.longitude==0 && ui.session.site.baseWidth==8,
                            "foundation history preserves the browser destination and saved state");
        }
        // An attached mesh still has editable local axes. Selecting the
        // foundation as well must lock the set without writing either.
        if (frame == 380) {
            doc.Select(0);
            for (const auto &o : scene.Objects())
                if (o.parent == 107) { doc.Select(o.id); break; }
            ui.session.active = EditorToolSession::Transform;
        }
        if (frame == 386) {
            navigationCheck(doc.Selected() && !doc.SelectionHasPlanetAnchor() && !view.gizmoLines.Lines().empty(),
                            "a beacon child keeps ordinary handles");
            doc.Select(107, true);
        }
        if (frame == 392) {
            std::string why;
            navigationCheck(doc.Selection().size() == 2 && view.gizmoLines.Lines().empty() &&
                            !doc.SetSelectionAxis(EditorDocument::LocalField::Position, 1, 1, true, why) &&
                            why.find("fixed") != std::string::npos &&
                            !doc.BatchTransform({0,1,0}, {1,0,0,0}, {1,1,1}, why) && !doc.IsDirty(),
                            "mixed anchor selection cannot change either transform");
            app.m_quit=true;
        }
        return;
    }
    if(atlas){
        // UI commands own every feature. Inject coordinates and numeric values,
        // just as the single-site harness does. Record input-to-observed-frame
        // latency, including time spent between editor frames.
        static Uint64 request=0;
        auto since=[](Uint64 start) {
            return 1000.*double(SDL_GetPerformanceCounter()-start)/double(SDL_GetPerformanceFrequency());
        };
        auto acted=[&](int t,const char *what,const char *item) {
            if(frame==t)request=SDL_GetPerformanceCounter();
            click(t,what,item);
        };
        auto installed=[&](int lo,int hi,unsigned id,const char *what) {
            if(frame<lo || frame>hi)return;
            if(request && record(id)){
                auto *cache=view.planetPreview.Cached(3);
                std::fprintf(stderr,"[Atlas] %u %s %.3f ms %zu pages %zu retained %zu rebuilt\n",
                    id,what,since(request),planet.geography->Pages(),cache?cache->RetainedPreviewTiles():0,
                    cache?cache->RebuiltPreviewTiles():0);
                request=0;
            }
            if(frame==hi){
                if(!record(id))std::fprintf(stderr,"[Atlas] %s failed: %s / %s / %s\n",what,
                   ui.status.c_str(),view.lake.message.c_str(),view.road.message.c_str());
                navigationCheck(record(id) && scene.Find(id),what);
            }
        };
        auto build=[&](int t,double latitude,double longitude,unsigned id){
            choose(t);site(t+3,latitude,longitude);
            if(frame==t+14)if(auto *w=ImGui::FindWindowByName("Inspector")){
                auto tree=ImHashStr("Building foundation",0,w->GetID("Go to a place"));
                if(!w->StateStorage.GetInt(tree))ImGui::ActivateItemByID(tree);
                ui.session.site.levelBase=true;
            }
            if(frame==t+21)if(auto *w=ImGui::FindWindowByName("Inspector")){
                auto tree=ImHashStr("Building foundation",0,w->GetID("Go to a place"));
                request=SDL_GetPerformanceCounter();
                ImGui::ActivateItemByID(ImHashStr("Place foundation",0,tree));
            }
            installed(t+22,t+28,id,"level foundation");
            if(frame==t+28)navigationCheck(record(id) && record(id)->foundation && !record(id)->nodes.empty(),
                                          "pad owns its ground");
        };
        if(frame==10)original.clear();
        choose(12);site(16,0,45);
        click(30,"Inspector","Draw water");
        click(34,"Water draft","Advanced");
        drag(40,0,12,7,0);
        acted(52,"Water draft","Apply");
        installed(53,59,100,"physical harbour pond");
        back(61);choose(65);
        click(69,"Inspector","Draw road");
        place(76,-35,-11);place(83,0,-6);place(90,35,-11);
        click(98,"Road draft","Grade ground under road");
        acted(104,"Road draft","Apply & grade");
        installed(105,112,101,"Harbour road");
        back(116);choose(120);
        click(124,"Inspector","Draw water");
        drag(133,23,13,6,0);
        acted(144,"Water draft","Apply");
        installed(145,152,102,"independent pond");
        snapshot(154,"harbour");
        if(frame==156 && planet.geography)original=planet.geography->Features();
        back(158);choose(162);
        site(166,45,0);
        if(frame==178)view.camera.Dolly(-4);
        click(181,"Inspector","Draw road");
        click(187,"Road draft","Crossroads");
        place(193,1.4f,0);
        click(202,"Road draft","Grade ground under road");
        acted(206,"Road draft","Apply & grade");
        installed(207,214,103,"Highlands X");
        for(int n=0;n<2;++n) {
            const int t=216+n*44;
            const int side=n?-1:1;
            click(t,"Road draft","Start another road or junction");
            place(t+6,0,side*35);
            place(t+13,1.4f,side*11);
            if(frame==t+19 && !view.road.links[1].node)click(t+19,"Road draft","Join nearest end");
            if(frame==t+25)navigationCheck(view.road.links[1].node==103,"joined Highlands approach");
            acted(t+29,"Road draft","Apply road");
            installed(t+30,t+38,104+n,"Highlands approach");
        }
        snapshot(300,"highlands");
        if(frame==301)view.camera.Dolly(8);
        snapshot(306,"junction");
        if(frame==308)view.camera.Dolly(-4);
        back(304);
        build(309,44.985,.118,106);
        build(342,-30.018,179.941,107);
        choose(375);site(379,-30,180);
        click(395,"Inspector","Draw water");
        click(401,"Water draft","Ocean");
        if(frame==407)view.lake.level=-9;
        acted(411,"Water draft","Apply");
        installed(412,419,108,"Southern coast");
        snapshot(422,"southern");
        back(425);
        build(430,-.044,44.918,109);
        key(462,ImGuiKey_Z);
        if(frame==468)navigationCheck(record(108) && !record(109),"Undo only the last building site");
        key(470,ImGuiKey_Y);
        if(frame==476)navigationCheck(record(109) && record(108),"Redo after visiting distant sites");
        choose(480);site(483,0,45);
        key(497,ImGuiKey_S);
        snapshot(505,"return");
        if(frame==511) {
            navigationCheck(!doc.IsDirty() && planet.geography && planet.geography->Features().size()==10 &&
                record(100) && record(100)->cell && record(108) && record(108)->ocean && record(109),
                "saved three settlements");
            for(auto &[id,p]:original)navigationCheck(record(id)==p.get(),"away edits share untouched Harbour source");
            if(planet.geography)for(auto &[id,p]:planet.geography->Features())
                std::fprintf(stderr,"[Atlas source] %llu %s %zu\n",static_cast<unsigned long long>(id),
                             p->revision.c_str(),p->nodes.size());
            original.clear();
            app.m_quit=true;
        }
        return;
    }
    if(std::string(std::getenv("JUDAS_EDITOR_AUTOTEST_COMMANDS"))=="ocean") {
        choose(12);site(16,0,45);
        click(30,"Inspector","Draw water");
        click(36,"Water draft","Ocean");
        snapshot(42,"draft");
        key(44,ImGuiKey_Z);
        if(frame==50)navigationCheck(view.lake.shape==LakeBrush::Draft::Lake && view.lake.depth==3 &&
                                     !doc.IsDirty(),"Undo draft leaves the ground untouched");
        key(52,ImGuiKey_Y);
        if(frame==58)navigationCheck(view.lake.shape==LakeBrush::Draft::Coastline && view.lake.points.empty() &&
                                     ui.session.waterDirty,"Redo ocean draft");
        click(60,"Water draft","Apply");
        auto sea=[&]{
            auto *o=scene.Find(100);
            return o && o->basicWater && record(100) && record(100)->ocean &&
                   record(100)->nodes.empty() && planet.geography->Pages()==0;
        };
        if(frame==66)navigationCheck(sea(),"Planet ocean without earthwork");
        key(68,ImGuiKey_Z);
        if(frame==74)navigationCheck(!scene.Find(100) && !record(100),"Undo ocean and binding");
        key(76,ImGuiKey_Y);
        if(frame==82)navigationCheck(sea(),"Redo ocean and binding");
        back(85);choose(90,100);
        click(96,"Inspector component properties","Edit water");
        if(frame==103)navigationCheck(view.lake.water==100 && view.lake.geographic &&
            view.lake.shape==LakeBrush::Draft::Coastline && view.lake.depth==50,"Edit the existing sea");
        key(108,ImGuiKey_S);
        snapshot(119,"final");
        if(frame==125){
            navigationCheck(!doc.IsDirty() && sea(),"saved ocean");
            app.m_quit=true;
        }
        return;
    }
    if(std::string(std::getenv("JUDAS_EDITOR_AUTOTEST_COMMANDS"))=="basin") {
        choose(12);site(16,0,45);
        click(30,"Inspector","Draw water");
        drag(38,0,12,7,0);
        click(50,"Water draft","Apply");
        check(57,1,"Basic pond");
        click(62,"Water draft","Advanced");
        click(67,"Water draft","Wind from weather");
        snapshot(70,"grid");
        click(72,"Water draft","Apply");
        auto mode=[&](int at,bool physical,const char *test) {
            if(frame!=at)return;
            auto *o=scene.Find(100);
            auto *p=record(100);
            navigationCheck(p && o && bool(o->fluidVolume)==physical && bool(o->basicWater)!=physical &&
                bool(p->cell)==physical && (!physical || o->fluidVolume->windResponse==1),test);
        };
        check(79,1,"same owner");
        mode(79,true,"geographic grid and wind");
        key(82,ImGuiKey_Z);mode(88,false,"Undo grid and seed");
        key(90,ImGuiKey_Y);mode(97,true,"Redo physical pond");
        back(100);choose(104);
        click(108,"Inspector","Draw water");
        click(112,"Water draft","Advanced");
        drag(117,25,10,5,0);
        click(128,"Water draft","Apply");
        check(134,2,"second physical lake");
        back(136);choose(140);
        click(144,"Inspector","Draw water");
        drag(150,-24,12,6,0);
        click(162,"Water draft","Apply");
        check(170,3,"independent Basic alongside grids");
        back(173);choose(178,100);
        click(184,"Inspector component properties","Edit water");
        if(frame==190)navigationCheck(view.lake.water==100 && view.lake.geographic &&
           view.lake.mode==LakeBrush::Draft::Mode::Advanced,"Edit water returns to grid");
        click(192,"Water draft","Basic");
        click(198,"Water draft","Apply");
        mode(204,false,"Basic restores the outline");
        key(208,ImGuiKey_Z);mode(215,true,"Undo Basic");
        key(220,ImGuiKey_S);
        snapshot(230,"final");
        if(frame==235){
            std::set<unsigned> faces;
            if(auto *p=record(100))for(auto &n:p->nodes)faces.insert(n.face);
            navigationCheck(!doc.IsDirty() && faces.count(0) && faces.count(4) &&
                          record(101) && record(101)->cell && record(102) && !record(102)->cell,
                          "saved physical seam");
            original.clear();app.m_quit=true;
        }
        return;
    }
    if(cave) {
        click(33,"Inspector","Planet brushes");
        choose(12);
        site(16,0,45);
        click(30,"Inspector","Sculpt across planet");
        click(35,"Inspector","Excavate");
        auto assets=[&] {
            std::map<SceneObjectId,std::string> result;
            for(auto &o:scene.Objects())if(o.landscape)result[o.id]=o.landscape->asset;
            return result;
        };
        auto emptyAtCentre=[&] {
            const auto centre=basis.axis*(planet.radius+2.12);
            for(auto &[_,asset]:assets()) {
                auto *record=ui.assets->Find(asset);
                TerrainV2::AssetPages pages;
                TerrainV2::Source source;
                std::string why;
                if(!record || !pages.Open(record->path,why) || !pages.ReadAll(source,why))return false;
                const auto &chart=*source.chart;
                auto local=glm::inverse(chart.ModelRotation())*(centre-chart.ModelOrigin());
                if(TerrainV2::Density(source,glm::vec3(chart.ChartPoint(local)))<.5)return false;
            }
            return !assets().empty();
        };
        static std::map<SceneObjectId,std::string> tunnel,filled;
        if(frame==40){
            navigationCheck(ui.session.stampLayer==-5,"excavation from Inspector");
            ui.session.volumeDepth=-2.12;
            ui.session.volumeRadius=2.38;
        }
        if(frame==41 || frame==43 || frame==45)pointer(0,0,frame==43?1:-1);
        if(frame==46 || frame==47)ImGui::GetIO().AddKeyEvent(ImGuiKey_Escape,frame==46);
        if(frame==48)pointer(0,0,0);
        if(frame==51)navigationCheck(assets().empty() && !doc.IsDirty(),"cancel no hidden patch");
        click(53,"Inspector","Sculpt across planet");
        if(frame==57 && ui.session.stampLayer!=-5)click(57,"Inspector","Excavate");
        drag(64,-12,0,24,0);
        if(frame==76){
            tunnel=assets();
            std::fprintf(stderr,"[Tunnel] %zu patches | %s\n",tunnel.size(),ui.status.c_str());
            navigationCheck(tunnel.size()==4 && emptyAtCentre() && doc.IsDirty(),"one cut opens all four patches");
        }
        snapshot(77,"cut");
        key(79,ImGuiKey_Z);
        if(frame==84)navigationCheck(assets().empty(),"one undo removes all four patches");
        key(86,ImGuiKey_Y);
        if(frame==91)navigationCheck(assets()==tunnel,"redo restores identical cave assets");
        choose(93);
        if(frame==95 && ui.session.active==EditorToolSession::Select)click(95,"Inspector","Sculpt across planet");
        click(100,"Inspector","Fill rock");
        if(frame==104){
            navigationCheck(ui.session.stampLayer==-6,"fill from Inspector");
            ui.session.volumeDepth=3.88;
        }
        place(107,0,0);
        if(frame==115){
            filled=assets();
            navigationCheck(filled.size()==4 && filled!=tunnel && !emptyAtCentre(),"rock closes through-cut");
        }
        key(117,ImGuiKey_Z);
        if(frame==122)navigationCheck(assets()==tunnel && emptyAtCentre(),"undo fill restores cave");
        key(124,ImGuiKey_Y);
        if(frame==129)navigationCheck(assets()==filled && !emptyAtCentre(),"redo rock stays ordered");
        key(131,ImGuiKey_Z);
        if(frame==137 || frame==138)ImGui::GetIO().AddKeyEvent(ImGuiKey_Escape,frame==137);
        if(frame==141 && !tunnel.empty()){
            doc.Select(tunnel.begin()->first);
            std::string error;
            navigationCheck(!doc.DeleteSelection(error,ui.assets) && error.find("split a cave")!=std::string::npos &&
                            assets()==tunnel,"cannot delete only one side of an excavation");
        }
        choose(143);
        key(147,ImGuiKey_S);
        snapshot(155,"saved");
        if(frame==160){
            navigationCheck(!doc.IsDirty() && assets()==tunnel && emptyAtCentre(),"Tunnel saved");
            tunnel.clear();filled.clear();app.m_quit=true;
        }
        return;
    }
    if(ridge){
        auto state=[&](int t,int n,const char *what){
            if(frame!=t)return;
            std::fprintf(stderr,"[Ridge %d] %s | %s | %llu %zu points %d %d/%d\n",frame,
                ui.status.c_str(),view.road.message.c_str(),view.road.object,view.road.points.size(),
                view.road.layout,ui.session.roadDirty,view.road.selected);
            navigationCheck(planet.geography && planet.geography->Features().size()==size_t(n) &&
                            record(1099+n) && !ui.session.roadDirty,what);
        };
        choose(12);
        site(16,45,0);
        if(frame==27)view.camera.Dolly(-4);
        click(30,"Inspector","Draw road");
        click(36,"Road draft","Crossroads");
        place(42,1.4f,0);
        click(51,"Road draft","Grade ground under road");
        click(55,"Road draft","Apply & grade");
        state(62,1,"one graded cross-face junction");
        snapshot(63,"junction");
        for(int n=0;n<4;++n){
            const int t=66+42*n;
            // Return to the planet for the first approach, so the end
            // really is picked in a different local frame from the node.
            if(!n){
                back(t);choose(t+4);
                click(t+8,"Inspector","Draw road");
            }else click(t+8,"Road draft","Start another road or junction");
            float x=n==2?1:n==3?-1:0,z=n==0?1:n==1?-1:0;
            place(t+14,39*x,(n==1?55:34)*z);
            place(t+21,1.4f+11*x,11*z);
            if(frame==t+27 && !view.road.links[1].node)click(t+27,"Road draft","Join nearest end");
            if(frame==t+30){
                if(!view.road.links[1].node)std::fprintf(stderr,"[Ridge] join: %s\n",view.road.message.c_str());
                navigationCheck(view.road.links[1].node==1100 && record(1100) &&
                                view.road.frame==record(1100)->frame,"explicit geographical Join");
            }
            click(t+32,"Road draft","Apply road");
            state(t+39,2+n,"installed connected approach");
        }
        snapshot(234,"before");
        back(236);choose(241,1100);
        click(247,"Inspector component properties","Edit road");
        static std::string prior,final;
        if(frame==253 && planet.geography)prior=planet.geography->Encode();
        if(frame==252)view.camera.Dolly(4);
        drag(255,1.4f,0,-1.4f,0);
        click(268,"Road draft","Apply & grade");
        state(275,5,"moved junction, retained all approaches");
        if(frame==275 && planet.geography){
            final=planet.geography->Encode();
            for(unsigned i=1100;i<=1104;++i)
                navigationCheck(record(i) && prior.find(record(i)->revision)==std::string::npos,
                                "all five source revisions replaced");
        }
        key(279,ImGuiKey_Z);
        if(frame==285)navigationCheck(planet.geography && planet.geography->Encode()==prior,"one Undo restored all ports");
        key(288,ImGuiKey_Y);
        if(frame==294)navigationCheck(planet.geography && planet.geography->Encode()==final,"one Redo restored network");
        snapshot(295,"after");
        back(297);choose(301);
        site(305,45,2.2);
        click(317,"Inspector","Building foundation","Go to a place");
        auto pad=[&](int at,const char *label){
            if(frame==at)if(auto *w=ImGui::FindWindowByName("Inspector")){
                auto tree=ImHashStr("Building foundation",0,w->GetID("Go to a place"));
                ImGui::ActivateItemByID(ImHashStr(label,0,tree));
            }
        };
        pad(324,"Level ground beneath base");
        pad(330,"Place foundation");
        if(frame==334){
            navigationCheck(planet.geography && planet.geography->Encode()==final && !record(1105) &&
                 ui.status.find("foundation")!=std::string::npos,"foundation on an ungraded approach rejected");
            ui.session.site.longitude=3.9;
        }
        pad(337,"Place foundation");
        state(343,6,"level foundation on the seam");
        snapshot(343,"foundation");
        if(frame==343)navigationCheck(record(1105) && record(1105)->foundation && record(1105)->nodes.size()>100,
                                      "foundation owns graded footprint");
        key(345,ImGuiKey_Z);
        if(frame==349)navigationCheck(planet.geography && planet.geography->Encode()==final,"building undo preserved network");
        key(352,ImGuiKey_Y);
        key(360,ImGuiKey_S);
        if(frame==371){
            navigationCheck(!doc.IsDirty() && record(1105),"Ridge saved");
            if(planet.geography)for(auto &[id,p]:planet.geography->Features()){
                std::set<unsigned> faces;
                for(auto n:p->nodes)faces.insert(n.face);
                if(id==1100 || id==1105)navigationCheck(faces.size()==2 && faces.count(2) && faces.count(4),
                                                       "shared +Y/+Z ground");
                std::fprintf(stderr,"[Ridge revision] %llu %s %zu nodes %zu faces\n",
                       (unsigned long long)id,p->revision.c_str(),p->nodes.size(),faces.size());
            }
            app.m_quit=true;
        }
        return;
    }
    if(corner) {
        choose(12);
        site(16,glm::degrees(std::asin(1./std::sqrt(3.))),45);
        auto at=[&](float x,float z) {
            return glm::normalize(basis.Basis()*glm::dvec3(x,planet.radius,z));
        };
        auto height=[&](float x,float z){return PlanetSurface(planet).HeightAt(at(x,z));};
        static std::shared_ptr<const PlanetGeography> beforePaint,painted,raised;
        if(frame==11){beforePaint.reset();painted.reset();raised.reset();}
        click(30,"Inspector","Sculpt across planet");
        if(frame==34)ui.session.stampRadius=7;
        if(frame==36 || frame==38 || frame==40)pointer(0,0,frame==38?1:-1);
        if(frame==41 || frame==42)ImGui::GetIO().AddKeyEvent(ImGuiKey_Escape,frame==41);
        if(frame==43)pointer(0,0,0);
        if(frame==47)navigationCheck(!doc.IsDirty() && ui.session.stampPath.empty() &&
                       ui.session.active==EditorToolSession::Select,"cancel before first stroke");
        // Time the actual route from mouse event submission to the first
        // editor frame that can observe a preview or a published revision.
        static Uint64 pressed=0,released=0;
        static std::shared_ptr<const PlanetGeography> prior;
        auto brush=[&](int start,int end,const char *label) {
            if(frame<start || frame>end+3)return;
            const auto now=SDL_GetPerformanceCounter();
            auto elapsed=[&](Uint64 t) {
                return 1000.*double(now-t)/double(SDL_GetPerformanceFrequency());
            };
            if(frame==start) {
                pressed=now;
                released=0;
                prior=planet.geography;
            }
            if(pressed && !ui.session.stampPath.empty()) {
                std::fprintf(stderr,"[Atlas brush] %s preview %.3f ms\n",label,elapsed(pressed));
                pressed=0;
            }
            if(frame==end)released=now;
            if(released && planet.geography!=prior) {
                std::fprintf(stderr,"[Atlas brush] %s publish %.3f ms\n",label,elapsed(released));
                released=0;
                prior.reset();
            }
            if(frame==end+3)navigationCheck(!pressed && !released,"observed brush preview and publication");
        };
        brush(57,63,"raise");
        brush(78,80,"lower");
        brush(94,96,"smooth");
        brush(113,119,"flatten");
        brush(134,140,"paint");
        click(49,"Inspector","Sculpt across planet");
        drag(55,-12,0,24,0);
        auto &g=planet.geography;
        if(frame==68) {
            raised=g;
            navigationCheck(doc.IsDirty() && g && height(0,0)>1.9 && height(0,0)<=2.00001,
                            "sweep reaches three-way corner");
            for(unsigned f:{0,2,4})
                navigationCheck(g && !g->GroundRevision({f,0,0,0}).empty(),"published incident face");
            std::fprintf(stderr,"[corner] raise %.4f %s\n",height(0,0),ui.status.c_str());
        }
        click(68,"Inspector","Planet brushes");
        click(70,"Inspector","Lower");
        if(frame==73)ui.session.stampHeight=.4;
        place(76,-9,0);
        if(frame==84)navigationCheck(height(-9,0)<1.82 && height(-9,0)>1.45 && height(0,0)>1.9,"lower one side only");
        click(86,"Inspector","Smooth");
        place(92,0,0);
        if(frame==101)navigationCheck(height(0,0)>1.3 && height(0,0)<1.91 && g!=raised,"smooth from frozen neighbours");
        click(104,"Inspector","Flatten");
        drag(111,0,0,11,0);
        if(frame==123){
            beforePaint=g;
            navigationCheck(std::abs(height(9,0)-height(0,0))<.1 && height(9,0)<1.95,"flatten follows first altitude");
            std::fprintf(stderr,"[corner] level %.4f right %.4f left %.4f %s\n",
                         height(0,0),height(9,0),height(-9,0),ui.status.c_str());
        }
        click(126,"Inspector","Paint globe");
        drag(132,-13,0,26,0);
        if(frame==145) {
            painted=g;
            for(unsigned f:{0,2,4})
                navigationCheck(g && beforePaint && g->HasPaint({f,0,0,0}) &&
                                g->GroundRevision({f,0,0,0})==beforePaint->GroundRevision({f,0,0,0}),
                                "pigment on all three faces without disturbing heights");
            navigationCheck(PlanetPaintWeights(planet,basis.axis).y>.96f,"visible centre layer");
            std::fprintf(stderr,"[corner] %zu pages, %.4f painted %s\n",g?g->GroundPages():0,
                         double(PlanetPaintWeights(planet,basis.axis).y),ui.status.c_str());
        }
        key(148,ImGuiKey_Z);
        if(frame==155)navigationCheck(beforePaint && g==beforePaint && !PlanetGeography::Painted(planet),"undo whole corner in one gesture");
        key(157,ImGuiKey_Y);
        if(frame==164)navigationCheck(painted && g==painted,"redo restores same painted revision");
        if(frame==167 || frame==168)ImGui::GetIO().AddKeyEvent(ImGuiKey_Escape,frame==167);
        key(172,ImGuiKey_S);
        snapshot(184,"corner");
        if(frame==186) {
            navigationCheck(!doc.IsDirty() && g && g==painted && ui.session.active==EditorToolSession::Select,
                            "saved three-face corner");
            beforePaint.reset();painted.reset();raised.reset();
            app.m_quit=true;
        }
        return;
    }
    if(frame==11)original.clear();
    choose(12); site(16,0,45);
    snapshot(29,"start");
    click(30,"Inspector","Draw water");
    drag(38,0,13,8,0);
    snapshot(48,"outline");
    click(50,"Water draft","Apply");
    check(57,1,"first pond across cube seam");
    back(59);choose(63);
    click(67,"Inspector","Draw road");
    place(74,-35,-11);place(81,0,-6);place(88,35,-11);
    click(96,"Road draft","Grade ground under road");
    snapshot(100,"grade");
    click(102,"Road draft","Apply & grade");
    check(111,2,"independent curved grade across two faces");
    back(115);choose(119);
    click(124,"Inspector","Draw water");
    drag(133,23,13,6,0);
    click(144,"Water draft","Apply");
    check(152,3,"second pond");
    snapshot(158,"harbour");
    back(161);choose(168);
    site(176,-30,180);
    click(189,"Inspector","Draw water");
    drag(197,0,0,7,0);
    click(209,"Water draft","Apply");
    check(218,4,"distant authored pond on a third face");
    snapshot(222,"distant");
    back(225);choose(231);
    site(237,0,45);
    choose(251,100);
    click(257,"Inspector component properties","Edit water");
    if(frame==264)navigationCheck(view.lake.water==100 && view.lake.geographic && ui.session.active==EditorToolSession::Body,"reopened the first pond by owner");
    drag(267,0,13,23,0);
    click(281,"Water draft","Apply");
    check(288,4,"overlap rejected before publication");
    if(frame==288)navigationCheck(ui.session.waterDirty && view.lake.message.find("overlap")!=std::string::npos &&
                                 original[100].get()==record(100),"conflict leaves original pond and draft");
    snapshot(289,"conflict");
    key(291,ImGuiKey_Z);
    if(frame==298)navigationCheck(!ui.session.waterDirty && record(103),"Undo only the conflicting gesture");
    drag(301,0,13,-4,1);
    click(312,"Water draft","More water settings");
    click(317,"Water draft","Move or resize outline");
    click(322,"Water draft","Shrink 10%");
    click(327,"Water draft","Apply");
    check(335,4,"revised first bed, other sources intact");
    static std::string revised;
    if(frame==335 && record(100) && original[100]) {
        auto &a=*record(100);
        const auto* tiles=view.planetPreview.Cached(3);
        if(tiles)std::fprintf(stderr,"[Harbour preview] retained=%zu rebuilt=%zu\n",
                              tiles->RetainedPreviewTiles(),tiles->RebuiltPreviewTiles());
        navigationCheck(tiles && tiles->RetainedPreviewTiles() && tiles->RebuiltPreviewTiles(),
                        "edited bed reused unaffected preview meshes");
        revised=a.revision;
        navigationCheck(!ui.session.waterDirty && revised!=original[100]->revision &&
                        a.local.x<original[100]->local.x-3 && a.halfExtents.x<.91f*original[100]->halfExtents.x,
                        "moved and shrank first pond");
    }
    key(339,ImGuiKey_Z);
    check(345,4,"Undo preserves both ponds and distant revision");
    if(frame==345)navigationCheck(original[100].get()==record(100),"original bed returned");
    key(348,ImGuiKey_Y);
    check(355,4,"Redo preserves both ponds and distant revision");
    if(frame==355)navigationCheck(record(100) && revised==record(100)->revision,"revised bed returned");
    key(359,ImGuiKey_S);
    snapshot(370,"final");
    if(frame==372) {
        navigationCheck(!doc.IsDirty() && record(103) && record(100),"saved Harbour");
        if(planet.geography)for(auto &[id,p]:planet.geography->Features()){
            std::set<unsigned> faces;
            for(auto n:p->nodes)faces.insert(n.face);
            if(id==100 || id==101)navigationCheck(faces.size()==2 && faces.count(0) && faces.count(4),"canonical +X/+Z seam");
            if(id==103)navigationCheck(faces.size()==1 && faces.count(5),"distant -Z face");
            std::fprintf(stderr,"[Harbour revision] %llu %s %zu nodes %zu faces\n",
                         (unsigned long long)id,p->revision.c_str(),p->nodes.size(),faces.size());
        }
        original.clear();
        app.m_quit=true;
    }
}
