#include "vulkan/MeshWarmup.h"
#include "NetworkSession.h"
#include "PerformanceProfiler.h"
#include "Application.h"
#include "PhysicsEventDebugger.h"
#include "RuntimePhysicsDebugView.h"
#include "AppIcon.h"
#include "modding/ModRuntime.h"

#include <SDL2/SDL.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>
#include <stdexcept>

#include "EngineHost.h"
#include "InteractivePlay.h"
#include "RuntimeDiagnostics.h"
#include "RuntimeOptions.h"
#include "GameSettings.h"
#include <thread>
#include "RuntimeWorld.h"
#include "scripting/compiled/ModuleHost.h"
#include "Scene.h"
#include "SceneSession.h"
#include "SaveService.h"
#include "WorldStreaming.h"
#include "SceneSerialization.h"
#include "TestHarness.h"
#include "WorldCoordinates.h"
#include "WorldPresentation.h"
#include "ScreenshotWriter.h"
#include "StartupScreen.h"

namespace {
bool PrepareFirstFrame(EngineHost& host,RuntimeWorld& world,StartupScreen& splash,
                       ApplicationControl* control,std::string& error){
    const auto begin=SDL_GetPerformanceCounter();unsigned stable=0,frames=0;bool presented=false;
    host.Audio().SetApplicationSuspended(true);
    while(!host.GetWindow().ShouldClose()){
        host.PumpResources();bool ready=false;
        if(!world.PrepareStartup(host.GetRenderer(),host.GetWindow().Width(),host.GetWindow().Height(),ready,error))return false;
        bool scriptsStable=true;
        if(ready){
            const auto before=world.ScriptKeys();world.StartScripts(nullptr);
            if(before!=world.ScriptKeys()){stable=0;presented=false;scriptsStable=false;}
            if(!presented){world.PresentationScripts(nullptr,0,1);presented=true;}
            if(before!=world.ScriptKeys()){scriptsStable=false;presented=false;}
            if(!world.PrepareStartup(host.GetRenderer(),host.GetWindow().Width(),host.GetWindow().Height(),ready,error))return false;
        }
        ++frames;
        if(!splash.Present("Loading game assets",false,[&]{if(control&&control->loadingFrame)control->loadingFrame(host,world);}))return false;
        if(ready&&scriptsStable){if(++stable>=2)break;}else stable=0;
        SDL_Delay(1);
    }
    if(!host.GetWindow().ShouldClose()){
        world.PrepareStartupNavigation();
        world.PrepareStartupAudio();
    }
    splash.Finish();
    if(host.GetWindow().ShouldClose())return false;
    host.GetWindow().ClearPendingRequests();
    host.Audio().SetApplicationSuspended(!host.GetWindow().ApplicationActive());
    const double seconds=double(SDL_GetPerformanceCounter()-begin)/SDL_GetPerformanceFrequency();
    std::fprintf(stderr,"[Startup] Ready before gameplay; %.3f seconds, %u preparation passes, no simulation steps.\n",seconds,frames);
    return !host.GetWindow().ShouldClose();
}
}

int Application::Run(int argc, char** argv, ApplicationControl* control) {
    ProfileRun profileRun("standalone");
    ProfileFrame startupProfile("standalone startup",true);
    RuntimeOptions options;
    std::string error;
    if (!ParseRuntimeOptions(argc, argv, options, error)) {
        std::fprintf(stderr, "%s\n", error.c_str());
        return 1;
    }

#ifdef __EMSCRIPTEN__
    if(!options.project.IsLoaded()||options.project.Settings().advancedFluidDynamics) {
        std::fprintf(stderr,"Experimental browser games require a project with script-owned gameplay and Advanced Fluid Dynamics disabled\n");
        return 1;
    }
#endif

    if (control && options.IsTestRun()) {
        std::fprintf(stderr, "ApplicationControl requires the normal async loop, not JUDAS_TEST_SCRIPT.\n");
        return 1;
    }

    // The scene is parsed before any engine system exists so a bad file
    // is reported and exits cleanly rather than leaving partially built
    // state behind — the same fail-early rule every asset load follows.
    const auto originalScene=options.project.MakeRelative(options.scenePath);
    if(!JudasMods::PrepareSession(options.project,options.noMods,error)){std::fprintf(stderr,"%s\n",error.c_str());return 1;}
    if(options.project.ModSession())options.scenePath=options.project.Resolve(originalScene);
    Scene scene;
    if (!LoadSceneFromFile(options.scenePath, scene, error)) {
        std::fprintf(stderr, "%s\n", error.c_str());
        return 1;
    }
    const WorldCoordinates worldCoordinates(
        options.worldOriginOverride ? *options.worldOriginOverride : scene.Settings().worldOrigin);

    std::unique_ptr<GameSettings> settings;
    if (!options.IsTestRun() && options.project.IsLoaded())
        settings = std::make_unique<GameSettings>(options.project, options.windowWidth, options.windowHeight);
    const auto requestedBackend = settings ? settings->BackendRequest() : std::nullopt;
    auto hostOwner = std::make_unique<EngineHost>();
    const auto initHost = [&](std::optional<bool> backend) {
#if defined(JUDAS_VULKAN)
        const auto& objects = scene.Objects();
        const bool hasMeshes = std::any_of(objects.begin(), objects.end(), [](const auto& o) {
            return o.render && o.render->shape == SceneShape::Mesh;
        });
        JudasVulkan::RequestMeshWarmup(hasMeshes, scene.Settings().linearRendering);
#endif
        const bool initialized = hostOwner->Init(options.project.IsLoaded() ? options.project.Settings().name.c_str() : "Project Judas",
                               options.windowWidth, options.windowHeight,
                               !options.IsTestRun() && !(control && control->hidden), error,
                               control ? control->resourceTrace : ResourceTrace{}, false, backend);
#if defined(JUDAS_VULKAN)
        JudasVulkan::RequestMeshWarmup(false, false);
#endif
        return initialized;
    };
    if (!initHost(requestedBackend)) {
        if (requestedBackend == true) {
            settings->BackendFailed(error);
            std::fprintf(stderr, "Saved Vulkan preference could not start: %s. Trying OpenGL once.\n", error.c_str());
            hostOwner.reset();
            hostOwner = std::make_unique<EngineHost>();
            error.clear();
            if (!initHost(false)) {
                std::fprintf(stderr, "%s\n", error.c_str());
                return 1;
            }
        } else {
            std::fprintf(stderr, "%s\n", error.c_str());
            return 1;
        }
    }
    auto& host = *hostOwner;
    if (settings) settings->Attach(host);
    Window& window = host.GetWindow();
    Renderer& renderer = host.GetRenderer();
    std::unique_ptr<StartupScreen> splash;
    if(!options.IsTestRun())splash=std::make_unique<StartupScreen>(host);
    // Milestone 30: the project's assets are the only ones a scene can
    // reference; a scene outside any project resolves nothing.
    if (options.project.IsLoaded()) {
        if(options.project.ModSession())host.OpenContentView(options.project.ModSession()->assets);
        else host.OpenProjectAssets(options.project.RootDir(), options.project.AssetsDir());

        host.Resources().ConfigureVisualStreaming(uint64_t(options.project.Settings().visualBudgetMiB)*1024*1024);
        const auto& iconId = options.project.Settings().iconAsset;
        if (!iconId.empty()) {
            const auto* icon = host.Assets().Find(iconId);
            std::string iconError;
            if (!icon || icon->missing || icon->type != AssetType::Texture)
                std::fprintf(stderr, "Missing project app icon %s; using Judas icon.\n", iconId.c_str());
            else if (!ApplyAppIcon(window.NativeWindow(), icon->path, iconError))
                std::fprintf(stderr, "Project app icon: %s; using Judas icon.\n", iconError.c_str());
        }
        if(!host.GetWindow().Input().SetMap(options.project.Settings().input,error)){std::fprintf(stderr,"Input map: %s\n",error.c_str());return 1;}
        for (const AssetProblem& problem : host.Assets().Problems()) {
            std::fprintf(stderr, "Asset problem: %s: %s\n", problem.path.c_str(), problem.message.c_str());
        }
    }

    // Assets load asynchronously behind startup presentation. Later runtime
    // streaming retains its normal asynchronous behaviour. The scripted harness and
    // JUDAS_RESOURCE_MODE=blocking use the synchronous path instead (a
    // deterministic screenshot, and the M31 synchronous-versus-asynchronous
    // measurement).
    const char* resourceMode = std::getenv("JUDAS_RESOURCE_MODE");
    if (options.IsTestRun() || (resourceMode && std::string(resourceMode) == "blocking")) {
        host.Resources().SetBlockingMode(true);
    }

    if (control && control->hostReady) control->hostReady(host);

    // Hold source modules through scene changes, restores and the last destroy callback.
    using Scripts = JudasCompiled::ModuleHost;
    Scripts::Lease scripts;
    Scripts::Progress progress;
    if (splash && Scripts::load) {
        // A cold source build can take seconds. Service close events before
        // a world exists, without advancing gameplay or a simulation clock.
        progress = [&](const std::string &status) {
            if (!splash->Present(status)) return false;
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
            return true;
        };
    }
    if (options.project.IsLoaded() && !Scripts::Acquire(host.Assets(), scripts, error, progress)) {
        if (window.ShouldClose()) return 0;
        std::fprintf(stderr, "Cannot compile project scripts: %s\n", error.c_str());
        return 1;
    }
    auto worldOwner=std::make_unique<RuntimeWorld>();
    auto sceneControl=std::make_shared<SceneSession>(options.project,options.scenePath);
    sceneControl->gameSettings = settings.get();
    sceneControl->EnableSaves(options.project.IsLoaded());
    if(options.project.IsLoaded())worldOwner->audioGroups=options.project.Settings().audio;
    if(options.project.IsLoaded())worldOwner->ConfigureProject(options.project.Settings());
    worldOwner->SetSceneControl(sceneControl);
    RuntimeWorld& world=*worldOwner;
    if(splash)world.SetPreparationYield([&]{splash->Present("Preparing world");});
    if (!world.Build(scene, &host.Resources(), error, options.project.IsLoaded()?&options.project.Settings().classification:nullptr, options.project.IsLoaded()?&options.project.Settings().navigation:nullptr)) {
        std::fprintf(stderr, "Scene '%s' could not be instantiated: %s\n", options.scenePath.c_str(),
                     error.c_str());
        return 1;
    }
    world.SetPreparationYield({});
    if(!options.networkMode.empty())world.Network().SetLaunch(options.networkMode,options.networkAddress,options.networkPort,false);
    InteractivePlay play;
    play.FrameRate().Enable(options.showFps);
    if (!play.Begin(world, worldCoordinates, error)) {
        std::fprintf(stderr, "%s\n", error.c_str());
        return 1;
    }
    std::fprintf(stderr, "Project: %s (%s)\nScene: %s (%s)\nWorld origin (m): %.3f, %.3f, %.3f\n",
                 options.project.IsLoaded() ? options.project.Settings().name.c_str() : "(none)",
                 options.project.IsLoaded() ? options.project.ProjectFile().c_str() : "scene outside a project",
                 scene.Settings().name.c_str(), options.scenePath.c_str(), worldCoordinates.Origin().x,
                 worldCoordinates.Origin().y, worldCoordinates.Origin().z);

    // Prepare hidden props once assets are resident. Blocking launches
    // bypass the splash loop. Leave streaming demand unchanged.
    auto prepareRelief=[&]{
        if(auto* assets=world.Resources()){
            for(const auto& object:world.StaticRenderables()){
                const auto& render=object.render;
                // A streaming project can still contain pinned source meshes.
                // Never request or pin a demand-loaded cooked mesh here.
                if(render.shape!=SceneShape::Mesh || assets->StreamableVisual(render.meshAsset))continue;
                auto mesh=assets->TryGetMesh(render.meshAsset);
                if(mesh.IsValid())renderer.PrepareMeshRelief(mesh,BuildRenderMaterialBindings(assets,render));
            }
        }
    };

    if (options.IsTestRun()) {
        prepareRelief();
        startupProfile.End();
        return RunTestHarness(window, renderer, play, options.testScriptPath,
            [&]{host.PumpResources();},
            [&]{std::string boundaryError;sceneControl->AdvanceOuter(worldOwner,play,host.Resources(),window.Input(),boundaryError);
                if(!boundaryError.empty())throw TestBoundaryError(boundaryError);
                // Workers progress on wall time even with a synthetic test clock.
                if(sceneControl->Pending())SDL_Delay(1);
            },[&](const std::string& service){
                if(service=="scene")return !sceneControl->Pending();
                if(service=="save")return !sceneControl->Saves(host.Resources())->Busy();
                if(service=="terrain")return worldOwner->LiveTerrain().ReadyToSave();
                if(service=="stream"){auto* s=sceneControl->StreamingIfLoaded();return !s||(s->SaveReady()&&s->Stats().pending==0);}
                if(service=="network"){
                    const auto* session=worldOwner->NetworkIfLoaded();
                    if(!session||session->Mode()!="client")
                        throw std::runtime_error("network wait requires a joining client");
                    if(session->Status()=="disconnected")
                        throw std::runtime_error("client disconnected during network wait: "+session->Error());
                    return session->Status()=="connected"&&session->Stats().snapshots>0;
                }
                throw std::runtime_error("unknown service wait: "+service);
            },[&](bool load){std::string saveError;auto* saves=sceneControl->Saves(host.Resources());if(!saves->Request(load?"load":"save","physics-debugger","Physics event checkpoint","{}",saveError))throw std::runtime_error(saveError);});
    }

    if (control && control->worldReady) control->worldReady(host, world, play);
    std::shared_ptr<PhysicsEventDebugger> physicsDebugger;
    std::unique_ptr<RuntimePhysicsDebugView> physicsDebugView;
    std::uint64_t physicsDebugSave=0;
    if(const char* enabled=std::getenv("JUDAS_PHYSICS_DEBUG");enabled&&std::string(enabled)=="1"){
        if(!options.networkMode.empty())throw std::runtime_error("physics event debugger requires an offline authority");
        const char* output=std::getenv("JUDAS_PHYSICS_DEBUG_REPORT");
        physicsDebugger=std::make_shared<PhysicsEventDebugger>(output?output:"physics-debug.json");
        physicsDebugView=std::make_unique<RuntimePhysicsDebugView>(window,renderer);
        physicsDebugger->SetHandler([&](const auto& snapshot){return physicsDebugView->Inspect(snapshot);});
        PerformanceProfiler::Get().Enable(true);
        play.SetPhysicsDebugger(physicsDebugger);
    }

    if(splash&&(!options.project.Settings().startupUIAssets.empty()&&
                !world.UI().RequestStartupAssets(options.project.Settings().startupUIAssets,error))){
        std::fprintf(stderr,"Startup preparation: %s\n",error.c_str());
        return 1;
    }
    if(splash&&!PrepareFirstFrame(host,world,*splash,control,error)){
        if(!error.empty())std::fprintf(stderr,"Startup preparation: %s\n",error.c_str());
        return window.ShouldClose()?0:1;
    }


    prepareRelief();
    RuntimeDiagnostics diagnostics(options.fluidDiagnostics,
                                   options.fireDiagnostics, options.liveTelemetry);
    play.SetFixedStepMeasurementFlags(options.fireDiagnostics,
                                      options.fluidDiagnostics);
    play.SetFixedStepObserver([&](const FixedStepMeasurements& m, double ms) {
        diagnostics.RecordFixedStep(play.World(), m, ms);
    });

    const Uint64 frequency = SDL_GetPerformanceFrequency();
    Uint64 previousCounter = SDL_GetPerformanceCounter();
    startupProfile.End();
    bool applicationSuspended=false;
    if (settings) settings->EnableBackendSwitch(!physicsDebugger);
    while (!window.ShouldClose() && !play.QuitRequested()) {
        const int frameCap = settings ? settings->FrameCap() : 0;
        const auto frameStart = frameCap ? std::chrono::steady_clock::now() : std::chrono::steady_clock::time_point{};
        ProfileFrame outerProfile("standalone");
        RuntimeWorld& world=*worldOwner;
        if (control && control->beforeFrame) control->beforeFrame(host, world, play);
        auto& frameRenderer = host.GetRenderer();
        RendererProfileScope wholeGPU(frameRenderer,"Whole runtime frame");
        { JUDAS_PROFILE_SCOPE("Input events"); window.PollEvents(); }
        if(window.ShouldClose())break;
        if(physicsDebugger&&physicsDebugView&&play.PhysicsDebugger()){
            if(physicsDebugView->PollPauseKey())physicsDebugger->Request(PhysicsEventDebugger::Command::Pause);
            auto* saves=sceneControl->Saves(host.Resources());
            if(physicsDebugSave){const auto* status=saves->Status(physicsDebugSave);if(status)physicsDebugView->ServiceStatus(status->operation+": "+status->state+" "+status->error,saves->Busy());}
        }
        if (window.ConsumeLifecycleClockReset()) {
            previousCounter = SDL_GetPerformanceCounter();
            play.FrameRate().Reset();
        }
        const bool suspended=!window.ApplicationActive();
        if(suspended!=applicationSuspended){host.Audio().SetApplicationSuspended(suspended);applicationSuspended=suspended;}
        if(suspended){
            // No physics catch-up, rendering or input leakage while backgrounded.
            // Dispatched immutable save writes may finish on workers. Defer
            // owner publication/load/resource work until a foreground boundary.
            previousCounter=SDL_GetPerformanceCounter();
            SDL_Delay(16);continue;
        }
        // Milestone 31: finished background loads are installed here, on
        // the GL thread, before the frame that will draw them.
        host.PumpResources();
        const Uint64 currentCounter = SDL_GetPerformanceCounter();
        float frameDeltaTime = static_cast<float>(currentCounter - previousCounter) / static_cast<float>(frequency);
        previousCounter = currentCounter;
        if (control && control->frameSeconds) frameDeltaTime = control->frameSeconds(frameDeltaTime);

        const float interpolation = play.Frame(window, frameRenderer, frameDeltaTime);
        if (play.ConsumeDiagnosticClockReset()) {
            previousCounter = SDL_GetPerformanceCounter();
            play.FrameRate().Reset();
        }
        if(physicsDebugger){
            const bool checkpoint=physicsDebugger->ConsumeCheckpoint(),restore=physicsDebugger->ConsumeRestore();
            if(checkpoint||restore){
                std::string saveError;auto* saves=sceneControl->Saves(host.Resources());
                physicsDebugSave=saves->Request(restore?"load":"save","physics-debugger","Physics event checkpoint","{}",saveError);
                physicsDebugView->ServiceStatus(saveError.empty()?"Checkpoint service pending":saveError,saves->Busy());
            }
        }
        diagnostics.RecordTelemetryFrame(play.World());
        diagnostics.RecordFrame(play.World(), play.LastSurfaceMilliseconds(), play.LastSceneMilliseconds(),
                                frameDeltaTime);

        if (control && control->afterFrame) control->afterFrame(host, world, play);
        { JUDAS_PROFILE_WAIT("Swap present wait"); window.SwapBuffers(); }
        play.FrameRate().Presented();
        if (settings && settings->BackendSwitchPending()) {
            play.FrameRate().Reset();
            wholeGPU.End();
            const auto title = options.project.Settings().name;
            if (!settings->AdvanceBackendSwitch(world,title.c_str(),!(control && control->hidden),interpolation,error)) {
                std::fprintf(stderr,"Graphics transition: %s\n",error.c_str());
                return 1;
            }
            previousCounter = SDL_GetPerformanceCounter();
            continue;
        }
        if (settings) settings->Advance();
        if(!sceneControl->AdvanceOuter(worldOwner,play,host.Resources(),window.Input(),error)||!error.empty()){
            std::fprintf(stderr,"Runtime outer services: %s\n",error.c_str());error.clear();
        }
        if (frameCap > 0) {
            wholeGPU.End();
            JUDAS_PROFILE_WAIT("Frame cap wait");
            std::this_thread::sleep_until(frameStart + std::chrono::nanoseconds(1000000000 / frameCap));
        }
    }
    if(physicsDebugger)physicsDebugger->Export();
    if (control && control->beforeShutdown) control->beforeShutdown(host, *worldOwner, play);
    return 0;
}
