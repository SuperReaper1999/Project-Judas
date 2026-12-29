#pragma once
#include "EditorAutomationCoordinates.h"
#include <array>
#include <cstdint>
#include <glm/glm.hpp>
#include <memory>
#include <string>
#include <vector>
class EditorApplication;
class EngineHost;
class Window;
class Renderer;
struct EditorRequests;

// Opt-in qualification only. All actions enter normal editor requests;
// this fixture never advances simulation or publishes assets itself.
class EditorAutomation {
  public:
    EditorAutomation(EditorApplication &, EngineHost &);
    bool Initialize();
    void BeforeRequests(EditorRequests &);
    void AfterRequests();
    void DuringPlayBuild();
    void AfterRender(EditorRequests &deferredRequests);
    bool Active() const {
        return autotest != nullptr;
    }
    bool Failed() const {
        return navigationFailures;
    }

  private:
    void RunTerrainAndAsyncChecks(EditorRequests &);
    void RunAssetsChecks();
    void RunWorkspaceChecks();
    void RunCommandCheck(const char *route);
    void RunHarbourCheck();
    void RunPlanetViewCheck();
    void RunPlanetBuildCheck(bool reopen);
    void RunSimulationChecks(EditorRequests &);
    void RunPlayCycle();
    void RunDiffuseCheck(const std::string& prefix);
    void RunProcessCheck(const std::string &mode);
    void RunDropCheck(const std::string &mode);
    void RunMultiPluginCheck(const std::string &mode);
    void RunPluginCheck(const std::string &mode);
    void RunPaletteCheck(const std::string &mode);
    void RunContextCheck(EditorRequests &);
    void RunBuilderCheck(const std::string &, EditorRequests &);
    void RunRouteCheck(const std::string &, EditorRequests &);
    void RunOutdoorCheck(const std::string &, EditorRequests &);
    std::string outdoorBefore;
    void RunLiftCheck(const std::string &, EditorRequests &);
    int liftStep=0, liftAt=0;
    struct LiveInspectorCheck;
    std::shared_ptr<LiveInspectorCheck> liveInspector;
    bool BeforeLiveInspectorStart(const std::string &prefix);
    glm::vec2 CarrierPixel(unsigned id) const;
    bool RunLiveInspectorCheck(const std::string &prefix);
    void AfterLiveInspectorStop();
    void BeginDebuggerCheck(const std::string &prefix);
    bool RunReloadCheck(const std::string &prefix);
    int debuggerStops = 0, editorReloads = 0;
    bool debuggerCheck = false, awaitingCompile = false;
    int playCycle = 0, playFrame = 0;
    std::uint64_t playRequestedAt = 0;
    EditorAutomationNativePoint NativePoint(glm::vec2, const char *panelName = "Scene###Judas.Scene") const;
    SDL_Window *SceneWindow() const;
    void WarpPoint(glm::vec2, const char *panelName = "Scene###Judas.Scene");
    void ViewportPointer(glm::vec2, int buttonState = -1, const char *panel = "Scene###Judas.Scene");
    void navigationCheck(bool, const char *);
    void navigationButton(bool, bool right = false);
    void navigationMotion(int, int);
    void navigationFocus(bool);
    void screenshot(const std::string &);
    EditorApplication &app;
    EngineHost &host;
    Window &window;
    Renderer &renderer;
    int initialWindowWidth, initialWindowHeight;
    const char *autotest;
    int autotestFrame = 0;
    int authorPlayFrames = 0;
    unsigned lastDropSteps = 0;
    int processPhase = 0;
    double processFrameTime = 0;
    std::vector<double> processFrames;
    bool navigationAutotest, projectUnsavedAutotest, polishAutotest, pickingAutotest, workspaceAutotest;
    glm::vec3 dollyStartPosition{0}, dollyAnchor{0}, navigationStartPosition{0}, navigationStartFocus{0},
        navigationStartForward{0}, navigationExpectedPosition{0};
    float dollyStartDistance = 0;
    int navigationFailures = 0;
    std::uint64_t profilerFrozenFrame = 0;
    std::size_t profilerFrozenSteps = 0;
    std::string autotestBaseline, workspaceOriginal;
    bool animationTimelineRecook = false, animationTimelineAutotest;
    const char *importRecipe, *retargetAutotest;
    bool awaitingExport = false, exportChoiceQueued = false;
    std::uint32_t exportStarted = 0;
    const char *exportDestination = nullptr;
    unsigned retargetWaitFrames = 0, importWaitFrames = 0;
};
