#include "editor/EditorPanels.h"
#include "editor/BrowserExportWorkflow.h"
#include "editor/EditorDocument.h"
#include "Project.h"
#include "editor/ProjectSettingsHistory.h"
#include "imgui.h"
#include "imgui_internal.h"
#include <chrono>
#include <filesystem>
#include <iostream>
#include <fstream>
#include <thread>
namespace {
int checks=0,failures=0;
void Check(bool v,const char* what){++checks;failures+=!v;std::cout<<(v?"PASS ":"FAIL ")<<what<<'\n';}
}
int main(){
    const auto root=std::filesystem::temp_directory_path()/("judas-water-settings-"+std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    Project project;std::string error;
    Check(Project::CreateNew(root.string(),"Settings workflow",project,error),"create ordinary project");
    ImGui::CreateContext();auto& io=ImGui::GetIO();io.IniFilename=nullptr;io.LogFilename=nullptr;io.DisplaySize={1280,800};io.DeltaTime=1.f/60;
    unsigned char* pixels;int width,height;io.Fonts->GetTexDataAsRGBA32(&pixels,&width,&height);
    EditorPanelState state;state.project=&project;state.showProjectSettings=true;state.mode=EditorMode::Edit;EditorRequests requests;EditorDocument doc;
    auto frame=[&](){requests={};ImGui::NewFrame();ImGui::SetNextWindowPos({20,20},ImGuiCond_Always);PollBrowserExportWorkflow(state);DrawProjectSettingsPanel(doc,state,requests);DrawEditorBuildExportPanel(state,requests);DrawBrowserExportWindow(state,requests);ImGui::Render();};
    auto child=[&](const char* component)->ImGuiWindow*{for(auto* w:ImGui::GetCurrentContext()->Windows)if(w->ParentWindow&&std::string(w->ParentWindow->Name)=="Project Settings"&&std::string(w->Name).find(std::string("/")+component+"_")!=std::string::npos)return w;return nullptr;};
    auto activate=[&](ImGuiWindow* w,const char* label){Check(w!=nullptr,"actual settings window available");if(w){ImGui::ActivateItemByID(w->GetID(label));frame();frame();}};
    frame();frame();
    activate(child("Categories"),"Android permissions");
    Check(project.Settings().androidPermissions.empty(),"a new game has no Android permissions");
    activate(child("Settings"),"Camera");
    activate(child("Settings"),"Approximate only");
    Check(project.Settings().androidPermissions==std::vector<std::string>{"camera","location"},
          "game selects a camera and approximate location");
    activate(child("Settings"),"Precise and approximate");
    Check(project.Settings().androidPermissions==std::vector<std::string>{"camera","preciseLocation"},
          "precise option replaces the approximate-only declaration");
    state.mode=EditorMode::Play;
    activate(child("Settings"),"Remove all permissions");
    Check(project.Settings().androidPermissions.size()==2,"Play cannot edit manifest permissions");
    state.mode=EditorMode::Edit;
    activate(child("Settings"),"Remove all permissions");
    Check(project.Settings().androidPermissions.empty(),"touch-only configuration clears declarations");
    activate(child("Categories"),"World and persistence");
    Check(project.Settings().saveMode=="world","world restore remains the default");
    activate(child("Settings"),"Off");
    Check(project.Settings().saveMode=="off","disable slots via project settings");
    activate(child("Settings"),"Progress only");
    Check(project.Settings().saveMode=="progress","enable independent progress");
    state.mode=EditorMode::Play;activate(child("Settings"),"Off");
    Check(project.Settings().saveMode=="progress","Play cannot change the save policy");
    state.mode=EditorMode::Edit;
    project.Settings().progressVersion=3;frame();
    Check(project.Save(error)&&!doc.IsDirty(),"save policy without editing a scene");
    Project profile;
    Check(profile.Load(project.ProjectFile(),error)&&profile.Settings().saveMode=="progress"&&
          profile.Settings().progressVersion==3&&profile.Settings().androidPermissions.empty(),
          "new editor session opens a progress-only game without permissions");
    activate(child("Settings"),"Full world");
    Check(project.Settings().saveMode=="world","full-world restore can be selected again");
    activate(child("Categories"),"Experimental");
    Check(!project.Settings().advancedFluidDynamics,"fresh project leaves advanced fluids disabled");

    activate(child("Settings"),"Advanced Fluid Dynamics");
    Check(!project.Settings().advancedFluidDynamics&&ImGui::IsPopupOpen("Enable experimental fluid physics?",ImGuiPopupFlags_AnyPopupId),"checkbox opens explicit warning without enabling the solver");
    activate(ImGui::FindWindowByName("Enable experimental fluid physics?"),"Cancel");
    Check(!project.Settings().advancedFluidDynamics,"warning cancel does not opt in");
    activate(child("Settings"),"Advanced Fluid Dynamics");
    activate(ImGui::FindWindowByName("Enable experimental fluid physics?"),"Enable experimental fluids");
    Check(project.Settings().advancedFluidDynamics,"warning confirmation explicitly opts in");

    Check(project.IsDirty()&&!doc.IsDirty(),"project dirty state is independent of clean scene ownership");
    activate(ImGui::FindWindowByName("Project Settings"),"Save project");
    // Queue once more and inspect that exact frame's ordinary editor request.
    ImGui::ActivateItemByID(ImGui::FindWindowByName("Project Settings")->GetID("Save project"));frame();
    Check(requests.saveProject,"Save project button emits the real editor command");
    Check(project.Save(error)&&!project.IsDirty(),"ordinary project save resets its own dirty baseline");Project reopened;
    Check(reopened.Load(project.ProjectFile(),error)&&reopened.Settings().advancedFluidDynamics,"fresh editor session retains explicit opt-in in named project data");
    state.mode=EditorMode::Play;activate(child("Settings"),"Advanced Fluid Dynamics");Check(project.Settings().advancedFluidDynamics,"running world settings cannot be changed through disabled controls");
    state.mode=EditorMode::Edit;activate(child("Settings"),"Advanced Fluid Dynamics");Check(!project.Settings().advancedFluidDynamics,"explicit opt-out applies to next world");
    activate(child("Categories"),"Water");Check(project.Settings().basicWater&&project.Settings().waterSwimming,"basic water and swimming remain independent of opt-out");
    activate(child("Settings"),"Create basic water");
    ImGui::ActivateItemByID(child("Settings")->GetID("Create basic water"));frame();
    Check(requests.createKind=="basic-water","Water page uses ordinary scene create command");
    Check(project.IsDirty(),"unsaved opt-out is detected");
    Check(project.DiscardSettings(error)&&!project.IsDirty()&&project.Settings().advancedFluidDynamics,"discard returns exactly to saved project settings");
    ProjectSettingsHistory history;history.Observe(project);project.Settings().basicWater=false;history.Observe(project);
    Check(history.CanUndo()&&project.IsDirty(),"editor settings edit creates independent undo history");history.Undo(project);
    Check(project.Settings().basicWater&&!project.IsDirty()&&history.CanRedo(),"settings undo returns to saved baseline without dirtying scene");history.Redo(project);
    Check(!project.Settings().basicWater&&project.IsDirty(),"settings redo reapplies project edit");
    activate(child("Categories"),"Export");
    Check(!state.browserExport,"browser controls are absent without per-launch opt-in");
    activate(child("Settings"),"Open Build & Export...");
    auto* buildWindow=ImGui::FindWindowByName("Build & Export");
    Check(state.showBuildExport&&buildWindow,"export settings link opens the ordinary build window");
    if(buildWindow){
        ImGui::ActivateItemByID(buildWindow->GetID("Build for browser..."));frame();
        Check(!state.showBrowserExport,"build window keeps browser controls absent without launch opt-in");
        ImGui::ActivateItemByID(buildWindow->GetID("Export desktop game"));frame();
        Check(!requests.exportProject,"desktop export requires a destination");
        state.exportDestination=(root.parent_path()/"judas-settings-export-test").string();
        frame();ImGui::ActivateItemByID(buildWindow->GetID("Export desktop game"));frame();
        Check(requests.exportProject&&!requests.exportBrowser,"build window emits the ordinary saved desktop export request");
        state.mode=EditorMode::Play;
        ImGui::ActivateItemByID(buildWindow->GetID("Export desktop game"));frame();
        Check(!requests.exportProject,"build window cannot export during Play");
        state.mode=EditorMode::Edit;
    }
    state.showBuildExport=false;
#if defined(__linux__) && !defined(__ANDROID__)
    state.experimentalBrowserSupport=true;
    state.browserExport=std::make_shared<BrowserExportWorkflow>();
    state.browserExport->Initialize(project);
    state.browserExport->script=(root/"ready.py").string();
    // UI-only readiness fixture. Actual SDK/compiler integration is tested by
    // judas_browser_export_smoke; ordinary CI must not install Emscripten.
    {std::ofstream fixture(root/"ready.py");fixture<<"print('{\"kind\":\"judas-browser-preflight\",\"ready\":true,\"checks\":[{\"ok\":true,\"name\":\"UI fixture\",\"detail\":\"ready\"}]}')\n";}
    state.showBuildExport=true;frame();
    activate(ImGui::FindWindowByName("Build & Export"),"Build for browser...");
    for(int i=0;i<200&&!state.browserExport->ready;++i){frame();std::this_thread::sleep_for(std::chrono::milliseconds(10));}
    auto* browserWindow=ImGui::FindWindowByName("Export your game for the web");
    Check(state.showBrowserExport&&browserWindow,"browser export has its own focused window");
    Check(state.browserExport->ready,"setup is checked automatically without an extra user step");
    ImGui::ActivateItemByID(browserWindow->GetID("Build & play"));frame();
    Check(requests.exportBrowser&&!requests.exportProject&&state.browserExport->playAfterBuild,"one Build & play action requests saved-content export and automatic play");
    state.mode=EditorMode::Play;
    ImGui::ActivateItemByID(browserWindow->GetID("Build & play"));frame();
    Check(!requests.exportBrowser,"browser export cannot launch from Play");
    state.mode=EditorMode::Edit;
#else
    std::cout<<"SKIP browser compiler UI: Linux source host required\n";
#endif
    {std::ofstream external(project.ProjectFile(),std::ios::app);external<<"# external edit\n";}
    Check(!project.Save(error)&&project.IsDirty()&&error.find("externally")!=std::string::npos,"failed external-conflict save retains unsaved settings");
    ImGui::DestroyContext();std::filesystem::remove_all(root);
    std::cout<<"ProjectSettingsEditorTests: "<<checks<<" checks, "<<failures<<" failures\n";return failures?1:0;
}
