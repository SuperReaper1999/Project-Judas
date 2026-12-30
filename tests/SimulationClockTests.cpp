#include "EngineHost.h"
#include "InteractivePlay.h"
#include "PerformanceProfiler.h"
#include "RuntimeWorld.h"
#include "SimulationTiming.h"
#include <cmath>
#include <cstdio>

int main() {
    unsigned failures = 0;
    auto check = [&](bool ok, const char* label) {
        std::printf("%s %s\n", ok ? "PASS" : "FAIL", label);
        failures += !ok;
    };
    // The display samples completed presentations, never simulation deltas.
    FrameRateDisplay rate;
    const auto present = [&](int ms, bool paused = false, int width = 1280, bool vk = false) {
        rate.Prepare(width, 720, paused, vk);
        rate.PresentedAt(FrameRateDisplay::Clock::time_point{} + std::chrono::milliseconds(ms));
    };
    present(0);
    present(1000);
    check(!rate.Enabled() && rate.Label().empty(), "frame display is opt-in");
    rate.Enable(true);
    present(2000);
    rate.PresentedAt(FrameRateDisplay::Clock::time_point{} + std::chrono::milliseconds(2100));
    present(2200);
    check(rate.Label().empty(), "no startup estimate or duplicate presentation");
    present(2500);
    check(rate.Label()=="4 FPS   250.00 ms", "two unequal wall intervals include waits");
    present(2600, true);
    check(rate.Label().empty(), "entering pause starts a fresh window");
    for (int i=1; i<=15; ++i) present(2600 + (500*i)/15, true);
    check(rate.Label()=="30 FPS   33.33 ms", "paused UI still presents at the real cap");
    present(3200);
    check(rate.Label().empty(), "resume never averages paused and active frames");
    for (int i=1; i<=60; ++i) present(3200 + (500*i)/60);
    check(rate.Label()=="120 FPS   8.33 ms", "presentation can exceed fixed simulation frequency");
    present(4200, false, 1920);
    check(rate.Label().empty(), "resize discards the previous sample");
    present(4700, false, 1920, true);
    check(rate.Label().empty(), "backend change starts a fresh measurement");
    rate.Prepare(1920,720,false,true);
    present(5400, false, 1920, true);
    check(rate.Label().empty(), "unpresented capture cannot contribute a frame");
    rate.Reset();
    present(605400,false,1920,true);
    check(rate.Label().empty(), "suspension time cannot leak into a reset display");
    present(605900,false,1920,true);
    rate.Enable(false);
    check(rate.Label().empty(), "turning off immediately clears the label");
    PerformanceProfiler::Get().Enable(false);
    EngineHost host;
    std::string error;
    if (!host.Init("Clock observation contract", 64, 64, false, error)) {
        std::puts(error.c_str()); return 1;
    }
    Scene scene;
    auto& object = scene.CreateObject("moving body");
    object.body = SceneBodyComponent{};
    object.body->motion = SceneBodyMotion::Dynamic;
    object.body->managed = true;
    object.body->initialLinearVelocity = {1, 0, 0};
    RuntimeWorld world;
    if (!world.Build(scene, &host.Resources(), error)) { std::puts(error.c_str()); return 1; }
    InteractivePlay play;
    if (!play.Begin(world, WorldCoordinates{}, error)) return 1;
    play.Frame(host.GetWindow(), host.GetRenderer(), .001f, false);
    check(play.LastFixedStepsThisFrame() == 0 &&
          std::abs(play.LastClockState().accumulatorSeconds - .001f) < 1e-6,
          "sub-step backlog remains visible with profiling disabled");
    const auto before = world.Physics().GetTransform(world.RuntimeBody(object.id)).position;
    play.Frame(host.GetWindow(), host.GetRenderer(), 1.f, false);
    const auto clock = play.LastClockState();
    const double advanced = SimulationTiming::kMaxPhysicsStepsPerFrame *
                            double(SimulationTiming::kFixedTimestep);
    check(play.LastFixedStepsThisFrame() == SimulationTiming::kMaxPhysicsStepsPerFrame && clock.capReached,
          "observes the actual unchanged catch-up cap");
    check(std::abs(clock.incomingClippedSeconds - .75) < 1e-6 &&
          std::abs(clock.discardedSeconds - (.251 - advanced)) < 1e-6,
          "both clipping and discarded backlog are independently accounted");
    const auto after = world.Physics().GetTransform(world.RuntimeBody(object.id)).position;
    check(std::abs((after.x - before.x) - advanced) < 1e-5,
          "body advances only the reported eight real fixed steps");
    play.Frame(host.GetWindow(), host.GetRenderer(), 0.f, false);
    check(play.LastFixedStepsThisFrame() == 0 && !play.LastClockState().capReached &&
          play.LastClockState().discardedSeconds == 0 && play.LastClockState().incomingClippedSeconds == 0,
          "next frame does not replay cumulative loss counters");
    play.End(); world.Destroy(); host.Shutdown();
    return failures ? 1 : 0;
}
