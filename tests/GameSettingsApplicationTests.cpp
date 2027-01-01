#include "Application.h"
#include "AssetDatabase.h"
#include "EngineHost.h"
#include "InteractivePlay.h"
#include "Project.h"
#include "RuntimeWorld.h"
#include "WorldPresentation.h"
#include "SceneSerialization.h"
#include "ScriptSystem.h"
#include "ToolProcess.h"
#include "../third_party/nlohmann/json.hpp"

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#if defined(__linux__) && !defined(__ANDROID__)
#include <unistd.h>
#endif

namespace {
namespace fs = std::filesystem;
using Json = nlohmann::json;
constexpr EntityId ManagedCamera = 5;

void Require(bool ok, const std::string& message) {
    if (!ok) throw std::runtime_error(message);
}

void WriteFixture(const fs::path& path) {
    Project project;
    std::string error;
    const bool created = Project::CreateNew(path.string(), "Game Settings Fixture", project, error);
    Require(created, error);
    const auto script = fs::path(project.AssetsDir()) / "settings-fixture.js";
    std::ofstream(script) << R"JS(
import {settings, audio, input} from "judas";
const require = (ok, message) => { if (!ok) throw new Error(message); };
export default class {
    constructor() { this.state = {phase: "start"}; }
    update() {
        const state = settings.read();
        require(state && state.desktop && state.persistent, "Missing standalone preferences");
        const game = settings.readGame();
        if (game.liveFixture) {
            if (this.state.phase === "start") {
                require(state.activeBackend === "opengl" && state.liveBackendSwitch, "Expected native live backend candidate");
                audio.setGroup("master",game.master);
                input.setBindings(game.bindings);
                this.continuity = {value: 17};
                settings.previewDisplay({fullscreen: true});
                this.state.phase = "live-preview";
            } else if (this.state.phase === "live-preview") {
                require(state.fullscreen && state.displayPreview, state.displayError || "Fullscreen preview did not open");
                settings.confirmDisplay();
                this.state.phase = "live-apply";
            } else if (this.state.phase === "live-apply") {
                require(state.fullscreen && !state.displayPreview,"Fullscreen was not confirmed");
                settings.applyVideo({shadows: true});
                settings.applyQuality("medium");
                this.splitShadows = state.quality.independentShadowResolutions;
                if (this.splitShadows) settings.applyQuality({directionalShadowResolution: 768});
                this.state.phase = "live-quality";
            } else if (this.state.phase === "live-quality") {
                require(state.quality.preset === (this.splitShadows ? "custom" : "medium") && state.shadows,  state.qualityError || "Quality did not apply before switch");
                settings.switchBackend("vulkan");
                require(settings.read().backendTransition === "pending" &&
                        settings.read().activeBackend === "opengl", "Queued candidate reported active early");
                this.state.phase = "live-vulkan";
            } else if (this.state.phase === "live-vulkan") {
                require(state.activeBackend === "vulkan" && state.backendTransition === "completed" &&
                        state.fullscreen && this.continuity.value === 17, state.backendError || "Vulkan lost the script instance");
                require(state.quality.effective.directionalShadowResolution === (this.splitShadows ? 768 : 512),
                        "Vulkan did not restore the directional resolution");
                this.continuity.value++;
                settings.applyQuality("high");
                if (this.splitShadows) settings.applyQuality({localShadowResolution: 256});
                this.state.phase = "live-vulkan-quality";
            } else if (this.state.phase === "live-vulkan-quality") {
                require(state.quality.effective.localShadowResolution === (this.splitShadows ? 256 : 768), state.qualityError || "Quality did not apply on Vulkan");
                settings.switchBackend("opengl");
                this.state.phase = "live-opengl";
            } else if (this.state.phase === "live-opengl") {
                require(state.activeBackend === "opengl" && state.backendTransition === "completed" &&
                        state.fullscreen && this.continuity.value === 18, state.backendError || "OpenGL lost the script instance");
                require(state.quality.effective.localShadowResolution === (this.splitShadows ? 256 : 768), "OpenGL did not restore the selected quality");
                settings.switchBackend("vulkan");
                this.state.phase = "live-fail";
            } else if (this.state.phase === "live-fail") {
                require(state.activeBackend === "opengl" && state.backendTransition === "recovered" &&
                        state.backendError && state.fullscreen && this.continuity.value === 18, "Previous backend failed to recover");
                require(state.quality.effective.localShadowResolution === (this.splitShadows ? 256 : 768), "Recovery lost the selected quality");
                settings.applyVideo({shadows: false});
                settings.previewDisplay({fullscreen: false, width: 800, height: 600});
                this.state.phase = "live-windowed";
            } else if (this.state.phase === "live-windowed") {
                require(!state.fullscreen && state.displayPreview, state.displayError || "Windowed preview did not open");
                settings.confirmDisplay();
                settings.applyQuality("default");
                this.state.phase = "live-reset";
            } else if (this.state.phase === "live-reset") {
                require(state.quality.pending === null && state.quality.preset === "custom" &&
                        state.quality.effective.shadowResolution === 1024 &&
                        state.quality.effective.localShadowBudget === 8 &&
                        !state.shadows && state.fpsCap === 30, "Quality reset changed unrelated preferences or missed defaults");
                this.state.phase = "live-save";
            } else if (this.state.phase === "live-save") {
                settings.save();
                this.state.phase = "live";
            }
            return;
        }
        if (this.state.phase === "start") {
            if (game.committed) {
                require(state.fpsCap === 30 && !state.shadows && state.localShadowBudget === 2, "Video restoration");
                require(state.quality.preset === "custom" &&
                        state.quality.effective.meshLodBias === (game.legacyQuality ? 1 : 1.25),
                        "Saved custom quality or legacy defaults were lost");
                require(state.quality.effective.renderScale === (game.legacyQuality || game.qualityV1 ? 1 : .67),
                        "Existing preferences changed the main view scale");
                const legacy=game.legacyQuality||game.qualityV1||game.qualityV2;
                require(state.quality.effective.decorativeDensity === (legacy ? 1 : .5) &&
                        state.quality.effective.planetLodBias === (legacy ? 1 : .75) &&
                        state.quality.effective.waterReflectionSteps === (legacy ? 10 : 5),
                        "Scalability preferences failed to restore or migrate");
                audio.setGroup("master", game.master);
                input.setBindings(game.bindings);
                this.state.phase = "restored";
                return;
            }
            if (state.loadError) {
                require(state.fpsCap === 0 && state.shadows, "Invalid file changed runtime defaults");
                let rejected = false;
                try { settings.save(); } catch (_) { rejected = true; }
                require(rejected, "Corrupt file replaced without explicit reset");
                this.state.phase = "corrupt";
                return;
            }
            for (const fpsCap of [1, 2001]) {
                let rejected = false;
                try { settings.applyVideo({fpsCap, shadows: false}); }
                catch (_) { rejected = true; }
                require(rejected && settings.read().shadows === state.shadows, "Invalid video patch partially applied");
            }
            const map = input.getBindings();
            map.find(x => x.name === "jump").bindings[0].control = "key:K";
            audio.setGroup("master", {gain: 0.25, mute: true});
            input.setBindings(map);
            const other = state.activeBackend === "opengl" ? "vulkan" : "opengl";
            if (state.backendLocked) {
                require(!state.liveBackendSwitch, "Launch override allowed live backend switching");
                let blocked = false;
                try { settings.applyVideo({backend: other}); } catch (_) { blocked = true; }
                require(blocked, "Launch backend override was bypassed");
            } else if (state.backends.some(backend => backend.name === other)) {
                settings.applyVideo({backend: other});
                const staged = settings.read();
                require(staged.restartRequired && staged.requestedBackend === other &&
                        staged.activeBackend === state.activeBackend, "Backend choice did not remain restart-only");
            }
            const patch = {fpsCap: 30, shadows: false, localShadowBudget: 2};
            if (!state.backendLocked) patch.backend = state.activeBackend;
            settings.applyVideo(patch);
            require(state.quality.presets.ultra.shadowResolution === 1536, "Missing quality choices");
            for (const invalid of ["custom", {shadowResolution: 640}, {directionalCascades: 0},
                                   {meshLodBias: null}, {weather: "maximum"}, {renderScale: .8},
                                   {heightfieldLodBias: .25}, {waterSurfaceLodBias: 2}, {materialAnisotropy: 3},
                                   {decorativeDensity: -1}, {decorativeDistanceScale: 0}, {optionalParticleDensity: 2},
                                   {planetLodBias: 0}, {caveDetailNormals: 1}, {waterReflectionSteps: 2.5},
                                   {shadowResolution: 512, localShadowResolution: 768}]) {
                let rejected = false;
                try { settings.applyQuality(invalid); } catch (_) { rejected = true; }
                require(rejected && settings.read().quality.pending === null, "Invalid quality changed pending settings");
            }
            settings.applyQuality("medium");
            settings.applyQuality({meshLodBias: 1.25, decorativeDensity: .5, planetLodBias: .75,
                                   waterReflectionSteps: 5});
            const queued = settings.read().quality;
            require(queued.pending.shadowResolution === 512 && queued.pending.meshLodBias === 1.25 &&
                    queued.pending.renderScale === .67 && queued.pending.heightfieldLodBias === 1.5 &&
                    queued.effective.shadowResolution === 1024, "Quality patch did not queue at the frame boundary");
            let earlySave = false;
            try { settings.save(); } catch (_) { earlySave = true; }
            require(earlySave, "Quality persisted before application");
            this.state.vsyncChanged = false;
            if (state.vsync !== null && !state.displayLocked && state.canDisableVSync !== false) {
                try {
                    settings.applyVideo({vsync: !state.vsync});
                    this.state.vsyncChanged = true;
                    this.state.vsyncTarget = !state.vsync;
                } catch (error) {
                    require(state.activeBackend === "opengl", "Vulkan surface supported VSync request failed");
                    console.log("OpenGL VSync unavailable: " + String(error));
                }
            }
            settings.setGame({committed: true, master: {gain: 0.25, mute: true}, bindings: map});
            this.state.phase = "quality-applied";
            return;
        }
        if (this.state.phase === "quality-applied") {
            require(state.quality.pending === null && state.quality.preset === "custom" &&
                    state.quality.effective.meshLodBias === 1.25, state.qualityError || "Custom quality did not apply");
            this.state.phase = state.resolutions.length ? "display" : "save";
        } else if (this.state.phase === "display") {
            if (this.state.vsyncChanged) require(state.vsync === this.state.vsyncTarget, "Presentation did not adopt the accepted swap interval");
            if (state.displayLocked) { this.state.phase = "save"; return; }
            require(state.resolutions.length > 0, "No reported display modes");
            this.state.original = {width: state.width, height: state.height};
            settings.previewDisplay({fullscreen: false, width: 800, height: 600});
            this.state.phase = "resized";
        } else if (this.state.phase === "resized") {
            require(state.displayPreview && state.width === 800 && state.height === 600, state.displayError || "Resize did not apply");
            let rejected = false;
            try { settings.save(); } catch (_) { rejected = true; }
            require(rejected, "Unconfirmed display was saved");
            settings.revertDisplay();
            this.state.phase = "windowed";
        } else if (this.state.phase === "windowed") {
            require(!state.displayPreview && state.width === this.state.original.width, "Resize revert failed");
            settings.previewDisplay({fullscreen: true});
            this.state.phase = "fullscreen";
        } else if (this.state.phase === "fullscreen") {
            require(state.displayPreview && state.fullscreen, state.displayError || "Fullscreen did not apply");
            settings.confirmDisplay();
            this.state.phase = "confirmed";
        } else if (this.state.phase === "confirmed") {
            require(state.fullscreen && !state.displayPreview, "Confirmation failed");
            settings.previewDisplay({fullscreen: false, width: 800, height: 600});
            this.state.phase = "return";
        } else if (this.state.phase === "return") {
            require(state.displayPreview && !state.fullscreen, state.displayError || "Windowed mode did not return");
            settings.confirmDisplay();
            this.state.phase = "save";
        } else if (this.state.phase === "save") {
            settings.save();
            this.state.phase = "saved";
        }
    }
}
)JS";
    AssetDatabase assets;
    assets.Scan(project.RootDir(), project.AssetsDir());
    AssetRecord record;
    const bool tracked = assets.Track(script.string(), record, error);
    Require(tracked, error);
    project.Settings().startupScene = "Scenes/main.judas";
    const bool projectSaved = project.Save(error);
    Require(projectSaved, error);
    const auto mesh = fs::path(project.AssetsDir()) / "continuity.obj";
    std::ofstream(mesh) << "v -1 -1 0\nv 1 -1 0\nv 0 1 0\nf 1 2 3\n";
    AssetRecord meshRecord;
    Require(assets.Track(mesh.string(),meshRecord,error),error);
    Scene scene;
    scene.Settings().linearRendering = true;
    scene.Settings().backgroundColor = {.12f,.25f,.55f};
    auto& cube = scene.CreateObject("Shadow caster");
    cube.render = SceneRenderComponent{};
    cube.render->shape = SceneShape::Mesh;
    cube.render->meshAsset = meshRecord.id;
    cube.transform.position = {0, 0, -3};
    auto& camera = scene.CreateObject("Continuity render target");
    camera.renderCamera = SceneRenderCameraComponent{};
    camera.renderCamera->width = 64;
    camera.renderCamera->height = 64;
    camera.renderCamera->updateEveryFrames = 8;
    auto& point = scene.CreateObject("Continuity point lamp");
    point.light = SceneLightComponent{};
    point.light->kind = SceneLightKind::Point;
    point.light->castsShadow = true;
    point.light->range = 12;
    point.transform.position = {1, 1, -3};
    scene.CreateObject("Settings Script").scripts.push_back({1, record.id, true, "{}"});
    auto& managed = scene.CreateObject("Intermittent render target");
    Require(managed.id == ManagedCamera, "Unexpected managed camera fixture ID");
    managed.renderCamera = SceneRenderCameraComponent{};
    managed.renderCamera->width = managed.renderCamera->height = 64;
    managed.renderCamera->shadows = false;
    managed.body = SceneBodyComponent{};
    managed.body->motion = SceneBodyMotion::Dynamic;
    managed.body->managed = true;
    managed.transform.position = {4, 0, -5};
    const bool saved = SaveSceneToFile(scene, project.StartupScenePath(), error);
    Require(saved, error);
}

void CheckComposedPixels(Renderer& renderer, RuntimeWorld& world, std::uint32_t hud) {
    // Xvfb and native fullscreen changes can leave the default drawable
    // without readable pixels. Exercise the same scaled view and HUD into
    // an owned output, with a complete native-resolution framebuffer.
    constexpr int width=640,height=360;
    GLint draw=0,read=0,viewport[4]{};
    glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING,&draw);
    glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING,&read);
    glGetIntegerv(GL_VIEWPORT,viewport);
    GLuint output=0,colour=0,depth=0;
    glGenFramebuffers(1,&output);
    glBindFramebuffer(GL_FRAMEBUFFER,output);
    glGenTextures(1,&colour);
    glBindTexture(GL_TEXTURE_2D,colour);
    glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA8,width,height,0,GL_RGBA,GL_UNSIGNED_BYTE,nullptr);
    glFramebufferTexture2D(GL_FRAMEBUFFER,GL_COLOR_ATTACHMENT0,GL_TEXTURE_2D,colour,0);
    glGenRenderbuffers(1,&depth);
    glBindRenderbuffer(GL_RENDERBUFFER,depth);
    glRenderbufferStorage(GL_RENDERBUFFER,GL_DEPTH_COMPONENT24,width,height);
    glFramebufferRenderbuffer(GL_FRAMEBUFFER,GL_DEPTH_ATTACHMENT,GL_RENDERBUFFER,depth);
    Require(glCheckFramebufferStatus(GL_FRAMEBUFFER)==GL_FRAMEBUFFER_COMPLETE,
            "Incomplete scaled composition oracle output");
    RenderWorldFrame(renderer,width,height,world,glm::mat4(1),glm::mat4(1),{},1,0,
                     WorldRenderPurpose::GraphicsWarmup);
    renderer.BeginUIFrame(width,height);
    world.UI().Draw(renderer,width,height,&world);
    renderer.EndUIFrame();
    const auto* layout=world.UI().LayoutOf(hud,"native-marker");
    std::vector<unsigned char> pixels;
    renderer.CaptureFrame(width,height,pixels);
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER,GLuint(draw));
    glBindFramebuffer(GL_READ_FRAMEBUFFER,GLuint(read));
    glViewport(viewport[0],viewport[1],viewport[2],viewport[3]);
    glDeleteFramebuffers(1,&output);
    glDeleteRenderbuffers(1,&depth);
    glDeleteTextures(1,&colour);
    Require(layout&&layout->visible,"Missing native HUD marker layout");
    const auto isMarker=[&](int x,int y) {
        const auto i=(std::size_t(y)*width+x)*3;
        return pixels.at(i)>240&&pixels.at(i+1)<15&&pixels.at(i+2)>240;
    };
    const int x=int(layout->rect.position.x+1);
    const int y=int(layout->rect.position.y+layout->rect.size.y/2);
    const auto corner=(std::size_t(height-8)*width+width-8)*3;
    Require(isMarker(x,y)&&!isMarker(int(layout->rect.position.x)-1,y),
            "Native-resolution HUD marker or edge is missing");
    Require(pixels.at(corner+2)>pixels.at(corner),"Scaled HDR background is missing");
}

int RunChild(const std::string& project, const std::string& terminalPhase) {
    unsigned frames = 0;
    ApplicationControl control;
    control.hidden = std::getenv("JUDAS_WINDOW_SIZE") != nullptr;
    bool finished = false;
    std::uint32_t hud = 0;
    if (terminalPhase == "live") {
        control.worldReady = [&](EngineHost&, RuntimeWorld& world, InteractivePlay&) {
            world.view = RuntimeWorld::RuntimeView{};
            Require(world.ForceEntityFidelity(ManagedCamera, SimulationFidelity::Full),
                    "Managed camera could not start active");
            UIDocument document;
            UIElement canvas, text, mark;
            canvas.id = "canvas";
            canvas.kind = UIKind::Canvas;
            document.elements.push_back(canvas);
            text.id = "status";
            text.parent = "canvas";
            text.kind = UIKind::Text;
            text.text = "HUD stays live";
            document.elements.push_back(text);
            mark.id = "native-marker";
            mark.parent = "canvas";
            mark.offset = {32,64};
            mark.size = {5,40};
            mark.background = {1,0,1,1};
            document.elements.push_back(mark);
            std::string error;
            hud = world.UI().Add(document,"live-hud",0,error);
            Require(hud != 0,error);
        };
    }
    unsigned lastShadowPasses = 0;
    std::optional<double> transitionSimulationTime;
    std::optional<GraphicsQuality> transitionQuality;

    using Clock = std::chrono::steady_clock;
    Clock::time_point lastFrame;
    auto minimumPacedFrame = Clock::duration::max();
    control.beforeFrame = [&](EngineHost& host, RuntimeWorld& world, InteractivePlay& play) {
        Require(play.FrameRate().Enabled() == (terminalPhase == "live"),
                "Frame display must be explicitly requested for this launch");
        if (transitionSimulationTime) {
            Require(play.FrameRate().Label().empty(), "Graphics rebuild retained the old FPS reading");
            Require(world.UI().Find("live-hud") == hud && world.CameraTexture(2).IsValid(),
                    "HUD ownership or camera target was lost on a rebuilt backend");
            const auto* owner = world.FindEntity(ManagedCamera);
            Require(owner && owner->lifecycle == EntityLifecycle::Unloaded && world.RuntimeDefinition(ManagedCamera) &&
                    !world.CameraTexture(ManagedCamera).IsValid(),
                    "Dormant camera should remain published without a target during graphics warmup");
            Require(world.ForceEntityFidelity(ManagedCamera, SimulationFidelity::Full),
                    "Managed camera could not wake on the rebuilt backend");
            Require(world.SimulationTimeSeconds() == *transitionSimulationTime,
                    "Simulation advanced during graphics transition");
            Require(host.GetRenderer().Quality() == *transitionQuality,
                    "Rebuilt renderer lost the selected visual quality");
            transitionSimulationTime.reset();
        }
        const auto now = Clock::now();
        if (frames >= 2) minimumPacedFrame = std::min(minimumPacedFrame, now - lastFrame);
        lastFrame = now;
    };
    control.afterFrame = [&](EngineHost& host, RuntimeWorld& world, InteractivePlay&) {
        ++frames;
        auto scripts = world.Scripts();
        Require(scripts && scripts->Diagnostics().empty(),
                scripts && !scripts->Diagnostics().empty() ? scripts->Diagnostics().front().message : "Script missing");
        if (const auto* expected = std::getenv("JUDAS_SETTINGS_EXPECT_BACKEND")) {
            Require(host.GetWindow().UsesVulkan() == (std::string(expected) == "vulkan"), "Unexpected active backend");
        }
        for (const auto& entry : scripts->Capture()) {
            const auto state = Json::parse(entry.json);
            const auto phase = state.at("phase").get<std::string>();
            auto& renderer=host.GetRenderer();
            auto& window=host.GetWindow();
            const glm::ivec2 output{window.Width(),window.Height()};
            const auto scale=renderer.Quality().renderScale;
            const auto expected=glm::ivec2(glm::round(glm::vec2(output)*scale));
            Require(renderer.MainViewSize()==expected,"Main view did not rasterize at the applied scale");
            if (terminalPhase=="live") {
                const auto& camera=world.view.value();
                const auto native=BuildCameraFrame(camera.pose.position,camera.pose.rotation,camera.fov,
                    camera.nearPlane,camera.farPlane,camera.lens,output.x,output.y);
                Require(renderer.ProjectionMatrix()==native.projection,
                        "Scaled raster changed the native mouse-ray projection");
                Require(world.CameraTexture(ManagedCamera).IsValid(),
                        "Managed camera did not acquire its target on the first active frame");
                Require(renderer.RenderTargetDiagnostics().liveTargets <= 2u + (scale < 1.f ? 1u : 0u),
                        "Repeated quality changes left old scaled targets live");
            }
            if (phase == "live-vulkan" || phase == "live-opengl" || phase == "live-fail") {
                transitionSimulationTime = world.SimulationTimeSeconds();
                transitionQuality = renderer.Quality();
                Require(world.PresentationCameras().front().targetSize==glm::ivec2(64),
                        "Main resolution changed the secondary camera target");
                CheckComposedPixels(renderer,world,hud);
                Require(world.ForceEntityFidelity(ManagedCamera, SimulationFidelity::Dormant),
                        "Managed camera could not go dormant before graphics transition");
                if (phase == "live-fail") SDL_setenv("JUDAS_VULKAN_DEVICE","impossible-fixture-device-name",1);
            }
            if (phase != terminalPhase || frames < 3) continue;
            if (terminalPhase != "corrupt") {
                Require(!host.GetRenderer().ShadowsEnabled(), "Native global shadow setting was not applied");
                Require(host.GetRenderer().Stats().shadowPasses == lastShadowPasses, "A disabled shadow pass still ran");
                Require(world.Settings().sunEnabled, "Global shadow option disabled sunlight");
                AudioGroupSettings master;
                Require(host.Audio().GetGroup("master", master) && master.mute && master.gain == 0.25f,
                        "Native mixer gain/mute mismatch");
                const auto* jump = host.GetWindow().Input().Map().Find("jump");
                Require(jump && jump->bindings.front().control == "key:K", "Native input map was not rebound");
            }
            finished = true;
        }
        lastShadowPasses = host.GetRenderer().Stats().shadowPasses;
        if (finished || frames > 90) {
            SDL_Event quit{};
            quit.type = SDL_QUIT;
            SDL_PushEvent(&quit);
        }
    };
    std::string executable = "settings-fixture", projectPath = project;
    std::string show = "--show-fps";
    char* args[] = {executable.data(), projectPath.data(), show.data()};
    const int result = Application{}.Run(terminalPhase == "live" ? 3 : 2, args, &control);
    Require(result == 0 && finished, "Standalone settings session did not reach " + terminalPhase);
    std::cout << "PASS standalone " << terminalPhase << " with " << frames << " gameplay frames";
    if (terminalPhase != "corrupt") {
        Require(minimumPacedFrame >= std::chrono::milliseconds(32), "30 FPS cap did not pace the frame loop");
        std::cout << ", minimum paced frame "
                  << std::chrono::duration<double, std::milli>(minimumPacedFrame).count() << " ms";
    }
    std::cout << '\n';
    return 0;
}
}

int main(int argc, char** argv) try {
#if !defined(__linux__) || defined(__ANDROID__)
    return 0;
#else
    if (argc == 4 && std::string(argv[1]) == "child") {
        // CaptureToolOutput captures standard output only. Include driver and
        // script diagnostics from both streams in the parent validation gate.
        Require(dup2(STDOUT_FILENO, STDERR_FILENO) >= 0, "Cannot combine test output streams");
        return RunChild(argv[2], argv[3]);
    }
    if (argc != 2) return 2;
    const auto path = fs::absolute(argv[1]);
    Require(fs::create_directory(path), "Use a fresh fixture output directory");
    Require(SDL_setenv("XDG_DATA_HOME", (path / "user").c_str(), 1) == 0, "Could not isolate preferences");
    WriteFixture(path / "project");
    const auto project = Project::FindProjectFileFor((path / "project").string());
    auto run = [&](const char* phase) {
        std::string output, error;
        const bool passed = CaptureToolOutput(fs::absolute(argv[0]), {"child", project, phase},
                                              output, error, std::chrono::seconds(60), 65536);
        std::cout << output;
        Require(passed, error);
        Require(output.find("[Vulkan validation]") == std::string::npos &&
                output.find("Validation Error:") == std::string::npos,
                "The settings session emitted a Vulkan validation diagnostic");
    };
    run("saved");
    run("restored");
    const auto settingsRoot = path / "user/Judas/settings";
    const auto preferences = fs::directory_iterator(settingsRoot)->path() / "preferences.json";
    Json persisted;
    { std::ifstream in(preferences); in >> persisted; }
    auto legacy = persisted;
    legacy["video"].erase("quality");
    legacy["game"]["legacyQuality"] = true;
    std::ofstream(preferences) << legacy.dump();
    run("restored");
    auto qualityV2 = persisted;
    for (const auto* key : {"decorativeDensity","decorativeDistanceScale","optionalParticleDensity",
                            "planetLodBias","caveDetailNormals","waterReflectionSteps",
                            "directionalShadowResolution","localShadowResolution"})
        qualityV2["video"]["quality"].erase(key);
    qualityV2["game"]["qualityV2"] = true;
    std::ofstream(preferences) << qualityV2.dump();
    run("restored");
    auto qualityV1 = qualityV2;
    qualityV1["game"].erase("qualityV2");
    for (const auto* key : {"renderScale","heightfieldLodBias","waterSurfaceLodBias","materialAnisotropy"})
        qualityV1["video"]["quality"].erase(key);
    qualityV1["game"]["qualityV1"] = true;
    std::ofstream(preferences) << qualityV1.dump();
    run("restored");
    std::ofstream(preferences) << persisted.dump();
    const auto* launchBackend = std::getenv("JUDAS_GRAPHICS");
    if (launchBackend && std::string(launchBackend) == "vulkan") {
        Json saved;
        { std::ifstream in(preferences); in >> saved; }
        saved["video"]["backend"] = "vulkan";
        std::ofstream(preferences) << saved.dump();
        unsetenv("JUDAS_GRAPHICS");
        SDL_setenv("JUDAS_SETTINGS_EXPECT_BACKEND", "vulkan", 1);
        run("restored");
        const auto* previous = std::getenv("VK_DRIVER_FILES");
        const auto oldDrivers = previous ? std::optional<std::string>(previous) : std::nullopt;
        SDL_setenv("VK_DRIVER_FILES", (path / "missing-icd.json").c_str(), 1);
        SDL_setenv("JUDAS_SETTINGS_EXPECT_BACKEND", "opengl", 1);
        run("restored");
        if (oldDrivers) SDL_setenv("VK_DRIVER_FILES", oldDrivers->c_str(), 1);
        else unsetenv("VK_DRIVER_FILES");
        unsetenv("JUDAS_SETTINGS_EXPECT_BACKEND");
        saved["video"]["backend"] = "opengl";
        saved["game"]["liveFixture"] = true;
        std::ofstream(preferences) << saved.dump();
        run("live");
        { std::ifstream in(preferences); in >> saved; }
        Require(saved["video"]["backend"] == "opengl", "Failed live choice overwrote the effective backend");
        SDL_setenv("JUDAS_GRAPHICS", "vulkan", 1);
    }
    std::ofstream(preferences) << "broken JSON";
    run("corrupt");
    std::ifstream remaining(preferences);
    std::string line;
    std::getline(remaining, line);
    Require(line == "broken JSON", "Startup rewrote corrupt preferences");
    return 0;
#endif
} catch (const std::exception& error) {
    std::cerr << "FAIL " << error.what() << '\n';
    return 1;
}
