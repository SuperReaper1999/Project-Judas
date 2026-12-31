#include "NavigationSystem.h"
#include "AssetBrowserPanel.h"
#include "ProjectSettingsHistory.h"
#include "../authoring/AuthoringDocument.h"
#include "AnimationTimeline.h"
#include "AuthoringJSON.h"
#include "ComponentEditors.h"
#include "EditorApplication.h"
#include "EditorAutomation.h"
#include "EngineHost.h"
#include "InteractivePlay.h"
#include "ModAuthoring.h"
#include "ModelCook.h"
#include "PerformanceProfiler.h"
#include "Prefab.h"
#include "RetargetPanel.h"
#include "RuntimeWorld.h"
#include "SceneSerialization.h"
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
void EditorAutomation::RunAssetsChecks() {
    if (retargetAutotest && autotestFrame == 1)
        screenshot(std::string(autotest) + ".retarget.png");
    if (importRecipe && autotestFrame == 1)
        std::fprintf(stderr, "[editor autotest] shared import + GPU preview PASS (%zu parts)\n",
                     app.m_panels.importAccepted->preview->primitives.size());
    if (importRecipe && autotestFrame == 2) {
        auto *placed = app.m_document.SelectedObject();
        std::fprintf(stderr, "[editor autotest] ordinary imported placement %s\n",
                     placed && placed->render && placed->animation ? "PASS" : "FAIL");
        app.m_document.Undo();
        std::string restored;
        SaveSceneToString(app.m_document.GetScene(), restored);
        std::fprintf(stderr, "[editor autotest] imported placement one undo %s\n",
                     restored == autotestBaseline ? "PASS" : "FAIL");
    }
    if (animationTimelineAutotest && importRecipe) {
        if (autotestFrame == 3) {
            app.m_panels.showAnimationTimeline = true;
            app.m_panels.workspace.showAssets = false;
        }
        if (autotestFrame == 5) {
            app.m_panels.modelPreviewClip = 1;
            app.m_panels.modelPreviewPlaying = false;
            app.m_panels.modelPreviewTime = .3f;
        }
        if (autotestFrame == 8) {
            app.m_panels.modelPreviewPlaying = false;
            app.m_panels.modelPreviewTime = .55f;
            auto &timeline = *app.m_animationTimeline;
            timeline.Remember();
            timeline.draft.events[0].time = .21f;
            app.m_panels.modelPreviewClip = 2;
        }
        if (autotestFrame == 9) {
            auto &timeline = *app.m_animationTimeline;
            bool retained = timeline.draft.clip == "Walk" && timeline.draft.Dirty() &&
                            std::abs(timeline.draft.events[0].time - .21f) < 1e-6f;
            std::fprintf(stderr, "[M95 timeline] %s: switching clips retains unsaved marker draft\n",
                         retained ? "PASS" : "FAIL");
            app.m_panels.modelPreviewClip = 1;
            if (!timeline.undo.empty()) {
                timeline.draft.events = std::move(timeline.undo.back());
                timeline.undo.pop_back();
            }
        }
        if (autotestFrame == 10 && !animationTimelineRecook) {
            animationTimelineRecook = true;
            auto &timeline = *app.m_animationTimeline;
            bool loaded = timeline.draft.clip == "Walk" && timeline.draft.events.size() == 2;
            std::fprintf(stderr, "[M95 timeline] %s: clip draft and real GPU preview\n",
                         loaded && app.m_panels.modelPreviewToken ? "PASS" : "FAIL");
            if (loaded) {
                timeline.Remember();
                timeline.draft.events[0].time = .2f;
                std::string error;
                bool saved = timeline.draft.Save(error);
                std::fprintf(stderr, "[M95 timeline] %s: explicit event draft save %s\n",
                             saved ? "PASS" : "FAIL", error.c_str());
                app.m_panels.importTask = QueueModelImport(host.Jobs(), importRecipe);
                app.m_panels.importPublished = false;
            }
        }
        if (autotestFrame == 13) {
            app.m_panels.showProfiler = false;
            app.m_panels.showWorldBuilding = false;
            ImGui::SetWindowFocus("Animation timeline");
        }
        if (autotestFrame == 14) {
            const auto &clips = app.m_panels.importAccepted->preview->skeletal->clips;
            bool changed = clips.size() > 1 && clips[1].events.size() == 2 &&
                           std::abs(clips[1].events[0].time - .2f) < 1e-6f;
            std::fprintf(stderr, "[M95 timeline] %s: normal asynchronous recook publishes edited marker\n",
                         changed ? "PASS" : "FAIL");
            screenshot(std::string(autotest) + ".timeline.png");
        }
        if (autotestFrame == 16)
            app.m_panels.showAnimationTimeline = false;
    }
    if (importRecipe && autotestFrame == 6) {
        app.m_panels.modelPreviewPlaying = true;
        app.m_panels.modelPreviewTime = .5f;
    }
    if (importRecipe && autotestFrame == 12) {
        auto &parts = app.m_panels.importAccepted->preview->primitives;
        if (!parts.empty())
            app.m_panels.modelPreviewHidden = {parts.front().part};
    }

    if (std::getenv("JUDAS_EDITOR_AUTOTEST_TILEMAP") && app.m_tilemapEditor)
        app.m_tilemapEditor->Autotest(autotestFrame, app.m_document, app.m_panels, app.m_sceneViewport.camera,
                                      window, [&]() { screenshot(std::string(autotest) + ".tilemap.png"); });
    if (std::getenv("JUDAS_EDITOR_AUTOTEST_SPRITE_ANIMATION")) {
        if (autotestFrame == 3) {
            for (const auto &[id, record] : host.Assets().Records())
                if (record.type == AssetType::SpriteSheet) {
                    app.m_panels.spriteSheetEdit = id;
                    app.m_panels.showSpriteSheetEditor = true;
                    break;
                }
            app.m_panels.showProfiler = false;
            app.m_panels.showWorldBuilding = false;
        }
        if (autotestFrame == 8 && app.m_spriteSheetEditor) {
            app.m_spriteSheetEditor->cell = {24, 48};
            app.m_spriteSheetEditor->clip = 1;
            app.m_spriteSheetEditor->previewPlaying = true;
        }
        if (autotestFrame == 10 && app.m_spriteSheetEditor) {
            auto &tool = *app.m_spriteSheetEditor;
            tool.Remember();
            tool.draft.frames[0].name += " unsaved guard probe";
            EditorRequests probe;
            probe.quit = true;
            app.HandleRequests(probe);
            std::fprintf(stderr, "[Sprite animation editor] %s: unsaved sheet prevents desktop quit\n",
                         !app.m_quit && tool.Dirty() ? "PASS" : "FAIL");
            tool.draft = tool.undo.back();
            tool.undo.pop_back();
            app.m_panels.status = "Sprite sheet preview; gameplay events are disabled";
        }
        if (autotestFrame == 13) {
            app.m_panels.showProfiler = false;
            app.m_panels.showWorldBuilding = false;
            app.m_panels.showUIDocument = false;
            ImGui::SetWindowFocus("Sprite sheets and frame animation");
        }
        if (autotestFrame == 14) {
            ImGui::SetWindowFocus("Sprite sheets and frame animation");
            screenshot(std::string(autotest) + ".sprite-sheet.png");
            std::fprintf(stderr,
                         "[Sprite animation editor] %s: saved sheet loads and preview clock advances "
                         "without scene mutation\n",
                         app.m_spriteSheetEditor && !app.m_spriteSheetEditor->path.empty() &&
                                 app.m_spriteSheetEditor->previewTime > 0 && !app.m_spriteSheetEditor->Dirty()
                             ? "PASS"
                             : "FAIL");
        }
    }
}

void EditorAutomation::RunPaletteCheck(const std::string &mode) {
    auto &set=app.m_shell.plugins;
    auto &ui=app.m_panels;
    auto &doc=app.m_document;
    auto &project=app.m_project;
    const int frame=autotestFrame;
    EditorRequests requests;
    auto c=app.Context(requests);
    auto check=[&](bool ok,const char *label){
        navigationCheck(ok,label);
        if (!ok) app.m_quit=true;
        return ok;
    };
    const std::string texture="90f012428aa76e581fea5669b52d3c83";
    std::string error;
    auto bound=[&] {
        auto *object=doc.GetScene().Find(3);
        return object && object->render && !object->render->materials.empty()
            ? object->render->materials[0].asset : std::string{};
    };
    if (mode=="palette-cold") {
        auto *record=c.assets.Find(bound());
        MaterialDefinition material;
        check(!set.Find("palette") && project.Settings().iconAsset==texture &&
              project.Settings().startupScene=="Scenes/review.judas" &&
              record && record->relativePath=="Assets/Copper/material.judasmat" &&
              LoadMaterial(record->path,material,error) && material.maps[0].asset!=texture && c.assets.Find(material.maps[0].asset) &&
              c.assets.Find(material.maps[0].asset)->relativePath=="Assets/Swatch/texture.png" &&
              material.baseColor.g==.65f && material.metallic==0,"cold material and project without plugin");
        app.m_quit=true;
        return;
    }
    auto *entry=set.Find(mode=="palette" ? "palette" : "");
    if (!entry || project.Settings().name!="Palette Fixture") {
        check(false,"palette fixture");
        return;
    }
    if (frame==12) {
        if (!check(doc.Load(project.Resolve("Scenes/review.judas"),error) && bound().empty() &&
                   set.Act(*entry,EditorPluginHost::Action::Enable),"enable project tool")) return;
        ui.browserSelection=texture;
        doc.Select(3);
    }
    if (mode=="palette-controls") {
        if (frame==52) {
            check(entry->host.Enabled() && !doc.IsDirty() && !project.IsDirty() && !doc.CanUndo(),
                  "asset refusals keep documents clean");
            app.m_quit=true;
        }
        return;
    }
    auto *panel=ImGui::FindWindowByName(entry->host.WindowName().c_str());
    if (frame==15) {
        auto *dock=ImGui::FindWindowByName("Hierarchy");
        if (!check(panel && dock && dock->DockId,"asset tool dock")) return;
        ImGui::DockBuilderDockWindow(panel->Name,dock->DockId);
    }
    if (frame==17 && panel) ImGui::SetWindowFocus(panel->Name);
    auto click=[&](const char *label){
        if (check(panel && !panel->Hidden,label)) ImGui::ActivateItemByID(panel->GetID(label));
    };
    if (frame==20) click("Preview game icon");
    if (frame==24 || frame==36 || frame==54 || frame==64 || frame==74 || frame==86) click("Apply preview");
    if (frame==28) {
        if (!check(ui.projectHistory && project.Settings().iconAsset==texture,"project icon applied")) return;
        ui.projectHistory->Undo(project);
        if (!check(!project.IsDirty(),"project undo")) return;
        ui.projectHistory->Redo(project);
    }
    if (frame==32) click("Preview startup scene");
    if (frame==40) {
        if (!check(project.Settings().startupScene=="Scenes/review.judas","current scene as startup")) return;
        click("Preview Lagoon material");
    }
    if (frame==44) click("Discard");
    if (frame==46) click("Preview texture copy");
    if (frame==48) click("Apply preview");
    if (frame==50) {
        if (!check(ui.browserSelection!=texture && c.assets.Find(ui.browserSelection),"texture copied")) return;
        if (!check(!fs::exists(fs::path(project.AssetsDir())/"Lagoon"),"no files after discard")) return;
        click("Preview Lagoon material");
    }
    if (frame==60) {
        auto *asset=c.assets.Find(ui.browserSelection);
        if (!check(asset && asset->relativePath=="Assets/Lagoon/material.judasmat","new material registered")) return;
        click("Preview copper copy");
    }
    if (frame==70) {
        auto *asset=c.assets.Find(ui.browserSelection);
        if (!check(asset && asset->relativePath=="Assets/Copper/material.judasmat","unique material registered")) return;
        click("Preview shared teal draft");
    }
    if (frame==79) {
        auto *asset=c.assets.Find(ui.browserSelection);
        if (!check(asset && ui.assetBrowser && ui.assetBrowser->drafts.count(asset->id),"shared draft open")) return;
        auto &draft=ui.assetBrowser->drafts.at(asset->id);
        if (!check(draft.Dirty() && draft.value.baseColor.g==.65f,"draft changed")) return;
        draft.Navigate(false);
        if (!check(!draft.Dirty() && draft.value.metallic==.8f,"draft undo")) return;
        draft.Navigate(true);
        if (!check(draft.Dirty() && draft.Publish(*asset,c.assets),"draft redo and explicit save")) return;
    }
    if (frame==82) click("Preview box assignment");
    if (frame==91) {
        if (!check(!bound().empty() && bound()==ui.browserSelection,"scene binding by new ID")) return;
        doc.Undo();
        if (!check(!doc.IsDirty() && bound().empty() && project.IsDirty(),"independent scene undo")) return;
        doc.Redo();
        if (!check(set.Act(*entry,EditorPluginHost::Action::Disable) && doc.Save(error) && project.Save(error),
                   "explicit document saves after unload")) return;
        app.m_quit=true;
    }
}

void EditorAutomation::RunLiftCheck(const std::string &mode, EditorRequests &requests) {
    if (autotestFrame<12) return;
    auto &set=app.m_shell.plugins;
    auto &doc=app.m_document;
    auto &ui=app.m_panels;
    auto c=app.Context(requests);
    auto check=[&](bool ok,const char *label){
        navigationCheck(ok,label);
        if (!ok) app.m_quit=true;
        return ok;
    };
    auto attached=[&]{
        auto *o=doc.GetScene().Find(3);
        return o && o->scripts.size()==1 && c.assets.Find(o->scripts[0].asset);
    };
    if (mode=="lift-cold") {
        if (!liftStep) {
            if (!check(!set.Find("lift") && attached(),"cold script binding without plugin")) return;
            requests.play=true;
            ++liftStep;
        } else if (ui.mode==EditorMode::Play && ++authorPlayFrames==20) {
            auto *o=c.runtime ? c.runtime->RuntimeDefinition(3) : nullptr;
            check(o && o->transform.position.y==2 && doc.GetScene().Find(3)->transform.position.y<0,
                  "Play executes revised source only");
            requests.stop=true;
        } else if (authorPlayFrames>=20 && ui.mode==EditorMode::Edit) {
            check(!doc.IsDirty() && attached(),"Stop retains authored binding");
            app.m_quit=true;
        }
        return;
    }
    auto *entry=set.Find(mode=="lift" ? "lift" : "");
    if (!entry || app.m_project.Settings().name!="Lift Fixture") { check(false,"lift fixture"); return; }
    if (autotestFrame==12) {
        doc.Select(3);
        check(set.Act(*entry,EditorPluginHost::Action::Enable),"enable Lift tool");
        return;
    }
    auto status=entry->selection.AuthorStatus();
    if (!entry->host.Enabled()) { check(false,"source panel stayed enabled"); return; }
    if (mode=="lift-controls") {
        if (status==JUDAS_SCENE_DONE && ++processPhase==2) {
            check(!doc.IsDirty() && !doc.CanUndo() && !attached(),"rejected script checks keep history clean");
            app.m_quit=true;
        }
        return;
    }
    if (liftStep==1 && !processPhase && status==JUDAS_SCRIPT_CHECKING) {
        if (!check(set.Act(*entry,EditorPluginHost::Action::Reload) &&
                   entry->selection.AuthorStatus()==JUDAS_SCENE_IDLE &&
                   !fs::exists(fs::path(app.m_project.AssetsDir())/"Lift"),
                   "unload while compiling leaves no live proposal")) return;
        ++processPhase;
        liftStep=0;
        liftAt=autotestFrame+5;
        return;
    }
    if (autotestFrame<liftAt) return;
    if (status==JUDAS_SCENE_REJECTED) { check(false,entry->selection.AuthorMessage().c_str()); return; }
    auto *panel=ImGui::FindWindowByName(entry->host.WindowName().c_str());
    if (autotestFrame==15) {
        auto *dock=ImGui::FindWindowByName("Hierarchy");
        if (!check(panel && dock && dock->DockId,"Lift dock")) return;
        ImGui::DockBuilderDockWindow(panel->Name,dock->DockId);
    }
    if (autotestFrame==17 && panel) ImGui::SetWindowFocus(panel->Name);
    if (autotestFrame<20) return;
    auto click=[&](const char *label){
        if (check(panel && !panel->Hidden,label)) ImGui::ActivateItemByID(panel->GetID(label));
    };
    if (status==JUDAS_SCRIPT_CHECKING && liftStep!=1) return;
    switch (liftStep) {
    case 0: click("Check new Lift script"); break;
    case 1: click("Cancel"); break;
    case 2:
        if (!check(!fs::exists(fs::path(app.m_project.AssetsDir())/"Lift"),"cancel keeps Assets clean")) return;
        click("Check new Lift script"); break;
    case 3:
    case 6:
    case 11:
        if (!check(status==JUDAS_SCENE_READY,"preview ready")) return;
        click("Apply checked change"); break;
    case 4: click("Read selected script"); break;
    case 5: click("Check two metre height"); break;
    case 7: {
        auto *window=ImGui::FindWindowByName("JudasJS developer tools");
        auto *tools=c.sourceEditor;
        if (!check(window && tools && tools->editing && tools->loadedBytes.find("y:1")!=std::string::npos &&
                   strstr(tools->edit.data(),"y:2"),"source draft separate from saved file")) return;
        ImGui::ActivateItemByID(window->GetID("Save source"));
        break;
    }
    case 8:
        if (!check(c.sourceEditor && !c.sourceEditor->editing &&
                   c.sourceEditor->loadedBytes.find("y:2")!=std::string::npos,"Save source")) return;
        ui.showScriptTools=false;
        break;
    case 9: if (panel) ImGui::SetWindowFocus(panel->Name); break;
    case 10: click("Preview attachment"); break;
    case 12: {
        std::string error;
        if (!check(attached() && set.Act(*entry,EditorPluginHost::Action::Disable),"binding survives unload")) return;
        doc.Undo();
        if (!check(!doc.IsDirty() && !attached(),"binding undo")) return;
        doc.Redo();
        check(attached() && doc.Save(error),"binding redo and save");
        app.m_quit=true;
        break;
    }
    }
    ++liftStep;
    liftAt=autotestFrame+4;
}

void EditorAutomation::RunOutdoorCheck(const std::string &mode, EditorRequests &requests) {
    if (autotestFrame<12) return;
    auto &set=app.m_shell.plugins;
    auto &doc=app.m_document;
    auto &scene=doc.GetScene();
    auto c=app.Context(requests);
    auto check=[&](bool ok,const char *label){
        navigationCheck(ok,label);
        if (!ok) app.m_quit=true;
        return ok;
    };
    const bool planet=mode=="outdoor-planet";
    auto *entry=set.Find("outdoor");
    if (autotestFrame==12 && !check(app.m_project.Settings().name=="Outdoor Fixture" && scene.Find(1) &&
               scene.Find(2) && scene.Find(64) && (!planet || scene.Find(3)),"outdoor fixture")) return;
    if (mode=="outdoor-cold") {
        if (!authorPlayFrames && app.m_panels.mode==EditorMode::Edit) {
            auto *road=scene.Find(100), *water=scene.Find(101);
            if (!check(!entry && scene.Find(64)->ui && scene.Find(2)->navigationLink &&
                       road && road->body && road->render && water && water->basicWater &&
                       scene.Find(1)->landscape->asset!="8a22000000000000000000000000000e",
                       "cold outdoor bindings without plugin")) return;
            requests.play=true;
            ++authorPlayFrames;
        } else if (app.m_panels.mode==EditorMode::Play && ++authorPlayFrames==24) {
            check(c.runtime && c.runtime->RuntimeDefinition(100) && c.runtime->RuntimeDefinition(101) &&
                  c.runtime->RuntimeDefinition(64),"outdoor Play owners");
            requests.stop=true;
        } else if (authorPlayFrames>=24 && app.m_panels.mode==EditorMode::Edit) {
            check(!doc.IsDirty(),"outdoor Stop clean");
            app.m_quit=true;
        }
        return;
    }
    if (!entry) { check(false,"outdoor bundle"); return; }
    if (autotestFrame==12) {
        check(set.Act(*entry,EditorPluginHost::Action::Enable),"enable Outdoor");
        return;
    }
    auto *panel=ImGui::FindWindowByName(entry->host.WindowName().c_str());
    if (autotestFrame==15) {
        auto *dock=ImGui::FindWindowByName("Hierarchy");
        if (!check(panel && dock && dock->DockId,"Outdoor dock")) return;
        ImGui::DockBuilderDockWindow(panel->Name,dock->DockId);
    }
    if (autotestFrame==17 && panel) ImGui::SetWindowFocus(panel->Name);
    if (autotestFrame<20 || (autotestFrame-20)%4) return;
    auto click=[&](const char *label){
        if (check(panel && !panel->Hidden,label)) ImGui::ActivateItemByID(panel->GetID(label));
    };
    auto bytes=[&] { std::string text; SaveSceneToString(scene,text); return text; };
    auto status=entry->selection.AuthorStatus();
    const int step=(autotestFrame-20)/4;
    if (step==0) { doc.Select(2); click("Carve pond"); return; }
    if (step==1) {
        if (!check(status==JUDAS_SCENE_REJECTED && !doc.CanUndo(),"wrong pond owner refused")) return;
        click("Add path"); return;
    }
    if (step==2) {
        if (check(status==JUDAS_SCENE_READY,"road preview")) doc.Select(1);
        return;
    }
    if (step==3 && !check(status==JUDAS_SCENE_REJECTED && !doc.CanUndo() && !doc.IsDirty(),
                          "changed selection cancels ticket")) return;
    const char *actions[]={"Raise ground","Add path","Carve pond","Link banks","Bind workshop HUD","Raise planet"};
    const unsigned owners[]={1,1,1,2,64,3};
    int index=(planet?5:0)+(step-3)/3;
    if (index==(planet?6:5)) {
        std::string error;
        check(doc.Save(error),"outdoor saved");
        app.m_quit=true;
        return;
    }
    if (step%3==0) {
        doc.Select(owners[index]);
        outdoorBefore=bytes();
        click(actions[index]);
    } else if (step%3==1) {
        if (check(status==JUDAS_SCENE_READY && bytes()==outdoorBefore,entry->selection.AuthorMessage().c_str()))
            click("Apply preview");
    } else {
        const auto after=bytes();
        if (!check(status==JUDAS_SCENE_DONE && after!=outdoorBefore,entry->selection.AuthorMessage().c_str())) return;
        doc.Undo();
        if (!check(bytes()==outdoorBefore,"one Undo restores outdoor scene")) return;
        doc.Redo();
        check(bytes()==after,"one Redo restores outdoor edit");
    }
}

void EditorAutomation::RunRouteCheck(const std::string &mode, EditorRequests &requests) {
    if (autotestFrame<12) return;
    auto &set=app.m_shell.plugins;
    auto &doc=app.m_document;
    auto &scene=doc.GetScene();
    auto c=app.Context(requests);
    auto *entry=set.Find("routes");
    auto check=[&](bool ok,const char *label){
        navigationCheck(ok,label);
        if (!ok) app.m_quit=true;
        return ok;
    };
    if (app.m_project.Settings().name!="Routes Fixture" || !scene.Find(3) ||
        !scene.Find(4) || !scene.Find(4)->navigationSurface) { check(false,"routes fixture"); return; }
    auto bound=[&]{return !scene.Find(4)->navigationSurface->asset.empty();};
    if (mode=="routes-cold") {
        if (!authorPlayFrames) {
            if (!check(!entry && bound(),"cold surface without plugin")) return;
            requests.play=true;
            ++authorPlayFrames;
        } else if (app.m_panels.mode==EditorMode::Play && ++authorPlayFrames==30) {
            check(c.runtime && c.runtime->Navigation().FindPath({-4,0,0},{4,0,0}).status==NavigationPath::Status::Complete,
                  "complete eight metre route in Play");
            requests.stop=true;
        } else if (authorPlayFrames>=30 && app.m_panels.mode==EditorMode::Edit) {
            check(!doc.IsDirty(),"route Stop clean");
            app.m_quit=true;
        }
        return;
    }
    if (!entry) { check(false,"routes bundle"); return; }
    if (autotestFrame==12) {
        doc.Select(3);
        check(set.Act(*entry,EditorPluginHost::Action::Enable),"enable Routes");
        return;
    }
    auto *panel=ImGui::FindWindowByName(entry->host.WindowName().c_str());
    if (autotestFrame==15) {
        auto *dock=ImGui::FindWindowByName("Hierarchy");
        if (!check(panel && dock && dock->DockId,"Routes dock")) return;
        ImGui::DockBuilderDockWindow(panel->Name,dock->DockId);
    }
    if (autotestFrame==17 && panel) ImGui::SetWindowFocus(panel->Name);
    if (autotestFrame<20 || autotestFrame<liftAt) return;
    auto status=entry->selection.AuthorStatus();
    auto click=[&](const char *label){
        if (check(panel && !panel->Hidden,label)) ImGui::ActivateItemByID(panel->GetID(label));
        liftAt=autotestFrame+2;
    };
    if (status==JUDAS_SCENE_REJECTED && liftStep!=1 && liftStep!=8) {
        check(false,entry->selection.AuthorMessage().c_str()); return;
    }
    switch (liftStep) {
    case 0: click("Bake navigation"); break;
    case 1:
        if (!check(status==JUDAS_SCENE_REJECTED && !doc.CanUndo(),"non-surface rejected")) return;
        doc.Select(4); click("Bake navigation"); break;
    case 2:
        if (!check(status==JUDAS_TASK_RUNNING || status==JUDAS_SCENE_READY,"cancelable task")) return;
        click("Cancel"); break;
    case 3:
        if (!check(status==JUDAS_SCENE_IDLE && !bound() && !doc.IsDirty(),"cancel leaves scene clean")) return;
        click("Bake navigation"); break;
    case 4:
        if (!check(set.Act(*entry,EditorPluginHost::Action::Reload) &&
                   entry->selection.AuthorStatus()==JUDAS_SCENE_IDLE && !bound(),"reload drops task")) return;
        liftAt=autotestFrame+6; break;
    case 5: click("Check sources"); break;
    case 6:
        if (status==JUDAS_TASK_RUNNING) { ++processPhase; return; }
        if (!check(status==JUDAS_SCENE_DONE && !bound() && !doc.IsDirty(),"source check read only")) return;
        click("Bake navigation"); break;
    case 7:
        if (status==JUDAS_TASK_RUNNING) { ++processPhase; return; }
        if (!check(status==JUDAS_SCENE_READY,"bake ticket before edit")) return;
        doc.BeginEdit();
        scene.Find(3)->name="Newer floor";
        doc.CommitEdit(false);
        break;
    case 8:
        if (!check(status==JUDAS_SCENE_REJECTED && scene.Find(3)->name=="Newer floor" && !bound(),
                   "stale bake preserves newer edit")) return;
        click("Bake navigation"); break;
    case 9:
        if (status==JUDAS_TASK_RUNNING) { ++processPhase; return; }
        if (!check(status==JUDAS_SCENE_READY && processPhase>0,"editor advanced while worker ran")) return;
        click("Bind bake"); break;
    case 10: {
        if (!check(status==JUDAS_SCENE_DONE && bound(),"surface bound")) return;
        auto id=scene.Find(4)->navigationSurface->asset;
        doc.Undo();
        if (!check(!bound() && scene.Find(3)->name=="Newer floor","undo only binding")) return;
        doc.Redo();
        std::string error;
        check(scene.Find(4)->navigationSurface->asset==id && doc.Save(error),"redo and save navigation");
        app.m_quit=true;
        break;
    }
    }
    ++liftStep;
}

// The driver activates public panel controls only. The external consumer owns
// every object, component, gameplay source and binding.
void EditorAutomation::RunBuilderCheck(const std::string &mode, EditorRequests &requests) {
    if (autotestFrame<12) return;
    auto &plugins=app.m_shell.plugins;
    auto *entry=plugins.Find("builder");
    auto &doc=app.m_document;
    auto &scene=doc.GetScene();
    auto c=app.Context(requests);
    auto check=[&](bool ok,const char *label){
        navigationCheck(ok,label);
        if (!ok) app.m_quit=true;
        return ok;
    };
    if (app.m_project.Settings().name!="Beacon Starter") { check(false,"wrong project"); return; }
    auto ready=[&]{
        auto *player=scene.Find(1);
        return scene.Objects().size()==8 && player && player->ui && player->scripts.size()==1 &&
               c.assets.Find(player->scripts.front().asset) && scene.Find(2) && scene.Find(2)->render;
    };
    if (mode=="builder-cold") {
        if (!authorPlayFrames) {
            if (!check(!entry && ready() && !doc.IsDirty(),"ordinary cold game without builder")) return;
            doc.Select(2);
            std::string error;
            const auto start=scene.Find(2)->transform.position;
            if (!check(doc.SetSelectionAxis(EditorDocument::LocalField::Position,0,1,true,error) &&
                       scene.Find(2)->transform.position.x==start.x+1 && doc.IsDirty(),
                       "ordinary beacon transform")) return;
            doc.Undo();
            if (!check(scene.Find(2)->transform.position==start && !doc.IsDirty(),"beacon transform restored")) return;
            requests.play=true;
            ++authorPlayFrames;
        } else if (app.m_panels.mode==EditorMode::Play && ++authorPlayFrames==40) {
            check(c.runtime && c.runtime->RuntimeDefinition(1),"cold player in Play");
            requests.stop=true;
        } else if (authorPlayFrames>=40 && app.m_panels.mode==EditorMode::Edit) {
            check(ready() && !doc.IsDirty(),"game unchanged after Stop");
            app.m_quit=true;
        }
        return;
    }
    if (!entry) { check(false,"missing Game Builder"); return; }
    if (autotestFrame==12) {
        check(scene.Objects().empty() && !doc.IsDirty() && plugins.Act(*entry,EditorPluginHost::Action::Enable),
              "empty scene before enabling builder");
        return;
    }
    auto *panel=ImGui::FindWindowByName(entry->host.WindowName().c_str());
    if (autotestFrame==15) {
        auto *dock=ImGui::FindWindowByName("Hierarchy");
        if (!check(panel && dock && dock->DockId,"builder dock")) return;
        if (!check(panel->Size.x >= std::min(300.f, ImGui::GetMainViewport()->WorkSize.x * .7f),
                   "builder opens at a readable width before docking")) return;
        ImGui::DockBuilderDockWindow(panel->Name,dock->DockId);
    }
    if (autotestFrame==17 && panel) ImGui::SetWindowFocus(panel->Name);
    if (autotestFrame<20 || autotestFrame<liftAt) return;
    auto status=entry->selection.AuthorStatus();
    if (status==JUDAS_SCRIPT_CHECKING) return;
    if (status==JUDAS_SCENE_REJECTED) { check(false,entry->selection.AuthorMessage().c_str()); return; }
    const char *steps[]={"Preview arena","Discard","Preview arena","Apply","Check rules","Apply",
                         "Preview HUD","Apply","Read rules","Preview rules","Apply"};
    if (liftStep==2 && !check(scene.Objects().empty() && !doc.CanUndo(),"discard leaves blank")) return;
    if (liftStep==4) {
        if (!check(scene.Objects().size()==8 && doc.CanUndo(),"arena built")) return;
        doc.Undo();
        if (!check(scene.Objects().empty(),"arena undo")) return;
        doc.Redo();
    }
    if (liftStep==11) {
        if (!check(ready(),"builder authored the game")) return;
        doc.Undo();
        if (!check(scene.Find(1)->scripts.empty() && scene.Find(1)->ui,"attachment undo keeps HUD")) return;
        doc.Redo();
        std::string error;
        check(ready() && doc.Save(error),"builder game saved");
        app.m_quit=true;
        return;
    }
    auto label=steps[liftStep++];
    if (!check(panel && !panel->Hidden && (std::string(label)!="Apply" || status==JUDAS_SCENE_READY),label)) return;
    ImGui::ActivateItemByID(panel->GetID(label));
    liftAt=autotestFrame+5;
}

void EditorAutomation::RunContextCheck(EditorRequests &requests) {
    if (autotestFrame < 12) return;
    auto &plugins = app.m_shell.plugins;
    auto *entry = plugins.Find("context");
    auto &doc = app.m_document;
    auto check = [&](bool ok, const char *label) {
        navigationCheck(ok, label);
        if (!ok) app.m_quit = true;
        return ok;
    };
    if (!entry || autotestFrame > 180) { check(false, "context fixture"); return; }
    auto &host = entry->host;
    auto *panel = ImGui::FindWindowByName(host.WindowName().c_str());
    const auto epoch = doc.ContextEpoch();
    const auto revision = doc.Generation();
    std::string error;
    switch (autotestFrame) {
    case 12:
        doc.Select(3);
        check(doc.Selected()==3 && plugins.Act(*entry, EditorPluginHost::Action::Enable), "context enabled");
        break;
    case 16:
        if (check(panel && !panel->Hidden, "prompt visible"))
            ImGui::ActivateItemByID(panel->GetID("Prompt"));
        break;
    case 19: ImGui::GetIO().AddInputCharactersUTF8("café"); break;
    case 22: ImGui::GetIO().AddKeyEvent(ImGuiKey_Enter, true); break;
    case 23: ImGui::GetIO().AddKeyEvent(ImGuiKey_Enter, false); break;
    case 28:
        doc.Select(3);
        if (check(doc.ContextEpoch()==epoch && panel, "unchanged selection stable"))
            ImGui::ActivateItemByID(panel->GetID("Preview"));
        break;
    case 32:
        if (!check(entry->selection.AuthorStatus()==JUDAS_SCENE_READY, "pending preview")) return;
        host.ShowPanel(false);
        doc.Select(0);
        doc.Select(3);
        check(epoch!=doc.ContextEpoch() && doc.Generation()==revision, "hidden selection ABA");
        break;
    case 35: case 45: case 55: host.ShowPanel(true); break;
    case 42:
        if (!check(entry->selection.AuthorStatus()==JUDAS_SCENE_REJECTED && !doc.IsDirty(), "expired preview")) return;
        host.ShowPanel(false);
        if (!check(app.OpenScene(doc.Path(), error), "same path reload")) return;
        doc.Select(3);
        check(epoch!=doc.ContextEpoch(), "reload epoch");
        break;
    case 52: {
        host.ShowPanel(false);
        const auto original = app.m_project.ProjectFile();
        const char *other = std::getenv("JUDAS_CONTEXT_OTHER");
        if (!other) { check(false, "second project"); return; }
        for (const auto &path : {std::string(other), original}) {
            const auto before = doc.ContextEpoch();
            if (!check(app.OpenProject(path,error) && before!=doc.ContextEpoch(), "project replacement")) return;
            // Fresh document counters deliberately collide on the same reused object ID.
            doc = EditorDocument{};
            if (!check(app.OpenScene("Scenes/start.judas",error), "matching scene")) return;
            doc.Select(3);
            if (!check(doc.Selected()==3 && doc.ContextEpoch()!=epoch, "new identity")) return;
        }
        break;
    }
    case 63: requests.play=true; break;
    case 85:
        if (check(app.m_panels.mode==EditorMode::Play, "context Play")) requests.stop=true;
        break;
    case 100:
        check(app.m_panels.mode==EditorMode::Edit && host.Enabled() && !doc.IsDirty(), "context complete");
        app.m_quit=true;
        break;
    }
}
