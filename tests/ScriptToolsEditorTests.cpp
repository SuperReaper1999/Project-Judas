#include "editor/ScriptTools.h"
#include "SceneFingerprint.h"
#include "EngineHost.h"
#include "RuntimeWorld.h"
#include "SceneSerialization.h"
#include "Project.h"
#include "ScreenshotWriter.h"
#include "imgui.h"
#include "imgui_impl_sdl2.h"
#include "imgui_impl_opengl3.h"
#include <SDL2/SDL.h>
#include "glad/gl.h"
#include <thread>
#include <mutex>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <cstdio>
static int failures=0,checks=0;
static void Check(bool ok,const char* label){++checks;if(!ok)++failures;std::printf("%s %s\n",ok?"PASS":"FAIL",label);}
static void NewFrame(){ImGui_ImplOpenGL3_NewFrame();ImGui_ImplSDL2_NewFrame();ImGui::NewFrame();}
static void Key(SDL_Window* w,SDL_Scancode code,bool down){SDL_Event e{};e.type=down?SDL_KEYDOWN:SDL_KEYUP;e.key.windowID=SDL_GetWindowID(w);e.key.keysym.scancode=code;e.key.keysym.sym=SDL_GetKeyFromScancode(code);SDL_PushEvent(&e);}
int main(){
    EngineHost host;std::string error;Check(host.Init("M94 editor tools functional test",960,800,false,error),"real SDL/OpenGL editor host");
    auto& window=host.GetWindow();ImGui::CreateContext();ImGui::GetIO().IniFilename=nullptr;ImGui_ImplSDL2_InitForOpenGL(window.NativeWindow(),window.NativeGLContext());ImGui_ImplOpenGL3_Init("#version 330 core");window.SetEventHook([](const SDL_Event& e){ImGui_ImplSDL2_ProcessEvent(&e);});
    Project project;Check(project.Load("projects/developer_lab/developer_lab.judasproj",error),"ordinary editable developer project");host.OpenProjectAssets(project.RootDir(),project.AssetsDir());
    Scene scene;Check(LoadSceneFromFile(project.StartupScenePath(),scene,error),"normal scene loading");auto& probe=scene.CreateObject("editor pause physical probe");auto probeId=probe.id;probe.body=SceneBodyComponent{};probe.body->motion=SceneBodyMotion::Dynamic;probe.body->mass=2;probe.transform.position={0,6,0};RuntimeWorld world;Check(world.Build(scene,&host.Resources(),error),"normal world construction");
    auto probeBody=world.RuntimeBody(probeId);world.Physics().SetLinearVelocity(probeBody,{1,-3,0});
    auto& vm=world.PrepareScriptTools();ScriptTools tools;tools.visible=true;tools.enabled=true;tools.points={{"Assets/scripts/worker.js",10,true}};
    std::vector<ScriptDebugStop> stops;
    unsigned stoppedShellDraws=0,stoppedShellPresents=0;

    vm.SetDebugger([&](const ScriptDebugStop& stop){
        const auto physicalBefore=world.Physics().GetTransform(probeBody);const auto velocityBefore=world.Physics().GetLinearVelocity(probeBody);
        stops.push_back(stop);const auto states=vm.Capture();auto before=states;
        if(stops.size()==2) {
            tools.drawStoppedShell=[&] {
                ++stoppedShellDraws;
                ImGui::Begin("Frozen scene snapshot");
                ImGui::TextUnformatted("Stopped-mode presentation only");
                ImGui::End();
            };
            tools.presentStoppedShell=[&] {
                ++stoppedShellPresents;
                glBindFramebuffer(GL_FRAMEBUFFER,0);
                glViewport(0,0,window.Width(),window.Height());
                glClearColor(.025f,.03f,.045f,1);
                glClear(GL_COLOR_BUFFER_BIT|GL_DEPTH_BUFFER_BIT);
                ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
                window.SwapBuffers();
            };
        }
        std::thread key([&]{SDL_Delay(90);Key(window.NativeWindow(),SDL_SCANCODE_F10,true);SDL_Delay(40);Key(window.NativeWindow(),SDL_SCANCODE_F10,false);});
        auto action=tools.Pause(stop,host);key.join();
        if(stops.size()==1){std::vector<unsigned char> pixels;host.GetRenderer().CaptureFrame(window.Width(),window.Height(),pixels);Check(WriteRgbPng(".cache/m94/editor-stopped.png",window.Width(),window.Height(),pixels),"stopped editor framebuffer captured");}
        Check(world.Physics().GetTransform(probeBody).position==physicalBefore.position&&world.Physics().GetLinearVelocity(probeBody)==velocityBefore,"moving physical body remains unchanged throughout debugger UI pause");
        Check(action==ScriptDebugAction::Over,"actual SDL F10 resumes nested debugger UI with step-over");
        auto after=vm.Capture();bool same=after.size()==before.size();for(size_t i=0;same&&i<after.size();++i)same=after[i].entity==before[i].entity&&after[i].json==before[i].json;
        Check(same,"inspection UI leaves all declared script state unchanged while stopped");
        return stops.size()<2?action:ScriptDebugAction::Continue;
    });vm.SetBreakpoints(tools.points);
    // A separate bounded watchdog only closes this test window on failure.
    bool finished=false;std::mutex mutex;
    std::thread watchdog([&]{for(int i=0;i<200;++i){SDL_Delay(50);std::lock_guard<std::mutex> lock(mutex);if(finished)return;}SDL_Event e{};e.type=SDL_QUIT;SDL_PushEvent(&e);});
    NewFrame();world.UpdateScripts(&window.Input(),.016f);ImGui::EndFrame();
    Check(stops.size()==2&&stops[0].frames[0].line==10&&stops[1].frames[0].line==11,"real editor pause loop steps an actual project callback");
    Check(tools.clockReset&&!tools.stopRequested,"debugger requests clock reset and preserves Play");
    Check(stoppedShellDraws>0&&stoppedShellDraws==stoppedShellPresents,
          "hosted debugger draws and presents its safe shell without replacing the VM pause boundary");
    tools.drawStoppedShell={};tools.presentStoppedShell={};

    auto prior=world.Physics().GetTransform(probeBody).position;world.Physics().Step(1.f/60);Check(world.Physics().GetTransform(probeBody).position!=prior,"physical pause probe actually moves when authoritative physics is advanced");
    vm.SetDebugger({});NewFrame();tools.Panel(&world,host.Assets());ImGui::Render();ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());window.SwapBuffers();
    Check(vm.Diagnostics().empty(),"scene and developer panel remain fault-free after resuming");
    tools.reloadRequested=true;tools.preserve=true;
    bool publishStatus=tools.ApplyReload(world);
    const auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(30);
    if (vm.ReloadPending()) {
        Check(!vm.HasReloaded(),"compiling a candidate leaves the previous session live");
        world.UpdateScripts(&window.Input(),.016f);
        const auto latest=vm.Capture(true);
        while (vm.ReloadPending()&&std::chrono::steady_clock::now()<deadline) {
            window.PollEvents();
            SDL_Delay(10);
            publishStatus=tools.ApplyReload(world);
        }
        const auto after=vm.Capture(true);
        bool retained=!latest.empty()&&latest.size()==after.size();
        for(size_t i=0;i<latest.size()&&retained;++i)
            retained=latest[i].entity==after[i].entity&&latest[i].slot==after[i].slot&&latest[i].json==after[i].json;
        Check(!vm.ReloadPending()&&retained,"editor publishes asynchronously with the final pre-swap state");
    }
    world.UpdateScripts(&window.Input(),.016f);
    Check(vm.HasReloaded()&&vm.Diagnostics().empty(),"editor reload action replaces the session at a callback boundary");
    Check(publishStatus&&!tools.ApplyReload(world)&&tools.status.find("Reloaded")!=std::string::npos,
          "reload replaces the previous footer status once, leaving later editor messages alone");
    {std::lock_guard<std::mutex> lock(mutex);finished=true;}watchdog.join();
    auto owned=std::filesystem::absolute(".cache/m94/editor-source-edit");std::filesystem::remove_all(owned);std::filesystem::create_directories(owned/"Assets");
    auto source=owned/"Assets/test.js";{std::ofstream(source)<<"export const oldValue=1;";}
    AssetDatabase editable;editable.Scan(owned.string(),(owned/"Assets").string());AssetRecord record;Check(editable.Track(source.string(),record,error),"tracked source edit fixture");
    tools.file="Assets/test.js";tools.sourcePath=source.string();tools.loadedBytes="export const oldValue=1;";std::string changed="export const newValue=2;";tools.edit.assign(changed.begin(),changed.end());tools.edit.push_back(0);
    Check(tools.SaveSourceEdits(editable),"editor saves source through owned staging and atomic replacement");
    tools.checkedAsset=record.id;
    Check(SceneFingerprintSha256File(record.path+kAssetMetaExtension,tools.checkedMeta,error),"capture checked source metadata");
    {std::ofstream(record.path+kAssetMetaExtension,std::ios::app)<<"\n";}
    tools.edit[0]='X';
    Check(!tools.SaveSourceEdits(editable) && tools.status.find("identity changed")!=std::string::npos,
          "source draft refuses changed metadata");
    std::ifstream kept(source);
    Check(std::string(std::istreambuf_iterator<char>(kept),{})==changed,"metadata conflict preserves prior source");
    tools.edit[0]='e';
    {std::ofstream(source)<<"// externally edited\n";}
    Check(!tools.SaveSourceEdits(editable)&&tools.status.find("externally")!=std::string::npos,"editor rejects overwriting externally changed source");
    std::ifstream result(source);std::string bytes{std::istreambuf_iterator<char>(result),{}};Check(bytes=="// externally edited\n","external source bytes preserved on rejected edit");
    tools.file.clear();tools.editing=false;
    Check(tools.OpenForEditing(record.relativePath,editable)&&tools.visible&&tools.editing&&tools.loadedBytes==bytes,
          "inspector Edit script opens actual current source directly for editing");
    const std::string unsaved="// my unsaved work\n";tools.edit.assign(unsaved.begin(),unsaved.end());tools.edit.push_back(0);
    const auto other=owned/"Assets/other.js";{std::ofstream(other)<<"export default class {}";}AssetRecord otherRecord;Check(editable.Track(other.string(),otherRecord,error),"second editable script fixture");
    Check(!tools.OpenForEditing(otherRecord.relativePath,editable)&&tools.file==record.relativePath&&std::string(tools.edit.data())==unsaved,
          "opening a different inspector script cannot discard unsaved source edits");
    const std::string setup="import {ui} from 'judas';\nexport default class {\n"
        " start(){ this.doc=ui.get('shop'); }\n uiUpdate(){ this.doc.modal=true; }\n";
    {std::ofstream(other)<<setup<<"}\n";}
    ScriptTools advice;
    advice.CheckProject(editable,true);
    const auto warnings=advice.restoreWarnings;
    Check(advice.projectDiagnostics.empty()&&warnings.size()==1&&
          warnings.front().find("Assets/other.js:3:11: warning [restore]")!=std::string::npos,
          "full-world preflight points to temporary setup without turning it into a compile error");
    advice.CheckProject(editable,false);
    Check(advice.projectDiagnostics.empty()&&advice.restoreWarnings.empty(),
          "switching save policy clears inapplicable full-world advice");
    advice.CheckProject(editable,true);
    Check(advice.restoreWarnings==warnings,"reused code retains the same source advice");
    {std::ofstream(other)<<setup<<" restore(){ this.doc=ui.get('shop'); }\n}\n";}
    advice.CheckProject(editable,true);
    Check(advice.projectDiagnostics.empty()&&advice.restoreWarnings.empty(),
          "rechecking the corrected source clears the warning");
    world.Destroy();window.SetEventHook(nullptr);ImGui_ImplOpenGL3_Shutdown();ImGui_ImplSDL2_Shutdown();ImGui::DestroyContext();host.Shutdown();
    std::printf("M94_EDITOR %d checks %d failures\n",checks,failures);return failures?1:0;
}
