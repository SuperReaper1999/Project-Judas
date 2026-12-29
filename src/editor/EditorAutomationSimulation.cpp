#include "../authoring/AuthoringDocument.h"
#include "AnimationTimeline.h"
#include "AssetBrowserPanel.h"
#include "AuthoringJSON.h"
#include "ComponentEditors.h"
#include "EditorApplication.h"
#include "EditorAutomation.h"
#include "EditorContext.h"
#include "EditorScriptWorkflow.h"
#include "RoadJunction.h"
#include "LakeBrush.h"
#include "EngineHost.h"
#include "InteractivePlay.h"
#include "ModAuthoring.h"
#include "ModelCook.h"
#include "PerformanceProfiler.h"
#include "Prefab.h"
#include "RetargetPanel.h"
#include "RuntimeWorld.h"
#include "SceneSerialization.h"
#include "SceneFingerprint.h"
#include "SceneSession.h"
#include "ScreenshotWriter.h"
#include "ScriptTools.h"
#include "SpriteSheetEditor.h"
#include "TerrainV2Editor.h"
#include "TilemapEditor.h"
#include "UtilityAIEditor.h"
#include "WorldStreaming.h"
#include "imgui.h"
#include "imgui_internal.h"
#include <SDL2/SDL.h>
#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <memory>
#include <string>
#include <thread>
#include <unordered_set>
#include <vector>

namespace fs = std::filesystem;
void EditorAutomation::RunSimulationChecks(EditorRequests &deferredRequests) {
    auto &io = ImGui::GetIO();
    const std::string prefix = autotest;
    // A content-browser review remains in Edit long enough to observe real
    // asynchronous previews after ordinary scene-resource startup work.
    const bool browserReview = std::getenv("JUDAS_EDITOR_AUTOTEST_BROWSER_DIR") != nullptr;
    if (browserReview && autotestFrame == 140) {
        screenshot(prefix + ".assets-ready.png");
        const auto browser = app.m_panels.assetBrowser;
        std::fprintf(stderr, "[editor autotest] idle browser: active=%u pending=%u blocking=%d jobs=%d\n",
            browser && browser->thumbnails ? browser->thumbnails->ActiveCount() : 0,
            browser && browser->thumbnails ? browser->thumbnails->PendingCount() : 0,
            int(host.Resources().BlockingMode()), int(host.Resources().Jobs() != nullptr));
        return;
    }
    // Opt-in M56 diagnostic interaction; ordinary Play timing/state is unchanged.
    if (std::getenv("JUDAS_EDITOR_AUTOTEST_PROFILER")) {
        if (autotestFrame == 23)
            io.AddKeyEvent(ImGuiKey_F8, true);
        if (autotestFrame == 24)
            io.AddKeyEvent(ImGuiKey_F8, false);
        if (autotestFrame == 28) {
            auto frames = PerformanceProfiler::Get().Timeline();
            profilerFrozenFrame = frames.empty() ? 0 : frames.back().id;
            profilerFrozenSteps = app.m_playSession.play->FixedStepsSinceReset();
            PerformanceProfiler::Get().Freeze(true);
        }
        if (autotestFrame == 40) {
            auto frames = PerformanceProfiler::Get().Timeline();
            bool ok = profilerFrozenFrame && !frames.empty() && frames.back().id == profilerFrozenFrame &&
                      app.m_playSession.play->FixedStepsSinceReset() > profilerFrozenSteps &&
                      !app.m_playSession.play->IsPaused() && !window.IsMouseCaptured() &&
                      app.m_playSession.world->pointerCapture;
            std::fprintf(stderr,
                         "[editor autotest] live cursor + frozen capture while simulation continues: %s\n",
                         ok ? "PASS" : "FAIL");
            PerformanceProfiler::Get().Freeze(false);
            app.m_panels.showProfiler = false;
        }
        if (autotestFrame == 43) {
            std::fprintf(stderr, "[editor autotest] closing profiler restores capture: %s\n",
                         window.IsMouseCaptured() ? "PASS" : "FAIL");
            app.m_panels.profilerInspect = false;
            app.m_panels.showProfiler = true;
        }
    }
    if (autotestFrame == 5) {
        if (std::getenv("JUDAS_EDITOR_AUTOTEST_AUTHORING")) {
            app.m_panels.showWorldBuilding = true;
            app.m_panels.showUIDocument = true;
            app.m_panels.uiCanvasPreview = true;
            for (auto &[id, record] : app.m_host->Assets().Records())
                if (record.type == AssetType::UI) {
                    app.m_panels.browserSelection = id;
                    break;
                }
            if (const char *locale = std::getenv("JUDAS_EDITOR_AUTOTEST_AUTHORING_LOCALE"))
                app.m_panels.previewLocale = locale;
            auto &objects = app.m_document.GetScene().Objects();
            if (objects.size() > 2) {
                app.m_document.Select(objects[0].id);
                app.m_document.Select(objects[2].id, true);
                std::string error;
                bool edited =
                    app.m_document.BatchTransform({.25f, 0, 0}, {1, 0, 0, 0}, {1, 1, 1}, error, true, true);
                app.m_document.Undo();
                std::string restored;
                SaveSceneToString(app.m_document.GetScene(), restored);
                std::fprintf(stderr, "[editor autotest] shared authoring batch + undo %s: %s\n",
                             edited && restored == autotestBaseline ? "PASS" : "FAIL", error.c_str());
            }
        }
        if (std::getenv("JUDAS_EDITOR_AUTOTEST_STREAMING"))
            app.m_panels.worldPreview = true;
        if (!app.m_document.GetScene().Objects().empty())
            app.m_document.Select(app.m_document.GetScene().Objects().front().id);
        if (const char *selection = std::getenv("JUDAS_EDITOR_AUTOTEST_SELECT")) {
            char *end = nullptr;
            const auto id = std::strtoull(selection, &end, 10);
            if (end != selection && *end == '\0' && app.m_document.GetScene().Find(id))
                app.m_document.Select(id);
            else
                navigationCheck(false, "requested visual-review selection exists");
        }
        if (const char *directory = std::getenv("JUDAS_EDITOR_AUTOTEST_BROWSER_DIR")) {
            if (!app.m_panels.assetBrowser) app.m_panels.assetBrowser = std::make_shared<EditorAssetBrowserState>();
            app.m_panels.assetBrowser->projectRoot = app.m_project.RootDir();
            app.m_panels.assetBrowser->directory = directory;
            app.m_panels.assetSearch.clear();
            app.m_panels.assetBrowser->grid = true;
        }
        DebugViewOptions all;
        all.collisionShapes = all.playerCapsule = all.contacts = all.gravity = all.frameAxes = all.lights =
            all.lifecycle = all.terrainNormals = all.waterBounds = all.atmosphere =
                true;
        app.m_panels.debug =
            polishAutotest || pickingAutotest || workspaceAutotest
                ? DebugViewOptions{}
                : all;
        app.m_panels.showProfiler = !std::getenv("JUDAS_EDITOR_AUTOTEST_NEW_2D") &&
                                    !std::getenv("JUDAS_EDITOR_AUTOTEST_AUTHORING") &&
                                    !retargetAutotest && !polishAutotest &&
                                    !pickingAutotest && !workspaceAutotest;
    } else if (autotestFrame == 10) {
        // Duplicate + undo must leave the scene exactly as authored.
        const SceneObjectId selected = app.m_document.Selected();
        if (selected != kInvalidSceneObjectId) {
            const SceneObjectId copy = DuplicateObject(app.m_document, selected);
            std::string afterDuplicate;
            SaveSceneToString(app.m_document.GetScene(), afterDuplicate);
            app.m_document.Undo();
            std::string afterUndo;
            SaveSceneToString(app.m_document.GetScene(), afterUndo);
            std::fprintf(stderr, "[editor autotest] duplicate created id %llu: scene %s; undo restores: %s\n",
                         static_cast<unsigned long long>(copy),
                         afterDuplicate != autotestBaseline ? "CHANGED" : "unchanged(!)",
                         afterUndo == autotestBaseline ? "IDENTICAL" : "DIFFERENT");
            app.m_document.Select(selected);
        }
    } else if (autotestFrame == 15 && std::getenv("JUDAS_EDITOR_AUTOTEST_RUN")) {
        // Launch the runtime on the project exactly as Run project
        // does; with JUDAS_TEST_SCRIPT inherited, the child runs the
        // harness on the startup scene and exits by itself.
        std::string message;
        const bool launched = app.RunProject(message);
        std::fprintf(stderr, "[editor autotest] run project: %s: %s\n", launched ? "LAUNCHED" : "FAILED",
                     message.c_str());
    } else if (autotestFrame == 20) {
        screenshot(prefix + ".edit.png");
        if (std::getenv("JUDAS_EDITOR_AUTOTEST_STREAMING"))
            std::fprintf(stderr, "[editor autotest] additive preview: %s (%zu sources)\n",
                         !app.m_sceneViewport.regionPreview.empty() ? "PASS" : "FAIL",
                         app.m_sceneViewport.regionPreview.size());
        std::fprintf(stderr, "[editor autotest] edit frame: %u draw calls, %u triangles, %u debug lines\n",
                     app.m_panels.profiler.drawCalls, app.m_panels.profiler.triangles,
                     app.m_panels.profiler.debugLines);
        if (!browserReview) deferredRequests.play = true;
    } else if (autotestFrame == 140) {
        screenshot(prefix + ".play.png");
        if (std::getenv("JUDAS_EDITOR_AUTOTEST_STREAMING")) {
            std::string error;
            auto *stream =
                app.m_playSession.world->SceneControl()->Streaming(*app.m_playSession.world, error);
            std::fprintf(stderr, "[editor autotest] shared world additive activation: %s\n",
                         stream && stream->Resolve("gallery-0", 100) ? "PASS" : "FAIL");
        }
        const ProfilerData &p = app.m_panels.profiler;
        std::fprintf(
            stderr,
            "[editor autotest] play frame: %d steps, step %.3f ms, %zu bodies, %zu contacts, %u draw "
            "calls, %u triangles, %u shadow passes, %u lights, %u debug lines\n",
            p.fixedStepsThisFrame, p.fixedStepMilliseconds, p.physicsBodies, p.contacts, p.drawCalls,
            p.triangles, p.shadowPasses, p.dynamicLights, p.debugLines);
        std::fprintf(stderr,
                     "[editor autotest] resources: %zu meshes, %zu textures, hits "
                     "%llu, misses %llu, failed %zu, uploads %llu, resident %llu bytes\n",
                     p.resources.loadedMeshes, p.resources.loadedTextures,
                     p.resources.hits, p.resources.misses, p.resources.failed, p.resources.uploads,
                     static_cast<unsigned long long>(p.resources.bytesResident));
        std::fprintf(stderr,
                     "[editor autotest] jobs: %u workers, %llu completed, %llu failed, %llu cancelled\n",
                     p.jobs.workers, p.jobs.completed, p.jobs.failed, p.jobs.cancelled);
        deferredRequests.stop = true;
    } else if (autotestFrame == 150) {
        std::string after;
        SaveSceneToString(app.m_document.GetScene(), after);
        std::fprintf(stderr, "[editor autotest] authored scene after play/stop is %s\n",
                     after == autotestBaseline ? "IDENTICAL" : "DIFFERENT");
        std::string e;
        const bool saved = SaveSceneToFile(app.m_document.GetScene(), prefix + ".saved.judas", e);
        std::fprintf(stderr, "[editor autotest] save %s\n", saved ? "ok" : e.c_str());
        app.m_quit = true;
    }
}

// Optional extension of the normal toolbar cycle. The external test owns a
// disposable project. It edits ordinary source files and requests real UI
// actions. Nothing here loads code, writes state or calls the compiler.
void EditorAutomation::BeginDebuggerCheck(const std::string &prefix) {
    auto &tools = *app.m_scriptTools;
    std::ifstream request(prefix + ".debug");
    if (!request) return;
    std::string file;
    int line = 0;
    std::getline(request, file);
    request >> line;
    debuggerCheck = true;
    debuggerStops = editorReloads = 0;
    awaitingCompile = false;
    tools.enabled = tools.preserve = true;
    tools.points = {{file, line, true}};
    tools.stoppedFrame = [this, prefix](const ScriptDebugStop &stop, unsigned frame) {
        if (!frame) {
            std::fprintf(stderr, "[editor debug] stop %d owner=%llu/%llu frames=%zu\n", debuggerStops,
                         (unsigned long long)stop.entity, (unsigned long long)stop.slot, stop.frames.size());
            for (const auto &f : stop.frames)
                std::fprintf(stderr, "[editor debug] %s:%d:%d %s variables=%zu snapshot=%d\n",
                             f.file.c_str(), f.line, f.column, f.function.c_str(), f.variables.size(), f.sourceKnown);
            app.m_scriptTools->points.clear();
        }
        if (frame == 4) {
            if (debuggerStops==1) screenshot(prefix + ".stopped.png");
            const char *actions[] = {"Step into (F11)", "Step over (F10)", "Step out", "Continue (F5)"};
            ImGui::ActivateItemByID(ImGui::GetID(actions[std::min(debuggerStops, 3)]));
            ++debuggerStops;
        }
        if (frame == 240) {
            navigationCheck(false, "debugger button resumes execution");
            SDL_Event close{};
            close.type = SDL_QUIT;
            SDL_PushEvent(&close);
        }
    };
}
bool EditorAutomation::RunReloadCheck(const std::string &prefix) {
    auto &tools = *app.m_scriptTools;
    auto *scripts = app.m_playSession.world->Scripts();
    if (playFrame == 32) {
        navigationCheck(debuggerStops == 4, "breakpoint, Step into, Step over and Step out");
        app.m_panels.showScriptTools = true;
        std::fprintf(stderr, "[editor debug] ready\n");
    }
    if (playFrame % 5 == 0) std::fflush(stdout);
    if (scripts && scripts->ReloadPending()) {
        awaitingCompile = true;
        return true;
    }
    if (awaitingCompile) {
        std::fprintf(stderr, "[editor debug] reload %d %s\n", editorReloads++, tools.status.c_str());
        awaitingCompile = false;
    }
    if (fs::exists(prefix + ".done")) {
        tools.stoppedFrame = {};
        tools.enabled = debuggerCheck = false;
        return false;
    }
    if (fs::exists(prefix + ".reload-" + std::to_string(editorReloads))) {
        if (auto *panel = ImGui::FindWindowByName("JudasJS developer tools")) {
            if (!panel->WasActive || panel->Hidden)
                ImGui::SetWindowFocus(panel->Name);
            else
                ImGui::ActivateItemByID(panel->GetID("Reload scripts"));
        }
    }
    return true;
}

// Marker files authorize the next click, never a path to execute.
void EditorAutomation::RunPlayCycle() {
    if (autotestFrame < 12 || app.m_playSession.Preparing())
        return;
    const std::string prefix = std::string(autotest) + "." + std::to_string(playCycle);
    if(!playFrame && fs::exists(prefix+".diffuse")){RunDiffuseCheck(prefix);return;}
    if(!playFrame && fs::exists(prefix+".water-mode")){
        EditorRequests requests;
        auto ctx=app.Context(requests);
        auto& doc=ctx.document;
        auto& scene=doc.GetScene();
        std::string action,error;
        std::ifstream(prefix+".water-mode")>>action;
        using Brush=LakeBrush::Draft;
        Brush d;
        bool creating=action=="basic";
        bool checking=action=="check";
        bool ok=true;
        if(creating){
            d.shape=Brush::Coastline;d.terrain=50;
            d.points={{-28,2},{-10,4},{-4,8},{8,8},{18,2},{28,6}};
            d.depth=4;d.bank=6;d.cell=2;
        }else{
            doc.Select(50);
            ok=LakeBrush::Load(d,ctx,error) && d.water==999 && d.shape==Brush::Coastline &&
                d.reaches.size()==5 && d.cell==2 && d.points[2].y==8;
        }
        if(ok && action=="advanced"){
            auto revision=d.revision;
            d.mode=Brush::Mode::Advanced;
            d.cell=.125f;
            ok=!LakeBrush::Apply(d,ctx,error) && error.find("262144")!=std::string::npos &&
               scene.Find(50)->landscape->asset==revision && scene.Find(999)->basicWater.has_value();
            std::fprintf(stderr,"[water budget] %s\n",error.c_str());
            d.cell=2;error.clear();
        }
        if(ok && action=="back"){
            ok=d.mode==Brush::Mode::Advanced && scene.Find(999)->fluidVolume.has_value();
            d.mode=Brush::Mode::Basic;
        }
        if(ok && !checking)ok=LakeBrush::Apply(d,ctx,error);
        if(ok && action=="advanced"){
            doc.Undo();
            ok=scene.Find(999)->basicWater.has_value() && !scene.Find(999)->fluidVolume;
            doc.Redo();
            ok=ok && scene.Find(999)->fluidVolume.has_value() && !scene.Find(999)->basicWater;
        }
        if(ok){
            int grids=0,patches=0;
            for(auto id:d.reaches){
                auto* o=scene.Find(id);
                if(!o){ok=false;break;}
                grids+=bool(o->fluidVolume);patches+=bool(o->basicWater);
            }
            ok=ok && (d.mode==Brush::Mode::Advanced?(grids==1 && !patches):(!grids && patches==5));
        }
        if(ok && !checking)ok=SaveSceneToFile(scene,prefix+".saved.judas",error);
        if(ok && action=="advanced"){
            auto& other=scene.CreateObject("Independent Basic basin");
            other.transform.position={38,0,-12};
            other.basicWater.emplace();
            other.basicWater->halfExtents={5,4,10};
            ok=SaveSceneToFile(scene,prefix+".both.judas",error);
        }
        std::fprintf(stderr,"[water mode] %s %s %s\n",action.c_str(),ok?"PASS":"FAIL",error.c_str());
        navigationCheck(ok,"Water Brush mode round trip");
        if(!ok || !checking){app.m_quit=true;return;}
    }
    if (!playFrame && (fs::exists(prefix+".coast-new") || fs::exists(prefix+".coast-edit") ||
                       fs::exists(prefix+".coast-check"))) {
        EditorRequests requests;
        auto ctx=app.Context(requests);
        auto& doc=ctx.document;
        std::string error;
        LakeBrush::Draft coast;
        bool creating=fs::exists(prefix+".coast-new");
        bool checking=fs::exists(prefix+".coast-check");
        bool ok=true;
        if(creating){
            coast.shape=LakeBrush::Draft::Coastline;
            coast.terrain=50;
            coast.points={{-28,10},{-10,8},{-3,14},{6,14},{15,10},{28,15}};
            coast.depth=4;coast.bank=5;coast.level=.25f;
        }else{
            doc.Select(50);
            ok=LakeBrush::Load(coast,ctx,error) && coast.shape==LakeBrush::Draft::Coastline &&
                coast.edge==0 && coast.reaches.size()==5 && coast.depth==(checking?2.5f:4.f);
            if(!checking){
                for(auto& p:coast.points)p.y-=6;
                coast.depth=2.5f;coast.level=0;
            }
        }
        auto previous=coast.revision;
        if(ok && !checking)ok=LakeBrush::Apply(coast,ctx,error);
        if(ok && !checking && !creating){
            doc.Undo();
            doc.Select(50);
            LakeBrush::Draft old,restored;
            ok=LakeBrush::Load(old,ctx,error) && old.revision==previous && old.depth==4;
            doc.Redo();
            doc.Select(coast.reaches.back());
            ok=ok && LakeBrush::Load(restored,ctx,error) && restored.points==coast.points &&
                restored.revision==coast.revision && restored.reaches==coast.reaches;
        }
        if(ok && !checking)ok=SaveSceneToFile(doc.GetScene(),prefix+".saved.judas",error);
        std::fprintf(stderr,"[coast] %s %s\n",ok?"PASS":"FAIL",error.c_str());
        navigationCheck(ok,"Coast and beach revision");
        if(!ok || !checking){app.m_quit=true;return;}
    }
    if(!playFrame && fs::exists(prefix+".river-grid")){
        EditorRequests requests;
        auto ctx=app.Context(requests);
        auto& doc=ctx.document;
        auto& scene=doc.GetScene();
        std::string action,error;
        std::ifstream(prefix+".river-grid")>>action;
        using Brush=LakeBrush::Draft;
        Brush d;
        auto tile=[&](EntityId id){
            auto* o=scene.Find(id);
            return o && o->landscape?o->landscape->asset:std::string{};
        };
        auto first=tile(50),second=tile(51);
        const bool block=action.rfind("block-",0)==0;
        const auto request=action;
        if(block)action.erase(0,6);
        const auto third=tile(52),fourth=tile(53);
        auto unchanged=[&]{return first==tile(50) && second==tile(51) &&
            (!block || (third==tile(52) && fourth==tile(53)));};
        const bool bend=action.rfind("bend-",0)==0;
        const bool linked=action.rfind("net-",0)==0;
        const bool fork=linked || action.rfind("y-",0)==0;
        const auto step=bend?action.substr(5):fork?action.substr(linked?4:2):action;
        const bool create=step=="new",check=step=="check",edit=step=="edit";
        const bool grid=check || edit || step=="grid";
        const bool wasGrid=check || edit || step=="back";
        const size_t sections=fork?(linked?7:4):bend?6:3;
        bool ok=!first.empty() && !second.empty();
        if(create){
            d.terrain=50;d.second=block?0:51;d.shape=Brush::River;d.width=12;d.bank=3;
            d.points={{0,14},{0,-14}};d.depth=3;d.current=3.2f;
            if(bend){d.width=8;d.bank=2;d.points={{-6,15},{2,0},{-6,-15}};}
            if(fork){
                d.confluence=true;d.linked=linked;d.width=8;d.bank=2;
                d.points={{-12,12},{12,12},{0,1},{0,-18}};
                if(linked)d.points={{-18,16.5f},{-1.5f,24},{-6,11.25f},{0,.75f},{15,7.5f},{0,-22}};
            }
        }else{
            doc.Select(block?50:51);
            ok=ok && LakeBrush::Load(d,ctx,error) && d.second==(block?0:51) && d.terrain==50 &&
               d.current==3.2f && d.reaches.size()==sections && d.points.size()==(fork?(linked?6:4):bend?3:2) &&
               (d.mode==Brush::Mode::Advanced)==wasGrid;
            if(ok && fork){
                const float offset=(check || step=="back")?0:(linked?.75f:1);
                ok=d.confluence && d.linked==linked && d.points[linked?3:2]==glm::vec2(0,offset) &&
                    (!linked || d.points[2]==glm::vec2(-6,10.5f+offset));
                if(edit){
                    d.points[linked?3:2]={0,0};
                    if(linked)d.points[2]={-6,10.5f};
                }
            }
            if(ok && bend){
                ok=d.points[1]==glm::vec2((check || step=="back")?3:2,0);
                if(edit)d.points[1]={3,0};
            }
        }
        auto state=[&](bool advanced){
            int grids=0,patches=0;
            for(auto id:d.reaches){
                auto* o=scene.Find(id);
                if(!o)return false;
                if(o->basicWater){
                    ++patches;
                    if(std::abs(glm::length(o->basicWater->flow)-3.2f)>.001f || o->basicWater->flow.z>=0)return false;
                }
                if(o->fluidVolume){
                    ++grids;
                    const auto& g=*o->fluidVolume;
                    if(id!=d.water || g.seaEdge!=-1 || g.fillOutline.size()!=(fork?(linked?14u:9u):2*(sections+1)) ||
                       (!bend && !fork && (g.countX!=12 || g.countZ!=28)) || g.countY!=4)return false;
                }
            }
            return advanced?(grids==1 && !patches):(!grids && size_t(patches)==sections);
        };
        const auto ids=d.reaches;
        if(ok && !check){
            d.mode=grid?Brush::Mode::Advanced:Brush::Mode::Basic;
            if(grid && !edit){
                auto invalid=d;invalid.cell=.05f;
                ok=!LakeBrush::Apply(invalid,ctx,error) && error.find("262144")!=std::string::npos;
                invalid=d;invalid.points.back()=invalid.points.front();
                ok=ok && !LakeBrush::Apply(invalid,ctx,error) && !doc.IsDirty() && !doc.CanUndo() &&
                    unchanged() && state(false);
                error.clear();
            }
            ok=ok && LakeBrush::Apply(d,ctx,error) && (create || ids==d.reaches) &&
                doc.CanUndo() && state(grid) && tile(50)!=first && tile(51)!=second &&
                (!block || (tile(52)!=third && tile(53)!=fourth));
            if(ok){
                auto b=tile(51),c=tile(52),e=tile(53);
                doc.Undo();
                ok=unchanged() && (create?!scene.Find(d.water):state(wasGrid));
                doc.Redo();
                ok=ok && tile(50)==d.revision && (block?(tile(51)==b && tile(52)==c && tile(53)==e):tile(51)==d.secondRevision) && state(grid);
            }
            if(ok)ok=doc.Save(error);
        }
        if(ok){
            doc.Select(d.water);
            Brush read;
            ok=state(grid) && LakeBrush::Load(read,ctx,error) && read.mode==d.mode &&
               read.reaches==d.reaches && read.points==d.points && read.second==(block?0:51);
        }
        std::fprintf(stderr,"[river-grid] %s %s %s\n",request.c_str(),ok?"PASS":"FAIL",error.c_str());
        navigationCheck(ok,"Closed grid across terrain beds");
        if(!ok || !check){app.m_quit=true;return;}
    }
    if (!playFrame && fs::exists(prefix+".river-pair")) {
        EditorRequests requests;
        auto ctx=app.Context(requests);
        auto& doc=ctx.document;
        std::string action,error;
        std::ifstream(prefix+".river-pair")>>action;
        for(EntityId id:{50,51}){
            auto* object=doc.GetScene().Find(id);
            if(!object || !object->landscape){navigationCheck(false,"Missing river test tile");app.m_quit=true;return;}
        }
        auto tile=[&](EntityId id){return doc.GetScene().Find(id)->landscape->asset;};
        LakeBrush::Draft river;
        const auto first=tile(50),second=tile(51);
        const bool network=action.rfind("net-",0)==0;
        const bool fork=network || action.rfind("join-",0)==0;
        const bool create=action=="new" || action=="join-new" || action=="net-new";
        const bool check=action=="check" || action=="join-check" || action=="net-check";
        bool ok=true;
        if(create){
            river.terrain=50;river.second=51;river.shape=LakeBrush::Draft::River;
            river.points={{-4,24},{2,12},{2,-12},{8,-24}};
            river.width=14;river.bank=3;river.depth=4;river.current=1;
            if(fork){
                river.confluence=true;
                river.points={{-20,20},{20,20},{0,1},{0,-24}};
            }
            if(network){
                river.linked=true;
                river.points={{-24,22},{-2,32},{-8,15},{0,1},{20,10},{0,-38}};
                river.width=12;
            }
            auto invalid=river;
            invalid.mode=LakeBrush::Draft::Mode::Advanced;invalid.cell=.05f;
            ok=!LakeBrush::Apply(invalid,ctx,error);
            invalid=river;
            invalid.points={{-4,24},{2,12}};
            ok=ok && !LakeBrush::Apply(invalid,ctx,error) && !doc.IsDirty() && !doc.CanUndo();
            if(fork){
                invalid=river;invalid.points[1]=invalid.points[0];
                ok=ok && !LakeBrush::Apply(invalid,ctx,error) && !doc.IsDirty() && !doc.CanUndo();
            }
            if(network){
                invalid=river;invalid.points[3]=invalid.points[2];
                ok=ok && !LakeBrush::Apply(invalid,ctx,error) && !doc.IsDirty() && !doc.CanUndo();
            }
            error.clear();
        }else{
            doc.Select(51);
            ok=LakeBrush::Load(river,ctx,error) && river.terrain==50 && river.second==51 &&
               river.current==(check?(network?5.f:3.2f):1.f) && river.depth==(check?3.f:4.f);
            ok=ok && river.confluence==fork && river.linked==network;
            if(ok && network){
                ok=river.points[2]==glm::vec2(-8,check?14:15) && river.points[3]==glm::vec2(0,check?0:1);
                river.points[2]={-8,14};river.points[3]={0,0};
            }else if(ok && fork){
                ok=river.points[2]==glm::vec2(0,check?0:1);
                river.points[2]={0,0};
            }
            river.width=12;river.depth=3;river.current=3.2f;
            if(network){river.width=10;river.bank=2;river.current=5;}
        }
        if(ok && !check){
            const auto oldIds=river.reaches;
            ok=LakeBrush::Apply(river,ctx,error) && (create || river.reaches==oldIds) && doc.IsDirty() && doc.CanUndo() &&
               tile(50)!=first && tile(51)!=second && river.reaches.size()==(network?7:fork?4:9);
            if(ok){
                doc.Undo();
                ok=tile(50)==first && tile(51)==second && doc.CanRedo() &&
                    (create ? !doc.GetScene().Find(river.water) :
                     doc.GetScene().Find(river.water)->basicWater->halfExtents.y==4);
                doc.Redo();
                ok=ok && tile(50)==river.revision && tile(51)==river.secondRevision;
            }
        }
        if(ok){
            doc.Select(river.reaches.back());
            LakeBrush::Draft reopened;
            ok=LakeBrush::Load(reopened,ctx,error) && reopened.points==river.points &&
               reopened.reaches==river.reaches && reopened.second==51 && reopened.depth==river.depth;
        }
        if(ok && !check)ok=doc.Save(error);
        std::fprintf(stderr,"[river-pair] %s %s %s\n",action.c_str(),ok?"PASS":"FAIL",error.c_str());
        navigationCheck(ok,"Two landscape river");
        if(!ok || !check){app.m_quit=true;return;}
    }
    if (!playFrame && (fs::exists(prefix+".river-new") || fs::exists(prefix+".river-edit") ||
                       fs::exists(prefix+".river-check"))) {
        EditorRequests requests;
        auto ctx=app.Context(requests);
        auto& doc=ctx.document;
        std::string error;
        RoadSpline::Draft road;
        LakeBrush::Draft river;
        bool creating=fs::exists(prefix+".river-new");
        bool checking=fs::exists(prefix+".river-check");
        bool ok=true;
        if(creating){
            road.points={{-25,1,0},{-12,4,0},{12,4,0},{25,1,0}};
            road.sections.resize(4);
            road.sections[1].bridge=true;
            road.landscape=50;
            ok=RoadSpline::Apply(road,ctx,error,true) &&
                SaveSceneToFile(doc.GetScene(),prefix+".bridge.judas",error);
            river.terrain=50;
            river.shape=LakeBrush::Draft::River;
            river.points={{-4,24},{2,12},{2,-12},{8,-24}};
            river.width=12;river.bank=3;river.depth=3;river.current=1;
        }else{
            doc.Select(50);
            ok=LakeBrush::Load(river,ctx,error) && river.shape==LakeBrush::Draft::River && river.reaches.size()==9 &&
                river.current==(checking?3.2f:1.f);
            road.object=999;
            river.current=3.2f;
        }
        if(ok && !checking)ok=LakeBrush::Apply(river,ctx,error);
        doc.Select(road.object);
        RoadSpline::Draft restored;
        ok=ok && RoadSpline::Load(restored,ctx) && restored.sections.at(1).bridge;
        if(ok && !checking)ok=SaveSceneToFile(doc.GetScene(),prefix+".saved.judas",error);
        std::fprintf(stderr,"[river] %s %s\n",ok?"PASS":"FAIL",error.c_str());
        navigationCheck(ok,"Protected crossing and river recipe");
        if(!ok || !checking){app.m_quit=true;return;}
    }
    if (!playFrame && (fs::exists(prefix+".lake-new") || fs::exists(prefix+".lake-edit") ||
                       fs::exists(prefix+".lake-check"))) {
        EditorRequests requests;
        auto ctx=app.Context(requests);
        auto& doc=ctx.document;
        std::string error;
        LakeBrush::Draft d;
        bool creating=fs::exists(prefix+".lake-new");
        bool checking=fs::exists(prefix+".lake-check");
        bool ok=true;
        if(!creating){
            doc.Select(50);
            ok=LakeBrush::Load(d,ctx,error);
        }
        if(checking){
            ok=ok && d.depth==2.5f && d.points.size()==8 && d.points.front().x==11;
            navigationCheck(ok,"Reopened editable lake");
            if(!ok){app.m_quit=true;return;}
        }else{
            if(creating){
                d.terrain=50;d.level=.25f;d.depth=4;d.bank=5;
                d.points={{14,0},{8,12},{-4,16},{-16,12},{-22,0},{-16,-12},{-4,-16},{8,-12}};
            }else{
                d.depth=2.5f;d.level=0;
                for(auto& point:d.points)point=glm::vec2(2,0)+.5f*(point+glm::vec2(4,0));
            }
            auto previous=d.revision;
            ok=ok && LakeBrush::Apply(d,ctx,error);
            if(ok && !creating){
                const auto id=d.water;
                doc.Undo();
                doc.Select(50);
                LakeBrush::Draft old;
                ok=LakeBrush::Load(old,ctx,error) && old.revision==previous && old.depth==4 &&
                    old.water==id && old.level==.25f && old.points.front().x==14;
                doc.Redo();
                doc.Select(50);
                LakeBrush::Draft revised;
                ok=ok && LakeBrush::Load(revised,ctx,error) && revised.revision==d.revision &&
                    revised.water==id && revised.points==d.points && revised.depth==d.depth && revised.level==0;
            }
            if(ok)ok=SaveSceneToFile(doc.GetScene(),prefix+".saved.judas",error);
            std::fprintf(stderr,"[lake] %s %s\n",ok?"PASS":"FAIL",error.c_str());
            navigationCheck(ok,"Lake and bed revision");
            app.m_quit=true;
            return;
        }
    }
    if (!playFrame && fs::exists(prefix + ".doorway")) {
        EditorRequests requests;
        auto ctx = app.Context(requests);
        auto &doc = ctx.document;
        std::string before, undone, error;
        doc.Select(22);
        bool ok = SaveSceneToString(doc.GetScene(), before);
        auto *source = doc.GetScene().Find(22);
        if (ok && source && source->audioEmitter && !source->audioEmitter->doorway) {
            doc.BeginEdit();
            source->audioEmitter->doorway = glm::vec3(-8, 1.5f, 0);
            doc.CommitEdit();
            doc.Undo();
            ok = SaveSceneToString(doc.GetScene(), undone) && before == undone;
            doc.Redo();
            ok = ok && SaveSceneToFile(doc.GetScene(), prefix + ".saved.judas", error);
        } else ok = false;
        navigationCheck(ok, "doorway link and history");
        app.m_quit = true;
        return;
    }
    if (!playFrame && fs::exists(prefix + ".rectangle")) {
        EditorRequests requests;
        auto ctx = app.Context(requests);
        auto& doc = ctx.document;
        std::string before, undone, authored, reopened, error;
        bool ok = !doc.GetScene().Settings().rectAreaLight && SaveSceneToString(doc.GetScene(), before);
        doc.BeginEdit();
        auto& panel = doc.GetScene().Settings().rectAreaLight.emplace();
        panel.centre = {0, 1.6f, 1.5f};
        panel.size = {3, .6f};
        panel.radiance = {2, .75f, .25f};
        doc.CommitEdit();
        ok = ok && doc.ValidationError().empty() && SaveSceneToString(doc.GetScene(), authored) &&
             authored != before;
        doc.Undo();
        ok = ok && SaveSceneToString(doc.GetScene(), undone) && undone == before;
        doc.Redo();
        if (ok && doc.GetScene().Settings().rectAreaLight) {
            doc.BeginEdit();
            doc.GetScene().Settings().rectAreaLight->size.y = -1;
            doc.CommitEdit();
            ok = !doc.ValidationError().empty() && SaveSceneToString(doc.GetScene(), undone) &&
                 undone == authored;
        } else ok = false;
        const auto path = prefix + ".saved.judas";
        EditorDocument fresh;
        ok = ok && doc.SaveAs(path, error) && fresh.Load(path, error) &&
             SaveSceneToString(fresh.GetScene(), reopened) && reopened == authored;
        if (!ok) std::fprintf(stderr, "Rectangular light document: %s\n", error.c_str());
        navigationCheck(ok, "rectangular light history, rejection and reopen");
        app.m_quit = true;
        return;
    }
    if (!playFrame && fs::exists(prefix + ".room")) {
        EditorRequests requests;
        auto ctx = app.Context(requests);
        auto &doc = ctx.document;
        std::string before, undone, error;
        bool ok = SaveSceneToString(doc.GetScene(), before);
        doc.BeginEdit();
        auto &s = doc.GetScene().Settings();
        s.roomProbeAsset = "00000000000000000000000000062000";
        s.roomCentre = {-3,2,0};
        s.roomHalfSize = {3,2,4};
        s.roomBlend = .8f;
        const bool twoRooms = fs::exists(prefix + ".second-room");
        if (twoRooms) {
            s.roomCentre = {-2,2,0};
            s.roomHalfSize = {2.4f,2,7};
        }
        doc.CommitEdit();
        doc.Undo();
        ok = ok && SaveSceneToString(doc.GetScene(), undone) && before == undone;
        doc.Redo();
        ok = ok && doc.GetScene().Settings().roomCentre.x == (twoRooms ? -2 : -3) &&
             SaveSceneToFile(doc.GetScene(), prefix + ".saved.judas", error);
        if (ok && twoRooms) {
            // Isolate the second edit so the first slot cannot mask a missed history entry.
            std::string primary, pair, oneHash, pairHash;
            ok = SaveSceneToString(doc.GetScene(), primary) &&
                 ComputeSceneFingerprint(doc.GetScene(), oneHash, error);
            doc.BeginEdit();
            auto& second = doc.GetScene().Settings().secondRoom;
            second.roomProbeAsset = "00000000000000000000000000062001";
            second.roomCentre = {2,2,0};
            second.roomHalfSize = {2.4f,2,7};
            second.roomBlend = .8f;
            second.roomIntensity = .9f;
            doc.CommitEdit();
            doc.Undo();
            ok = ok && SaveSceneToString(doc.GetScene(), undone) && undone == primary;
            doc.Redo();
            Scene reopened;
            ok = ok && SaveSceneToString(doc.GetScene(), pair) && pair != primary &&
                 LoadSceneFromString(pair, reopened, error) && ScenesEqual(doc.GetScene(), reopened) &&
                 ComputeSceneFingerprint(reopened, pairHash, error) && pairHash != oneHash &&
                 SaveSceneToFile(reopened, prefix + ".saved.judas", error);
        }
        navigationCheck(ok, "room probe settings and history");
        app.m_quit = true;
        return;
    }
    if (!playFrame && fs::exists(prefix + ".rain")) {
        EditorRequests requests;
        auto ctx = app.Context(requests);
        auto &doc = ctx.document;
        AssetRecord script;
        std::string error, before, undone;
        doc.Select(17);
        bool ok = SaveSceneToString(doc.GetScene(), before) &&
                  CreateRainResponseScript(doc, 17, ctx.project, ctx.assets, "Rain.js", script, error);
        if (ok) {
            doc.Undo();
            ok = SaveSceneToString(doc.GetScene(), undone) && before == undone;
            doc.Redo();
            ok = ok && !doc.GetScene().Find(17)->scripts.empty() && doc.GetScene().Find(17)->scripts.back().asset == script.id;
        }
        for (SceneObjectId id : {14, 15, 16, 18, 19})
            ok = ok && AttachEditorScript(doc, id, ctx.assets, script.id, error,
                                          id < 17 ? R"({"exposure":0})" : "{}");
        ok = ok && SaveSceneToFile(doc.GetScene(), prefix + ".saved.judas", error);
        if (!ok) std::fprintf(stderr, "Rain fixture: %s\n", error.c_str());
        navigationCheck(ok, "rain response attachment and history");
        app.m_quit = true;
        return;
    }
    if (!playFrame && fs::exists(prefix + ".surfaces")) {
        EditorRequests requests;
        auto ctx=app.Context(requests);
        auto& doc=ctx.document;
        std::string error;
        auto assign=[&](SceneObjectId id,const char* name){
            doc.Select(id);
            if(!doc.SelectedObject() || !doc.SelectedObject()->body)return false;
            std::string key,before,after,undo,redo;
            if(!SaveSceneToString(doc.GetScene(),before) ||
               !CreateInspectorSurface(ctx.project,ctx.assets,name,key,error) ||
               !AssignInspectorSurface(doc,ctx.assets,key,error))return false;
            const auto& body=*doc.SelectedObject()->body;
            if(body.physicalMaterial!=key || !body.physicalMaterialOverride ||
               body.friction!=.83f || body.restitution!=.04f ||
               !SaveSceneToString(doc.GetScene(),after))return false;
            doc.Undo();
            if(!SaveSceneToString(doc.GetScene(),undo) || undo!=before)return false;
            doc.Redo();
            return SaveSceneToString(doc.GetScene(),redo) && redo==after;
        };
        bool ok=assign(2,"wood") && assign(14,"gravel");
        if(ok && fs::exists(prefix+".effects")){
            const bool tyre=fs::exists(prefix+".tyre");
            const SceneObjectId target=tyre?101:13;
            doc.Select(target);
            AssetRecord record;
            std::string before,after,undo,redo;
            ok=SaveSceneToString(doc.GetScene(),before) &&
               CreateSurfaceEffectsScript(doc,target,ctx.project,ctx.assets,"SurfaceEffects.js",record,error) &&
               SaveSceneToString(doc.GetScene(),after) && before!=after;
            if(ok){
                doc.Undo();
                ok=SaveSceneToString(doc.GetScene(),undo) && undo==before;
                doc.Redo();
                ok=ok && SaveSceneToString(doc.GetScene(),redo) && redo==after;
            }
        }
        ok=ok && SaveSceneToFile(doc.GetScene(),prefix+".saved.judas",error);
        std::fprintf(stderr,"[surface] assign and history %s %s\n",ok?"PASS":"FAIL",error.c_str());
        navigationCheck(ok,"Surface assignment");
        app.m_quit=true;
        return;
    }
    if (!playFrame && fs::exists(prefix + ".road-reopen")) {
        EditorRequests requests;
        auto ctx = app.Context(requests);
        unsigned count = 0, expected = 0, links = 0, expectedLinks = 0;
        std::ifstream(prefix + ".road-reopen") >> expected >> expectedLinks;
        for (const auto& object : ctx.document.GetScene().Objects()) {
            if (!object.render || !object.body || object.body->shape != SceneShape::TriangleMesh)
                continue;
            ctx.document.Select(object.id);
            RoadSpline::Draft restored;
            if (RoadSpline::Load(restored, ctx)) {
                ++count;
                for(auto link:restored.links)if(link.node && ctx.document.GetScene().Find(link.node))++links;
            }
        }
        std::fprintf(stderr, "[road] reopened %u of %u\n", count, expected);
        if(expectedLinks){
            std::fprintf(stderr,"[road] reopened links %u of %u\n",links,expectedLinks);
            if(links!=expectedLinks)count=0;
        }
        navigationCheck(expected && count == expected, "Reopen road recipes");
        if (!expected || count != expected) {
            app.m_quit = true;
            return;
        }
    }
    // Test-only authoring pass. Only write the autotest snapshot, never the input scene.
    if (!playFrame && fs::exists(prefix + ".road")) {
        EditorRequests requests;
        auto ctx = app.Context(requests);
        RoadSpline::Draft road;
        std::ifstream input(prefix + ".road");
        std::string error;
        glm::vec3 point;
        while (input >> point.x >> point.y >> point.z) road.points.push_back(point);
        std::ifstream profiles(prefix + ".profiles");
        if (profiles) {
            road.walk = 1.4f;
            road.sections.resize(road.points.size());
            road.sections.back() = {1.25f, 4};
            profiles >> road.model;
            road.offset = -4.5f;
        }
        std::ifstream gradeFile(prefix + ".grade");
        const bool grade = bool(gradeFile >> road.landscape);
        if(grade)gradeFile >> road.gradeNeighbour;
        const bool lift=fs::exists(prefix+".lift");
        if(lift){
            road.landscape=50;
            road.gradeNeighbour=51;
            road.width=10;
            road.sections.resize(road.points.size());
            for(auto& section:road.sections)section.bank=.5f;
        }
        auto secondAsset = [&]() -> std::string {
            const auto* tile=ctx.document.GetScene().Find(road.gradeNeighbour);
            return tile && tile->landscape ? tile->landscape->asset : std::string{};
        };
        const auto previousSecond=secondAsset();
        std::string previousTerrain;
        bool ok = true;
        auto terrainAsset = [&]() -> std::string {
            const auto* owner = ctx.document.GetScene().Find(road.landscape);
            return owner && owner->landscape ? owner->landscape->asset : std::string{};
        };
        if(lift)previousTerrain=terrainAsset();
        if (grade) {
            previousTerrain = terrainAsset();
            RoadSpline::Draft fresh;
            const auto originalSelection = ctx.document.Selected();
            ctx.document.Select(road.landscape);
            auto target = road.points[2];
            auto expected = road;
            expected.selected = 2;
            ok = RoadSpline::Snap(expected, ctx, true, error);
            target = expected.points[2] - glm::vec3(0, fresh.clearance, 0);
            const glm::vec3 eye = target + glm::vec3(3, 20, 2);
            ok = ok && RoadSpline::PlacePoint(fresh, ctx, eye, glm::normalize(target-eye), false)
                 && fresh.landscape == road.landscape && fresh.points.size() == 1
                 && glm::distance(fresh.points[0], expected.points[2]) < .0001f;
            ctx.document.Select(originalSelection);
            const glm::vec3 down(0,-1,0);
            ok = ok && !RoadSpline::PlacePoint(fresh, ctx, {200,30,200}, down, false)
                 && fresh.points.size() == 1;
            fresh.landscape = 0;
            // A draft stripped of its target must not silently bind to a new
            // owner mid-drag, even if all tiles form one connected block.
            if (std::count_if(ctx.document.GetScene().Objects().begin(), ctx.document.GetScene().Objects().end(),
                              [](const auto& o){return bool(o.landscape);}) > 1) {
                ctx.document.Select(0);
                ok = ok && !RoadSpline::PlacePoint(fresh, ctx, eye, down, true) && !fresh.landscape;
                ctx.document.Select(road.landscape);
            }
            ok = ok && RoadSpline::PlacePoint(fresh, ctx, eye, down, true)
                 && fresh.landscape == road.landscape && terrainAsset() == previousTerrain;
            ctx.document.Select(originalSelection);
            auto dragged = fresh;
            ok = ok && RoadSpline::Snap(dragged, ctx, true, error)
                 && glm::distance(dragged.points[0], fresh.points[0]) < .0001f;
            fresh.followTerrain = false;
            fresh.elevation = 7;
            ok = ok && RoadSpline::PlacePoint(fresh, ctx, eye, down, false)
                 && std::abs(fresh.points.back().y - 7) < .0001f;
            std::fprintf(stderr, "[road] cursor placement %s %s\n", ok ? "PASS" : "FAIL",
                         ok ? "" : (error.empty() ? fresh.message : error).c_str());
            road.sections.resize(road.points.size());
            if (road.points.size() < 4) ok = false;
            else {
                road.sections[road.points.size()-2].bridge = true;
                auto probe = road;
                probe.selected = 2;
                probe.points[2].y = 100;
                ok = ok && RoadSpline::Snap(probe, ctx, true, error) && probe.points[2].y < 10
                     && probe.points[1] == road.points[1];
                probe.selected = int(probe.points.size())-1;
                std::string why;
                ok = ok && !RoadSpline::Snap(probe, ctx, true, why);
            }
        }
        ok = ok && RoadSpline::Apply(road, ctx, error);
        if (grade)
            ok = ok && !road.followTerrain && terrainAsset() == previousTerrain;
        const auto original = road.mesh;
        if (ok && road.points.size() >= 3) {
            if(lift){
                auto protectedRoad=road;
                protectedRoad.sections[1].bridge=true;
                std::string why;
                ok=!RoadSpline::Lift(protectedRoad,ctx,why) && protectedRoad.points==road.points;
                auto before=road.points;
                ok=ok && RoadSpline::Lift(road,ctx,error) && road.points.front().y>before.front().y;
                std::fprintf(stderr,"[road] lift %s\n",error.c_str());
                auto after=road.points;
                ok=ok && RoadSpline::Lift(road,ctx,error) && after==road.points;
                for(size_t i=0;i<before.size();++i)
                    ok=ok && before[i].x==after[i].x && before[i].z==after[i].z && after[i].y==after.front().y;
            }else road.points[2].x += 1;
            ok = ok && RoadSpline::Apply(road, ctx, error, grade) && original != road.mesh;
            if (grade && ok) std::fprintf(stderr, "[road] %s\n", error.c_str());
            const auto revised = terrainAsset();
            const auto nextSecond=secondAsset();
            if(lift)ok=ok && revised==previousTerrain && previousSecond==nextSecond && !nextSecond.empty();
            if(grade && road.gradeNeighbour)ok=ok && !previousSecond.empty() && nextSecond!=previousSecond && nextSecond!=revised;
            if (grade) ok = ok && revised != previousTerrain;
            if (ok) {
                ctx.document.Undo();
                RoadSpline::Draft restored;
                ok = RoadSpline::Load(restored, ctx) && restored.mesh == original && terrainAsset() == previousTerrain && secondAsset()==previousSecond;
                ctx.document.Redo();
                ok = ok && RoadSpline::Load(restored, ctx) && restored.points == road.points
                     && terrainAsset() == revised && secondAsset()==nextSecond;
                if (grade) ok = ok && !restored.followTerrain && restored.sections[road.points.size()-2].bridge;
            }
        }
        if (ok && !road.model.empty()) {
            RoadSpline::Draft track;
            track.kind = RoadSpline::Profile::Rail;
            track.width = 3;
            track.spacing = .6f;
            track.points = road.points;
            for (auto& p : track.points) p.x += 8;
            RoadSpline::Draft restored;
            ok = RoadSpline::Apply(track, ctx, error) && RoadSpline::Load(restored, ctx)
                 && restored.kind == track.kind && restored.spacing == track.spacing;
            RoadSpline::Draft ring;
            ring.kind = RoadSpline::Profile::Highway;
            ring.width = 14;
            ring.loop = true;
            ring.points = {{-55,0,25},{-37.32f,0,17.68f},{-30,0,0},{-37.32f,0,-17.68f},
                           {-55,0,-25},{-72.68f,0,-17.68f},{-80,0,0},{-72.68f,0,17.68f}};
            ring.sections.resize(ring.points.size());
            ring.sections[2]={1.1f,5};
            ok = ok && RoadSpline::Apply(ring, ctx, error) && RoadSpline::Load(restored, ctx)
                 && restored.loop && restored.sections[2].bank == 5;
        }
        if (ok && fs::exists(prefix + ".network")) {
            using namespace RoadSpline;
            Draft tee;
            auto piece = [&](int layout,float x,float z,float reach) {
                Draft node;
                node.layout=layout;
                node.points={{x,0,z},{x,0,z-reach}};
                node.kind=layout==Turnout?Profile::Rail:layout>=Merge?Profile::Single:Profile::Two;
                node.width=layout==Turnout?3.f:layout>=Merge?3.5f:7.f;
                node.spacing=.6f;
                Draft restored;
                if(!Apply(node,ctx,error) || !Load(restored,ctx) || restored.layout!=layout)return false;
                if(layout==Tee)tee=restored;
                return true;
            };
            ok = piece(Cross,-14,-4,8) && piece(Tee,-14,-24,8) && piece(Circle,18,-10,18)
                 && piece(Merge,-40,0,15) && piece(Split,-40,-36,15) && piece(Turnout,12,-48,18);
            auto attach = [&](Draft& approach,int end) {
                approach.sections.resize(approach.points.size());
                approach.selected=end?int(approach.points.size()-1):0;
                return Join(approach,ctx,error);
            };
            Draft middle,exit;
            middle.points={{-14,0,-12.1f},{-14,0,-15.9f}};
            exit.points={{-14,0,-32.1f},{-14,0,-75}};
            ok = ok && attach(road,1) && Apply(road,ctx,error) &&
                 attach(middle,0) && attach(middle,1) && Apply(middle,ctx,error) &&
                 attach(exit,0) && Apply(exit,ctx,error);
            if(ok && fs::exists(prefix+".reconnect")){
                auto& doc=ctx.document;
                Draft side,nearby;
                side.points={{-5.9f,0,-24},{3,0,-24},{10,0,-24}};
                side.sections.resize(3);
                side.sections.back().bank=3;
                nearby.points={{-6,0,-20},{5,0,-20}};
                ok=attach(side,0) && Apply(side,ctx,error) && Apply(nearby,ctx,error);
                auto read=[&](const Draft& src,Draft& dst){
                    doc.Select(src.object);
                    return Load(dst,ctx);
                };
                auto matches=[&](const Draft& saved){
                    Draft loaded;
                    return read(saved,loaded) && loaded.mesh==saved.mesh && loaded.links==saved.links;
                };
                auto previous=tee,wrong=tee;
                wrong.width+=.5f;
                std::string why;
                auto duplicate=side;
                duplicate.object=0;
                ok=ok && !Apply(wrong,ctx,why) && !Apply(duplicate,ctx,why) && matches(previous) && matches(side);
                // Translate along the route and rotate the heading around the new centre.
                tee.points[0].z-=.5f;
                tee.points[1].z-=.5f;
                tee.points[1].x+=.16f;
                auto protectedSide=side;
                protectedSide.sections[2].bridge=true;
                ok=ok && Apply(protectedSide,ctx,error) && !Apply(tee,ctx,why)
                   && why.find("protected span")!=std::string::npos && matches(previous)
                   && matches(middle) && matches(exit) && matches(protectedSide);
                if(ok)doc.Undo();
                ok=ok && matches(side) && Apply(tee,ctx,error);
                Draft m,e,s;
                ok=ok && read(middle,m) && read(exit,e) && read(side,s) &&
                    m.mesh!=middle.mesh && e.mesh!=exit.mesh && s.mesh!=side.mesh &&
                    m.links==middle.links && e.links==exit.links && s.links==side.links &&
                    s.points.back()==side.points.back() && s.sections==side.sections &&
                    matches(nearby) && matches(road);
                if(ok){
                    doc.Undo();
                    ok=matches(previous) && matches(middle) && matches(exit) && matches(side);
                    doc.Redo();
                    ok=ok && matches(tee) && matches(m) && matches(e) && matches(s) && matches(nearby);
                    doc.Select(tee.object);
                    ok=ok && doc.DeleteSelection(why) && matches(s) && !Apply(s,ctx,why) && !ExportGraph(ctx,why);
                    if(ok){
                        doc.Undo();
                        auto detached=s;
                        detached.links[0]={};
                        ok=matches(tee) && Apply(detached,ctx,error) && matches(detached);
                        doc.Undo();
                        ok=ok && matches(s);
                    }
                }
                std::fprintf(stderr,"[road] reconnect %s %s %s\n",ok?"PASS":"FAIL",error.c_str(),ok?"":why.c_str());
            }
            ok=ok && ExportGraph(ctx,error);
            std::fprintf(stderr,"[road] Network %s\n",error.c_str());
        }
        if (ok) ok = SaveSceneToFile(ctx.document.GetScene(), prefix + ".saved.judas", error);
        std::fprintf(stderr, "[road] author %s %s\n", ok ? "PASS" : "FAIL", error.c_str());
        navigationCheck(ok, "Road generation and edit");
        app.m_quit = true;
        return;
    }
    auto *toolbar = ImGui::FindWindowByName("##workspaceToolbar");
    if (!toolbar || autotestFrame > 6000) {
        navigationCheck(false, "Play cycle toolbar or timeout");
        app.m_quit = true;
        return;
    }
    // Exercise the live landscape preview through the ordinary Inspector request.
    if (playFrame == 0 && fs::exists(prefix + ".landscape")) {
        app.m_panels.showSceneView = true;
        app.m_shell.views.RequestSceneFocus();
        if (!playCycle && autotestFrame == 12) {
            std::ifstream(prefix + ".landscape") >> app.m_panels.terrainEditAsset;
            app.m_panels.showTerrain = true;
            return;
        }
        if (!app.m_terrain || !app.m_terrain->Preview() || app.m_terrain->Busy())
            return;
        if (app.m_panels.showTerrain) {
            app.m_panels.showTerrain = false;
            return;
        }
        if (autotestFrame < 60 || host.Resources().HasPendingLoads()) return;
        screenshot(prefix + ".edit.png");
    }
    if (playFrame == 0) {
        if (fs::exists(prefix + ".quit"))
            app.m_quit = true;
        else if (fs::exists(prefix + ".play")) {
            // Dense captures can otherwise complete on placeholders. Let
            // Edit drive its normal asynchronous demand before pressing Play.
            if (fs::exists(prefix + ".resident") && host.Resources().HasPendingLoads())
                return;
            const bool fields = fs::exists(prefix + ".fields");
            if (fields && !playCycle && BeforeLiveInspectorStart(prefix))
                return;
            if (liveInspector && playCycle == 2 && fields)
                app.m_document.Redo();
            BeginDebuggerCheck(prefix);
            ImGui::ActivateItemByID(toolbar->GetID(fields && !playCycle ? "Play & tune" : "Play"));
            playFrame = 1;
        }
        return;
    }
    if (playFrame > 0) {
        if (auto *world = app.m_playSession.world.get()) {
            if (playRequestedAt && app.m_shell.views.ShouldRenderGame()) {
                const auto ms = 1000.0 * double(SDL_GetPerformanceCounter() - playRequestedAt) /
                                double(SDL_GetPerformanceFrequency());
                std::fprintf(stderr, "[editor Play check] first Game frame %.3f ms\n", ms);
                playRequestedAt = 0;
            }
            ++playFrame;
            if (fs::exists(prefix + ".fields") && RunLiveInspectorCheck(prefix))
                return;
            // A .drive receipt only waits for fixed steps. A separate walk
            // request sends the same physical binding as the player harness.
            if (fs::exists(prefix + ".atlas")) {
                auto &window=host.GetWindow();
                const auto tick=app.m_playSession.play->FixedStepsSinceReset();
                if (tick < 2850) {
                    window.SetTestInputMode(true);
                    auto press = [&](const char *key, unsigned start) {
                        window.QueueTestPhysical(key, tick >= start && tick < start + 20 ? 1.f : 0.f);
                    };
                    const bool walk = (tick >= 50 && tick < 685) || (tick >= 804 && tick < 1510) ||
                                      (tick >= 1630 && tick < 2530) || (tick >= 2650 && tick < 2830);
                    window.QueueTestPhysical("key:W", walk ? 1.f : 0.f);
                    press("key:F", 556);
                    press("key:2", 685);
                    press("key:3", 1510);
                    press("key:1", 2530);
                    return;
                }
                window.SetTestInputMode(false);
            }
            if (fs::exists(prefix + ".walk")) {
                auto &window=host.GetWindow();
                const auto tick=app.m_playSession.play->FixedStepsSinceReset();
                if(tick<635) {
                    window.SetTestInputMode(true);
                    window.ApplyTestPhysical("key:W",tick>=40?1.f:0.f);
                    return;
                }
                window.SetTestInputMode(false);
            }
            if (fs::exists(prefix + ".drive") && app.m_playSession.play->FixedStepsSinceReset() < 460)
                return;
            if (playFrame < 32)
                return;
            if (fs::exists(prefix + ".resident")) {
                if (host.Resources().HasPendingLoads()) return;
                const auto& stats = host.Resources().Stats();
                const auto& camera = host.GetRenderer().Stats().staticCamera;
                std::fprintf(stderr, "[editor Play check] meshes=%zu failed=%zu blocking=%d camera=%u/%u\n",
                             stats.loadedMeshes, stats.failed, int(host.Resources().BlockingMode()),
                             camera.visited, camera.inputs);
            }
            if (debuggerCheck && RunReloadCheck(prefix)) return;
            const auto *scripts = world->Scripts();
            const auto steps = app.m_playSession.play->FixedStepsSinceReset();
            std::fprintf(stderr, "[editor Play check] cycle %d started steps=%zu diagnostics=%zu console=%zu\n",
                         playCycle, size_t(steps), scripts ? scripts->Diagnostics().size() : 0,
                         scripts ? scripts->ConsoleMessages().size() : 0);
            if (scripts)
                for (const auto &failure : scripts->Diagnostics())
                    std::fprintf(stderr, "[editor Play check] %s %s\n", failure.callback.c_str(), failure.message.c_str());
            if (fs::exists(prefix + ".capture"))
                screenshot(prefix + ".png");
            ImGui::ActivateItemByID(toolbar->GetID("Stop"));
            playFrame = -1;
            return;
        }
        std::fprintf(stderr, "[editor Play check] cycle %d rejected %s\n", playCycle, app.m_panels.status.c_str());
    }
    if (liveInspector)
        AfterLiveInspectorStop();
    std::string scene;
    SaveSceneToString(app.m_document.GetScene(), scene);
    navigationCheck(!app.m_playSession.world && !app.m_playSession.scripts && !JudasCompiled::ModuleHost::active &&
                        app.m_panels.mode == EditorMode::Edit && scene == autotestBaseline,
                    "Play cycle returned to the unchanged document without a live image");
    std::fflush(stdout);
    std::fprintf(stderr, "[editor Play check] finished %d\n", playCycle++);
    playFrame = 0;
    autotestFrame = 12;
}
